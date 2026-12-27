#!/usr/bin/env python3

import json
import os
import re
import sys
from pathlib import Path

FIRMWARE = Path(sys.argv[2] if len(sys.argv) > 2 else Path(__file__).parents[2]).resolve()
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
FIXED_TIME = re.compile(r"--(?:at-ms|pause)\b")
FIXED_TIME_BUDGET = 0
HASH = re.compile(
    r"\b[0-9a-f]{64}\b|\.sha256\b(?!\s*\()|"
    r"\bsha(?:256)?sum\s+(?:-a\s+256\s+)?(?:-c|--check)\s+[^\s|;&<-]", re.IGNORECASE)
STORED = {".ppm", ".wav", ".sha256"}
PSRAM_ALLOCATOR = "components/runtime/psram.c"
PSRAM_ITEMS = "components/runtime/psram.h"
PSRAM_BUDGET = "main/memory-budget.c"
FATFS_OWNER = "components/storage/storage-idf.c"
FATFS_ZEROED = "calloc(1, sizeof(*image))"
FATFS_MEMBER = re.compile(r"^\tFIL file;$")
FATFS_OPEN = re.compile(r"\bf_open\(&image->file,")
FATFS_TOKEN = re.compile(r"\bFIL\b|\bf_open\s*\(")
PSRAM_TOKEN = re.compile(r"\bMALLOC_CAP_SPIRAM\b|\bxStreamBufferCreateWithCaps\b|\bxTaskCreateWithCaps\b")
PSRAM_FOREIGN = re.compile(r"\bjpeg_alloc_encoder_mem\s*\(|\.num_fbs\s*=")


def owned(suffix=""):
    for root, folders, files in os.walk(FIRMWARE):
        folders[:] = sorted(set(folders) - FOREIGN)
        for name in sorted(files):
            if name.endswith(suffix):
                path = Path(root) / name
                if path.is_file():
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
    fixed = 0
    for script in sorted((FIRMWARE / "tools").glob("check-*.sh")):
        for number, line in enumerate(lines(script), 1):
            fixed += len(FIXED_TIME.findall(line))
            if INLINE.search(line):
                findings += fail("gates", script, number, "inline interpreter program: move it into its own .py file beside the recipe it checks and call that file")
            if AWK.search(line) and not FIELD_PRINT.search(line):
                findings += fail("gates", script, number, "awk program beyond a field print like awk '{print $2}': move it into a .py file or a front end option")
            if PIN.search(line):
                findings += fail("gates", script, number, f"hash literal: pin inputs in {MANIFEST}, and assert what the output shows instead of its hash")
            if URL.search(line):
                findings += fail("gates", script, number, f"URL: downloads are declared in {MANIFEST} and fetched by a CMake target")
            if SOFTWARE.search(line):
                findings += fail("gates", script, number, f"path into the software folder: declare the media as a local input in {MANIFEST} and build it through a CMake target")
    if fixed > FIXED_TIME_BUDGET:
        findings += fail("gates", FIRMWARE / "tools", 0, f"{fixed} steps at a fixed time, {FIXED_TIME_BUDGET} allowed: wait on what the Guest shows with --after, --after-line, --after-pixel or --wait")
    if fixed < FIXED_TIME_BUDGET:
        findings += fail("gates", FIRMWARE / "tests/host/rules.py", 0, f"{fixed} steps at a fixed time are left: set FIXED_TIME_BUDGET to {fixed}")
    return findings


def pins():
    findings = 0
    for path in owned():
        relative = path.relative_to(FIRMWARE).as_posix()
        if relative == MANIFEST or relative.startswith("patches/") or path.suffix == ".sha256":
            continue
        for number, line in enumerate(lines(path), 1):
            if PIN.search(line) or URL.search(line) and re.search(r"\.(?:tar|gz|tgz|xz|bz2|zip|img|iso|exe|bin)\b|/(?:archive|releases|raw|tar\.gz)/", line):
                findings += fail("pins", path, number, f"pin or download URL: it belongs in {MANIFEST}")
    return findings


