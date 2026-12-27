#!/usr/bin/env python3
import argparse
import collections
import io
import random
import runpy
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
TOOLS = HERE.parent / "tools"
sys.path.insert(0, str(TOOLS))

import dosdriver

Fat = runpy.run_path(str(HERE.parent / "emulator/arm64/fat_disk_image.py"))["Fat"]
MODES = ((False, False), (True, False), (False, True), (True, True))


def c_load(frinc, path, work, short, primary):
    image, layout = work / "image", work / "layout"
    options = ["--short-final-page"] * short + ["--dos-primary"] * primary
    done = subprocess.run([frinc, "load", path, image, layout, *options], capture_output=True, text=True)
    if done.returncode == 1:
        return None, done.stderr.strip().splitlines()[-1].split(": ", 2)[2]
    if done.returncode:
        raise SystemExit(f"{path}: frinc load died with {done.returncode}\n{done.stderr}")
    lines = [line.split() for line in layout.read_text().splitlines()]
    return (
        image.read_bytes(),
        int(lines[0][1], 16),
        (int(lines[1][1], 16), int(lines[1][2], 16)),
        [int(line[0], 16) for line in lines[2:]],
        done.stderr,
    ), None


def detect_packer(data, loaded):
    if data[28:32] == b"LZ91":
        return "lzexe"
    if data[30:36] == b"PKLITE":
        return "pklite"
    if data[:2] == b"MZ" and data[6:8] == b"\0\0":
        header = 16 * int.from_bytes(data[8:10], "little")
        if not data[header:].startswith(loaded):
            return "exepack or slr"
    return None


def c_driver(frinc, path):
    done = subprocess.run([frinc, "driver", path], capture_output=True, text=True)
    if done.returncode not in (0, 1):
        raise SystemExit(f"{path}: frinc driver died with {done.returncode}\n{done.stderr}")
    return tuple(int(x, 16) for x in done.stdout.split()) if not done.returncode else done.stderr.strip().split(": ", 2)[2]


def python_driver(data):
    try:
        return tuple(dosdriver.entry_points(data))
    except ValueError as error:
        return str(error)


class Check:
    def __init__(self, frinc, reference, work):
        self.frinc, self.reference, self.work = frinc, reference, work
        self.count = collections.Counter()
        self.failures = []

    def fail(self, name, what):
        self.failures.append(f"{name}: {what}")

    def compare(self, name, suffix, data, label):
        path = self.work / f"input{suffix}"
        path.write_bytes(data)
        chains = []
        for short, primary in MODES:
            expected, message = c_load(self.reference, path, self.work, short, primary)
            actual, error = c_load(self.frinc, path, self.work, short, primary)
            self.count[f"{label} load comparisons"] += 1
            mode = f"short={short} primary={primary}"
            if (expected is None) != (actual is None):
                self.fail(name, f"{mode}: reference {message or bool(expected)}, new {error or bool(actual)}")
            elif expected is None:
                self.count[f"{label} rejected by both"] += 1
                if message != error:
                    self.fail(name, f"{mode}: message {message!r} against {error!r}")
            else:
                self.count[f"{label} accepted by both"] += 1
                for field, left, right in zip(("image", "lo", "entry", "fixups", "notes"), expected, actual):
                    if left != right:
                        self.fail(name, f"{mode}: {field} differs")
                if found := detect_packer(data, expected[0]):
                    chains.append(found)
                if expected[0][:4] == b"\xff" * 4:
                    loaded = self.work / "loaded"
                    loaded.write_bytes(expected[0])
                    self.count[f"{label} driver headers in loaded images"] += 1
                    if not python_driver(expected[0]) == c_driver(self.reference, loaded) == c_driver(self.frinc, loaded):
                        self.fail(name, f"{mode}: driver entries of the loaded image differ")
        self.count[f"{label} inputs"] += 1
        if chains:
            self.count[f"{label} packed inputs: {chains[0]}"] += 1
        if data[28:32] == b"LZ91":
            self.unlz(name, path, label)
        return path, bool(chains) or data[28:32] == b"LZ91"

    def unlz(self, name, path, label):
        results = []
        for program, stem in ((self.reference, "before"), (self.frinc, "after")):
            image, relocations = self.work / f"{stem}.bin", self.work / f"{stem}.rel"
            image.unlink(missing_ok=True)
            relocations.unlink(missing_ok=True)
            done = subprocess.run([program, "unlz", path, image, relocations], capture_output=True, text=True)
            results.append(
                (done.returncode, done.stderr, *(p.read_bytes() if p.is_file() else None for p in (image, relocations)))
            )
        self.count[f"{label} unlz comparisons"] += 1
        if results[0] != results[1]:
            self.fail(name, "frinc unlz differs from the reference")

    def compare_drivers_and_members(self, name, path, data):
        self.count["driver comparisons"] += 1
        if not python_driver(data) == c_driver(self.reference, path) == c_driver(self.frinc, path):
            self.fail(name, "driver entries differ")
        expected, actual = (
            [tuple(map(int, line.split())) for line in subprocess.run(
                [program, "members", path], capture_output=True, text=True, check=True).stdout.splitlines()]
            for program in (self.reference, self.frinc))
        self.count["member scans"] += 1
        self.count["embedded members"] += len(expected)
        if expected != actual:
            self.fail(name, "embedded members differ")
        return expected


