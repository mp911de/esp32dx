#!/usr/bin/env python3

import json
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
FIXED_TIME_BUDGET = 135
HASH = re.compile(r"(?<!hashlib)\.sha256\b|\bshasum\b")
STORED = {".ppm", ".wav"}
SKILLS = "../.claude/skills"
HASHED = {
    "native/baseline.sha256",
    "native/check-cpu.py",
    "native/claude-frames.sha256",
    "native/cpu.sha256",
    "native/device-frames.sha256",
    "native/exchange-check.py",
    "native/exchange.sha256",
    "native/monkey.sha256",
    "native/panel-test/commands.sha256",
    "native/preboot.sha256",
    "tests/host/CMakeLists.txt",
    "tools/check-bad-states.sh",
    "tools/check-baseline.sh",
    "tools/check-claude.sh",
    "tools/check-display.sh",
    "tools/check-display.sha256",
    "tools/check-monkey.sh",
    "tools/check-preboot.sh",
    "tools/check-sound.sh",
    "tools/check-sound.sha256",
    "tools/check-xwing.sh",
    "tools/check-xwing.sha256",
    "tools/repin.py",
    "verify-esp386dx/features/README.md",
}
PSRAM_ALLOCATOR = "components/runtime/psram.c"
PSRAM_ITEMS = "components/runtime/psram.h"
PSRAM_BUDGET = "main/memory-budget.c"
PSRAM_TOKEN = re.compile(r"\bMALLOC_CAP_SPIRAM\b|\bxStreamBufferCreateWithCaps\b|\bxTaskCreateWithCaps\b")
PSRAM_FOREIGN = re.compile(r"\bjpeg_alloc_encoder_mem\s*\(|\.num_fbs\s*=")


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
    found = {path.relative_to(FIRMWARE).as_posix(): path for path in owned() if path.suffix == ".sha256"}
    sources = [path for path in owned() if path.suffix in (".sh", ".py", ".cmake", ".json", ".txt") and path != Path(__file__).resolve()]
    recipes = sorted((FIRMWARE / SKILLS).rglob("*.md"))
    for path in sources + recipes:
        if any(HASH.search(line) for line in lines(path)):
            name = path.relative_to(FIRMWARE / SKILLS).as_posix() if path in recipes else path.relative_to(FIRMWARE).as_posix()
            found[name] = path
    for path in owned():
        if path.suffix in STORED:
            findings += 1
            print(f"FAIL hashes   {path.relative_to(FIRMWARE)}  stored picture or recording: assert what the output shows, see docs/adr/0008-proofs-assert-claims-not-hashes.md")
    for name in sorted(found.keys() - HASHED):
        findings += 1
        print(f"FAIL hashes   {name}  compares test output by hash: assert what the output shows, see docs/adr/0008-proofs-assert-claims-not-hashes.md")
    for name in sorted(HASHED - found.keys()):
        findings += 1
        print(f"FAIL hashes   {name}  no longer uses a hash: remove it from HASHED")
    print(f"hashes: {len(HASHED)} files left to convert")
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
    for path in owned("*.c"):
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


def baseline():
    path = Path(sys.argv[3]) if len(sys.argv) > 3 else FIRMWARE / "native/baseline.json"
    findings = 0

    def reject(where, message):
        nonlocal findings
        print(f"FAIL baseline {path}:{where}  {message}")
        findings += 1

    forbidden = re.compile(r"(?:^|[^a-z0-9])(?:at[-_]?ms|every[-_]?ms|delay(?:[-_]?ms)?|sleep|key[-_]?events?|key[-_]?after|scan[-_]?codes?|raw[-_]?keys?|coordinates?|mouse[-_]?events?|hid[-_]?(?:keyboard|mouse))(?:$|[^a-z0-9])", re.IGNORECASE)

    def fields(value, allowed, where):
        if not isinstance(value, dict):
            reject(where, "expected an object")
            return False
        for key in value.keys() - allowed:
            reject(f"{where}.{key}", "unsupported Baseline field")
        return True

    def scan(value, where):
        if isinstance(value, dict):
            for key, child in value.items():
                location = f"{where}.{key}"
                if forbidden.search(key):
                    reject(location, "timed steps and raw input events are forbidden")
                if key == "timeout" and (type(child) not in (int, float) or not 0 < child < float("inf")):
                    reject(location, "timeout must be a positive failure bound")
                scan(child, location)
        elif isinstance(value, list):
            for index, child in enumerate(value):
                scan(child, f"{where}[{index}]")
        elif isinstance(value, str) and (forbidden.search(value) or re.search(r"--(?:mouse|key-after)\b", value)):
            reject(where, "timed steps and raw input events are forbidden")

    try:
        data = json.loads(path.read_text())
    except (OSError, ValueError) as error:
        reject("$", str(error))
        return findings
    scan(data, "$")
    if not fields(data, {"settings", "layers"}, "$"):
        return findings
    layers = data.get("layers")
    if not isinstance(layers, list) or not layers:
        reject("$.layers", "Baseline needs an ordered nonempty list of layers")
        return findings
    for index, layer in enumerate(layers):
        where = f"$.layers[{index}]"
        if not fields(layer, {"name", "output", "inputs", "settings", "steps", "control"}, where):
            continue
        steps = layer.get("steps")
        if not isinstance(steps, list) or not steps:
            reject(where, "layer needs a nonempty list of steps")
            continue
        for number, step in enumerate(steps):
            if not isinstance(step, dict) or len(step) != 1 or next(iter(step)) not in {"write", "run", "unattended"}:
                reject(f"{where}.steps[{number}]", "only write, run and unattended steps are allowed")
                continue
            kind, value = next(iter(step.items()))
            location = f"{where}.steps[{number}].{kind}"
            if kind == "write":
                if fields(value, {"disk", "msdos", "source", "files", "directory", "exclude", "archive", "text", "path", "ini", "lines", "position", "delete"}, location) and "disk" in value:
                    fields(value["disk"], {"size", "source"}, location + ".disk")
                if isinstance(value, dict) and "msdos" in value:
                    fields(value["msdos"], {"version", "disks", "directory"}, location + ".msdos")
            elif fields(value, {"command", "marker", "timeout", "answer", "floppy", "log"}, location):
                for key in ("command", "marker"):
                    if not isinstance(value.get(key), str) or not value[key].strip():
                        reject(location + "." + key, "Run needs a command and Guest end marker")
                if "timeout" not in value:
                    reject(location + ".timeout", "Run needs a timeout failure bound")
                if kind == "unattended" and (not isinstance(value.get("answer"), str) or not value["answer"].strip()):
                    reject(location + ".answer", "unattended installer needs an answer file")
    return findings


CHECKS = {"gates": gates, "pins": pins, "hashes": hashes, "patches": patches, "psram": psram, "baseline": baseline}

if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[1] not in CHECKS:
        sys.exit(f"Usage: rules.py {{{'|'.join(CHECKS)}}} [FIRMWARE] [BASELINE]")
    sys.exit(1 if CHECKS[sys.argv[1]]() else 0)