def hashes():
    findings = 0
    excluded = {FIRMWARE / MANIFEST, FIRMWARE / "tests/host/rules.py", FIRMWARE / "tests/host/rules-test.py"}
    sources = []
    for path in owned():
        if path.suffix.lower() in STORED:
            findings += fail("hashes", path, 0, "stored picture, recording or digest: see ADR 0008")
        elif path.suffix in (".sh", ".py", ".cmake", ".json", ".txt") and path not in excluded:
            sources.append(path)
    for folder in (".claude", ".agents"):
        sources.extend(sorted((FIRMWARE / ".." / folder / "skills").rglob("*.md")))
    for path in sources:
        for number, line in enumerate(lines(path), 1):
            if HASH.search(line):
                findings += fail("hashes", path, number, "stored digest: pin inputs in the manifest and assert output claims, see ADR 0008")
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
            if not subject or not all(re.search(rf"^{field}: ", head, re.MULTILINE) for field in ("From", "Date")):
                findings += fail("patches", patch, 0, "missing From, Date or Subject header: create it with git format-patch")
            elif not head[subject.end():].strip():
                findings += fail("patches", patch, 0, "empty message: say what is wrong upstream and why this is the fix")
            trailers = GATE.findall(head)
            if len(trailers) != 1 or trailers[0] not in gates:
                findings += fail("patches", patch, 0, "needs exactly one trailer line 'Gate: check-<name>.sh' naming the tools/ Gate that verifies what this patch gives")
    for path in owned():
        cmake = path.name == "CMakeLists.txt" or path.name.endswith((".cmake", ".cmake.in"))
        if cmake and path.relative_to(FIRMWARE).as_posix() != "cmake/dependencies.cmake" and PATCH_RUN.search(path.read_text()):
            findings += fail("patches", path, 0, "runs the patch tool: only the strict function in cmake/dependencies.cmake may, call it instead")
    return findings


def psram():
    findings = 0
    for path in owned(".c"):
        relative = path.relative_to(FIRMWARE).as_posix()
        if relative.split("/")[0] not in ("main", "components") or relative == PSRAM_ALLOCATOR:
            continue
        text = path.read_text()
        for number, line in enumerate(text.splitlines(), 1):
            if PSRAM_TOKEN.search(line):
                findings += fail("psram", path, number, f"asks for PSRAM directly: take it with psram_take from a budget item in {PSRAM_ITEMS}")
        if PSRAM_FOREIGN.search(text) and "psram_claim(" not in text:
            findings += fail("psram", path, 0, "a driver allocates PSRAM here: claim its size with psram_claim first")
    items = re.findall(r"\b(PSRAM_[A-Z]+),", (FIRMWARE / PSRAM_ITEMS).read_text())
    budget = (FIRMWARE / PSRAM_BUDGET).read_text()
    for item in items:
        if f"[{item}] =" not in budget:
            findings += fail("psram", FIRMWARE / PSRAM_BUDGET, 0, f"{item} has no budget")
    return findings


def fatfs():
    findings = 0
    for path in owned():
        relative = path.relative_to(FIRMWARE).as_posix()
        if path.suffix not in (".c", ".h") or relative.split("/")[0] not in ("main", "components"):
            continue
        seen = {FATFS_MEMBER: 0, FATFS_OPEN: 0}
        for number, line in enumerate(lines(path), 1):
            if not FATFS_TOKEN.search(line):
                continue
            kind = next((pattern for pattern in seen if relative == FATFS_OWNER and pattern.search(line)), None)
            if kind is not None and seen[kind] == 0:
                seen[kind] = 1
            else:
                findings += fail("fatfs", path, number, f"uses FIL or f_open: only the Image member and its one f_open in {FATFS_OWNER} may, where the FIL comes zeroed from calloc")
    owner = FIRMWARE / FATFS_OWNER
    if FATFS_ZEROED not in owner.read_text():
        findings += fail("fatfs", owner, 0, f"the FIL must come zeroed: allocate its holder with {FATFS_ZEROED}")
    return findings


CHECKS = {"gates": gates, "pins": pins, "hashes": hashes, "patches": patches, "psram": psram, "fatfs": fatfs}

if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[1] not in CHECKS:
        sys.exit(f"Usage: rules.py {{{'|'.join(CHECKS)}}} [FIRMWARE]")
    sys.exit(1 if CHECKS[sys.argv[1]]() else 0)