def contents(name, data):
    suffix = Path(name).suffix.lower()
    if suffix in (".img", ".ima"):
        try:
            members = sorted(Fat(data).files())
        except Exception as error:
            print(f"not opened, read as one file: {name}: {type(error).__name__}: {error}")
        else:
            for member, inner in members:
                yield from contents(f"{name}:{member}", inner)
            return
    elif zipfile.is_zipfile(io.BytesIO(data)):
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            for member in archive.infolist():
                if not member.is_dir():
                    try:
                        inner = archive.read(member)
                    except (NotImplementedError, RuntimeError, ValueError, zipfile.BadZipFile) as error:
                        print(f"not opened: {name}:{member.filename}: {error}")
                    else:
                        yield from contents(f"{name}:{member.filename}", inner)
    yield name, suffix, data


def gather(sources):
    seen = set()
    for source in sources:
        paths = sorted(p for p in source.rglob("*") if p.is_file()) if source.is_dir() else [source]
        for path in paths:
            for name, suffix, data in contents(str(path), path.read_bytes()):
                if (suffix, data) not in seen:
                    seen.add((suffix, data))
                    yield name, suffix, data


def format_of(suffix, data):
    if data[:2] == b"MZ":
        return "MZ"
    if suffix == ".com":
        return "flat COM"
    if suffix in (".sys", ".dos") and data[:4] == b"\xff" * 4:
        return "flat driver"
    return "other"


def mutate(data, rng):
    out = bytearray(data)
    choice = rng.randrange(4)
    if choice == 0:
        del out[rng.randrange(len(out)) :]
    elif choice == 1:
        for _ in range(rng.randrange(1, 8)):
            out[rng.randrange(min(len(out), 64))] = rng.randrange(256)
    elif choice == 2:
        for _ in range(rng.randrange(1, 8)):
            out[rng.randrange(len(out))] ^= 1 << rng.randrange(8)
    else:
        at = rng.randrange(max(1, len(out) - 1024), len(out))
        out[at] = rng.choice((0, 1, 0x7F, 0x80, 0xFF, rng.randrange(256)))
    return bytes(out)


def main():
    parser = argparse.ArgumentParser(description="Compare the cle library with a reference build")
    parser.add_argument("--frinc", required=True, type=Path)
    parser.add_argument("--reference", required=True, type=Path, help="frinc built before the change")
    parser.add_argument("--mutants", type=int, default=0, help="damaged copies of each packed input")
    parser.add_argument("inputs", nargs="+", type=Path, help="disk images, files or folders")
    args = parser.parse_args()
    reference = args.reference.resolve()
    with tempfile.TemporaryDirectory() as tmp:
        check = Check(args.frinc.resolve(), reference, Path(tmp))
        packed, members = [], {}
        for name, suffix, data in gather(args.inputs):
            check.count[f"distinct files: {format_of(suffix, data)}"] += 1
            path, is_packed = check.compare(name, suffix, data, "file")
            for offset, size, *_ in check.compare_drivers_and_members(name, path, data):
                members.setdefault(data[offset : offset + size], f"{name}@{offset}")
            if is_packed:
                packed.append((name, suffix, data))
        for data, name in members.items():
            _, is_packed = check.compare(name, ".exe", data, "member")
            if is_packed:
                packed.append((name, ".exe", data))
        rng = random.Random(0)
        for name, suffix, data in packed:
            for i in range(args.mutants):
                check.compare(f"{name} mutant {i}", suffix, mutate(data, rng), "mutant")
    for key, value in sorted(check.count.items()):
        print(f"{value:7} {key}")
    for failure in check.failures[:60]:
        print(f"FAIL {failure}")
    print(f"{len(check.failures)} differences")
    sys.exit(1 if check.failures or not check.count["distinct files: MZ"] else 0)


if __name__ == "__main__":
    main()
