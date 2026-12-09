#!/usr/bin/env python3

import json
import re
import sys
from pathlib import Path

FIRMWARE = Path(sys.argv[2] if len(sys.argv) > 2 else Path(__file__).resolve().parents[2])
FOREIGN = {"build", "managed_components", ".git"}
MANIFEST = "cmake/dependencies.json"
PIN = re.compile(r"(?<![0-9a-fA-F])[0-9a-f]{40}(?:[0-9a-f]{24})?(?![0-9a-fA-F])")
URL = re.compile(r"https?://")
INLINE = re.compile(r"\b(?:python3?|perl|ruby|node)\b[^|;&]*?(?:\s-[A-Za-z]*[ce]\b|\s-(?:\s|$)|<<)")
AWK = re.compile(r"\bawk\b")
FIELD_PRINT = re.compile(r"\bawk\s+(?:-F\s*\S+\s+)?'\{\s*print(?:\s+\$\d+(?:\s*,\s*\$\d+)*)?\s*\}'")
SOFTWARE = re.compile(r"(?:\.\./|/)software(?:/|\b)")
PATCH_RUN = re.compile(r"COMMAND\s+\"?\$\{[A-Z_]*PATCH[A-Z_]*\}|\bpatch\s+-p\d")
PATCH_NAME = re.compile(r"(\d{4})-[a-z0-9]+(?:-[a-z0-9]+)*\.patch")
GATE = re.compile(r"^Gate: (\S+)$", re.MULTILINE)


def owned(pattern="*"):
    for path in sorted(FIRMWARE.rglob(pattern)):
        if path.is_file() and not FOREIGN & set(path.relative_to(FIRMWARE).parts):
            yield path


def lines(path):
    try:
        return path.read_text().splitlines()
    except UnicodeDecodeError:
        return []


def fail(kind, path, number, message):
    where = f"{path.relative_to(FIRMWARE)}:{number}" if number else str(path.relative_to(FIRMWARE))
    print(f"FAIL {kind:8} {where}  {message}")
    return 1


def gates():
    findings = 0
    for script in sorted((FIRMWARE / "tools").glob("check-*.sh")):
        for number, line in enumerate(lines(script), 1):
            if INLINE.search(line):
                findings += fail("gates", script, number, "inline interpreter program: move it into its own .py file beside the recipe it checks and call that file")
            if AWK.search(line) and not FIELD_PRINT.search(line):
                findings += fail("gates", script, number, "awk program beyond a field print like awk '{print $2}': move it into a .py file or a front end option")
            if PIN.search(line):
                findings += fail("gates", script, number, f"hash literal: pin inputs in {MANIFEST}, expected frames in a .sha256 data file beside the recipe")
            if URL.search(line):
                findings += fail("gates", script, number, f"URL: downloads are declared in {MANIFEST} and fetched by a CMake target")
            if SOFTWARE.search(line):
                findings += fail("gates", script, number, f"path into the software folder: declare the media as a local input in {MANIFEST} and build it through a CMake target")
    return findings


def pins():
    findings = 0
    for path in owned():
        relative = path.relative_to(FIRMWARE).as_posix()
        if relative == MANIFEST or relative.startswith("patches/") or path.suffix == ".sha256":
            continue
        for number, line in enumerate(lines(path), 1):
            if PIN.search(line) or URL.search(line) and re.search(r"\.(?:tar|gz|tgz|xz|bz2|zip|img|iso|exe|bin)\b|/(?:archive|releases|raw|tar\.gz)/", line):
                findings += fail("pins", path, number, f"pin or download URL: it belongs in {MANIFEST}, expected frames in a .sha256 data file beside the recipe")
    return findings


def patches():
    findings = 0
    components = json.loads((FIRMWARE / MANIFEST).read_text())
    gates = {script.name for script in (FIRMWARE / "tools").glob("check-*.sh")}
    for folder in sorted(path for path in (FIRMWARE / "patches").iterdir() if path.is_dir()):
        if folder.name not in components:
            findings += fail("patches", folder, 0, f"folder is not a component key of {MANIFEST}")
        expected = 1
        for patch in sorted(folder.iterdir()):
            name = PATCH_NAME.fullmatch(patch.name)
            if not name:
                findings += fail("patches", patch, 0, "name it NNNN-lowercase-slug.patch as git format-patch does")
                continue
            if int(name.group(1)) != expected:
                findings += fail("patches", patch, 0, f"number {name.group(1)} breaks the sequence, expected {expected:04d}")
            expected = int(name.group(1)) + 1
            text = patch.read_text()
            head, _, _ = text.partition("\n---\n")
            subject = re.search(r"^Subject: .+$", head, re.MULTILINE)
            if not all(re.search(rf"^{field}: ", head, re.MULTILINE) for field in ("From", "Date", "Subject")) or not subject:
                findings += fail("patches", patch, 0, "missing From, Date or Subject header: create it with git format-patch")
            elif not head[subject.end():].strip():
                findings += fail("patches", patch, 0, "empty message: say what is wrong upstream and why this is the fix")
            trailers = GATE.findall(head)
            if len(trailers) != 1 or trailers[0] not in gates:
                findings += fail("patches", patch, 0, "needs exactly one trailer line 'Gate: check-<name>.sh' naming the tools/ Gate that fails without this patch")
    for path in owned():
        cmake = path.name == "CMakeLists.txt" or path.name.endswith((".cmake", ".cmake.in"))
        if cmake and path.relative_to(FIRMWARE).as_posix() != "cmake/dependencies.cmake" and PATCH_RUN.search(path.read_text()):
            findings += fail("patches", path, 0, "runs the patch tool: only the strict function in cmake/dependencies.cmake may, call it instead")
    return findings


CHECKS = {"gates": gates, "pins": pins, "patches": patches}

if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[1] not in CHECKS:
        sys.exit(f"Usage: rules.py {{{'|'.join(CHECKS)}}} [FIRMWARE]")
    sys.exit(1 if CHECKS[sys.argv[1]]() else 0)
