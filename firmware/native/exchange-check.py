#!/usr/bin/env python3

import hashlib
import os
import shutil
import subprocess
import sys
from pathlib import Path

FIXED_TIME = 946728000
BIG = "".join(f"LINE {n:05d} OF THE EXCHANGE DISC\r\n" for n in range(1, 20001)).encode()
BINARY = bytes(range(256)) * 1000 + b"tail"
ONE = [
    ("Read me.txt", b"Exchange disc one\r\n", "READ_M~1.TXT"),
    ("UPPER.TXT", b"Upper case name\r\n", "UPPER.TXT"),
    ("lower.txt", b"Lower case name\r\n", "LOWER.TXT"),
    ("Long file name.text", b"Second long name\r\n", "LONG_F~2.TEX"),
    ("Long file name 2.text", b"First long name\r\n", "LONG_F~1.TEX"),
    ("a-b.c.d", b"Dots and dashes\r\n", "A_B_C~1.D"),
    ("empty.dat", b"", "EMPTY.DAT"),
    ("BIG.TXT", BIG, "BIG.TXT"),
    ("binary.bin", BINARY, "BINARY.BIN"),
    ("Deep/L2/L3/L4/L5/L6/L7/NOTE.TXT", b"Seven levels down\r\n", "DEEP/L2/L3/L4/L5/L6/L7/NOTE.TXT"),
    ("Ünïcode.txt", b"Unicode name\r\n", "_N_COD~1.TXT"),
    ("aux.txt", b"A DOS device name\r\n", "AUX~1.TXT"),
    (".hidden", b"Never on the disc\r\n", None),
    ("Deep/._junk", b"Never on the disc\r\n", None),
]
TWO = [entry for entry in ONE if entry[0] not in ("UPPER.TXT", "Read me.txt")] + [
    ("Read me.txt", b"Exchange disc two\r\n", "READ_M~1.TXT"),
    ("NEW.TXT", b"Added for disc two\r\n", "NEW.TXT"),
]
CHANGE = "".join(f"LINE {n:06d} BEFORE THE CHANGE.\r\n" for n in range(1, 1921)).encode()
BEFORE = [("CHANGE.TXT", CHANGE, "CHANGE.TXT"), ("DISC.TXT", b"The disc before the change\r\n", "DISC.TXT")]
AFTER = [("CHANGE.TXT", CHANGE.replace(b"BEFORE", b"AFTER "), "CHANGE.TXT"), ("DISC.TXT", b"The disc after the change\r\n", "DISC.TXT")]
failures = 0


def report(ok, text):
    global failures
    print(f"{'ok  ' if ok else 'FAIL'} exchange {text}")
    failures += 0 if ok else 1


def make_folder(folder, entries):
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    for source, content, _ in entries:
        path = folder / source
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content)
    for path in sorted(folder.rglob("*"), reverse=True) + [folder]:
        os.utime(path, (FIXED_TIME, FIXED_TIME), follow_symlinks=False)


def expected(entries):
    files = {disc: content for _, content, disc in entries if disc}
    folders = {str(Path(disc).parent) for disc in files} - {"."}
    for folder in list(folders):
        folders.update(str(parent) for parent in Path(folder).parents if str(parent) != ".")
    return files, folders


def tree(root):
    files, folders = {}, set()
    for path in root.rglob("*"):
        relative = path.relative_to(root).as_posix()
        if path.is_dir():
            folders.add(relative)
        else:
            files[relative] = path.read_bytes()
    return files, folders


def build(tool, folder, iso):
    return subprocess.run([str(tool), str(folder), str(iso)], capture_output=True, text=True)


def read_with_bsdtar(iso, target):
    shutil.rmtree(target, ignore_errors=True)
    target.mkdir(parents=True)
    subprocess.run(["bsdtar", "-xf", str(iso), "-C", str(target)], check=True)
    return tree(target)


def check_disc(tool, work, name, entries):
    folder, iso = work / name, work / f"{name}.iso"
    result = build(tool, folder, iso)
    report(result.returncode == 0, f"{name}.iso built from a folder with awkward names {result.stderr.strip()}")
    want = expected(entries)
    got = read_with_bsdtar(iso, work / f"{name}-bsdtar")
    report(got[1] == want[1], f"{name}.iso folders as bsdtar reads them: {sorted(got[1])}")
    report(sorted(got[0]) == sorted(want[0]), f"{name}.iso names as bsdtar reads them: {sorted(got[0])}")
    same = [path for path in want[0] if got[0].get(path) == want[0][path]]
    report(len(same) == len(want[0]), f"{name}.iso {len(same)} of {len(want[0])} files byte for byte as bsdtar reads them")
    digest = hashlib.sha256(iso.read_bytes()).hexdigest()
    pins = dict(line.split()[::-1] for line in Path(__file__).with_name("exchange.sha256").read_text().splitlines())
    report(digest == pins[iso.name], f"{name}.iso matches the original serializer pin")
    subprocess.run([str(tool.with_name("exchange-reader-test")), str(folder), str(iso)], check=True)
    build(tool, folder, iso)
    report(hashlib.sha256(iso.read_bytes()).hexdigest() == digest, f"{name}.iso is the same byte for byte when built again")


def refused(tool, work, name, prepare, message):
    folder, iso = work / "refused" / name, work / "refused" / f"{name}.iso"
    shutil.rmtree(work / "refused", ignore_errors=True)
    folder.mkdir(parents=True)
    prepare(folder)
    result = build(tool, folder, iso)
    error = result.stderr.strip()
    report(result.returncode == 1 and message in error and not iso.exists(), f"refuses {name}: {error}")


def huge_file(folder):
    with open(folder / "huge.img", "wb") as image:
        image.truncate(2**31)


def check_refusals(tool, work):
    refused(tool, work, "nine-levels", lambda folder: (folder / "1/2/3/4/5/6/7/8").mkdir(parents=True),
            "is nested too deep")
    refused(tool, work, "two-gib-file", huge_file, "is 2 GiB or larger")
    refused(tool, work, "2048-entries", lambda folder: [(folder / f"F{n:04d}.TXT").touch() for n in range(2048)],
            "more than 2047 files and folders")
    refused(tool, work, "64-folders", lambda folder: [(folder / f"D{n:02d}").mkdir() for n in range(64)],
            "more than 64 folders")
    refused(tool, work, "long-names", lambda folder: [(folder / (f"{n:03d}" + "n" * 117)).touch() for n in range(300)],
            "names in the folder are longer")
    refused(tool, work, "fifo", lambda folder: os.mkfifo(folder / "pipe"), "is neither a file nor a folder")
    result = build(tool, work / "missing", work / "missing.iso")
    report(result.returncode == 1 and "is not a folder" in result.stderr, f"refuses a missing folder: {result.stderr.strip()}")
    inside = work / "inside"
    make_folder(inside, [("A.TXT", b"a\r\n", "A.TXT")])
    result = build(tool, inside, inside / "disc.iso")
    listing = subprocess.run(["bsdtar", "-tf", str(inside / "disc.iso")], capture_output=True, text=True).stdout.split()
    report(result.returncode == 0 and "A.TXT" in listing and "DISC.ISO" not in listing,
           f"leaves its own output out when it lies inside the folder: {listing}")


def check_memory(tool, work):
    folder = work / "large"
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    with open(folder / "disk.img", "wb") as image:
        for block in range(64):
            image.write(bytes([block]) * (1 << 20))
    result = subprocess.run(["/usr/bin/time", "-l", str(tool), str(folder), str(work / "large.iso")],
                            capture_output=True, text=True)
    peak = next(int(line.split()[0]) for line in result.stderr.splitlines() if "maximum resident set size" in line)
    report(result.returncode == 0 and peak < 8 << 20,
           f"builds a disc with a 64 MiB file in {peak >> 10} KiB of resident memory")


def main():
    if len(sys.argv) not in (2, 3) or len(sys.argv) == 3 and sys.argv[2] != "--folders":
        sys.exit("Usage: exchange-check.py BUILD_DIRECTORY [--folders]")
    build_directory = Path(sys.argv[1]).resolve()
    tool, work = build_directory / "exchange-iso", build_directory / "exchange"
    work.mkdir(parents=True, exist_ok=True)
    if len(sys.argv) == 3:
        make_folder(work / "one", ONE)
        make_folder(work / "two", TWO)
        make_folder(work / "before", BEFORE)
        make_folder(work / "after", AFTER)
        return 0
    check_disc(tool, work, "one", ONE)
    check_disc(tool, work, "two", TWO)
    check_refusals(tool, work)
    check_memory(tool, work)
    shutil.rmtree(work / "large", ignore_errors=True)
    (work / "large.iso").unlink(missing_ok=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
