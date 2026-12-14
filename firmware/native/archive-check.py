#!/usr/bin/env python3

import os
import random
import shutil
import subprocess
import sys
import unicodedata
import zipfile
from pathlib import Path

FIXED_TIME = 946728000
SOURCE = {
    "Games/readme.txt": b"Zip and unzip on the Device\r\n",
    "Games/empty.dat": b"",
    "Games/random.bin": random.Random(386).randbytes(3 << 20),
    "Games/zeros.img": bytes(4 << 20),
    "Games/sub dir/nested/deep.txt": b"Deep inside\r\n",
    "Games/\u00dcn\u00efcode.txt": b"Unicode name\r\n",
}
EMPTY_FOLDERS = {"Games/empty folder"}
failures = 0


def report(ok, text):
    global failures
    print(f"{'ok  ' if ok else 'FAIL'} archive {text}")
    failures += 0 if ok else 1


def run(*command):
    return subprocess.run([str(part) for part in command], capture_output=True, text=True, errors="replace")


def fresh(path):
    shutil.rmtree(path, ignore_errors=True)
    path.mkdir(parents=True)
    return path


def tree(root):
    files, folders = {}, set()
    for path in root.rglob("*"):
        relative = unicodedata.normalize("NFC", path.relative_to(root).as_posix())
        if path.is_dir():
            folders.add(relative)
        else:
            files[relative] = path.read_bytes()
    return files, folders


def wanted():
    folders = set(EMPTY_FOLDERS)
    for name in SOURCE:
        folders.update(parent.as_posix() for parent in Path(name).parents if parent.as_posix() != ".")
    return SOURCE, folders


def same(root, text, ascii_only=False):
    got, want = tree(root), wanted()
    if ascii_only:
        want = ({name: content for name, content in want[0].items() if name.isascii()}, want[1])
    equal = [name for name in want[0] if got[0].get(name) == want[0][name]]
    report(got[0].keys() == want[0].keys() and len(equal) == len(want[0]) and got[1] == want[1],
           f"{text}: {len(equal)} of {len(want[0])} files byte for byte, {len(got[1])} of {len(want[1])} folders")


def make_source(work):
    source = fresh(work / "source")
    for name, content in SOURCE.items():
        (source / name).parent.mkdir(parents=True, exist_ok=True)
        (source / name).write_bytes(content)
    for name in EMPTY_FOLDERS:
        (source / name).mkdir(parents=True)
    for path in sorted(source.rglob("*"), reverse=True):
        os.utime(path, (FIXED_TIME, FIXED_TIME))
    return source


def check_ours_read_by_others(tool, work, source):
    ours = work / "ours.zip"
    result = run(tool, "zip", source / "Games", ours)
    report(result.returncode == 0, f"zips a folder {result.stderr.strip()}")
    tested = run("/usr/bin/unzip", "-tq", ours)
    report(tested.returncode == 0, f"/usr/bin/unzip -t finds no errors: {tested.stdout.strip()}")
    ascii_names = [name for name in run("/usr/bin/unzip", "-Z1", ours).stdout.split("\n") if name.isascii() and name]
    target = fresh(work / "by-unzip")
    run("/usr/bin/unzip", "-q", ours, *ascii_names, "-d", target)
    same(target, "/usr/bin/unzip reads ours, names in ASCII", ascii_only=True)
    target = fresh(work / "by-ditto")
    run("/usr/bin/ditto", "-x", "-k", ours, target)
    same(target, "ditto reads ours")
    target = fresh(work / "by-bsdtar")
    run("bsdtar", "-xf", ours, "-C", target)
    same(target, "bsdtar reads ours")
    single = work / "single.zip"
    run(tool, "zip", source / "Games" / "readme.txt", single)
    listing = run("/usr/bin/unzip", "-Z1", single).stdout.split()
    report(listing == ["readme.txt"], f"zips a single file under its own name: {listing}")


def check_others_read_by_ours(tool, work, source):
    archives = {
        "/usr/bin/zip": ["/usr/bin/zip", "-q", "-r"],
        "/usr/bin/zip -0 (stored)": ["/usr/bin/zip", "-q", "-r", "-0"],
        "/usr/bin/zip -fz (zip64)": ["/usr/bin/zip", "-q", "-r", "-fz"],
    }
    for name, command in archives.items():
        archive = work / "theirs.zip"
        archive.unlink(missing_ok=True)
        subprocess.run(command + [str(archive), "Games"], cwd=source, check=True)
        target = fresh(work / "from-theirs")
        result = run(tool, "unzip", archive, target)
        report(result.returncode == 0, f"unzips the archive of {name} {result.stderr.strip()}")
        same(target, f"ours reads {name}")
    archive = work / "ditto.zip"
    subprocess.run(["/usr/bin/ditto", "-c", "-k", "--norsrc", "--noextattr", "--noqtn", "--keepParent",
                    str(source / "Games"), str(archive)], check=True)
    target = fresh(work / "from-ditto")
    result = run(tool, "unzip", archive, target)
    report(result.returncode == 0, f"unzips the archive of ditto {result.stderr.strip()}")
    same(target, "ours reads ditto")
    archive = work / "bsdtar.zip"
    subprocess.run(["bsdtar", "--format", "zip", "-cf", str(archive), "-C", str(source), "Games"], check=True)
    target = fresh(work / "from-bsdtar")
    result = run(tool, "unzip", archive, target)
    report(result.returncode == 0, f"unzips the archive of bsdtar {result.stderr.strip()}")
    same(target, "ours reads bsdtar")


def refused(tool, work, name, archive, message):
    target = fresh(work / "refused" / name)
    result = run(tool, "unzip", archive, target)
    error = result.stderr.strip()
    escaped = list((work / "refused").glob("**/evil*")) + list(work.glob("evil*")) + list(Path("/tmp").glob("evil-esp386dx*"))
    report(result.returncode == 1 and message in error and not escaped and not any(target.iterdir()),
           f"refuses {name}: {error}")


def zip_with(path, names, compression=zipfile.ZIP_DEFLATED):
    with zipfile.ZipFile(path, "w", compression) as archive:
        for name in names:
            archive.writestr(name, b"must not be written\r\n")
    return path


def check_refusals(tool, work, source):
    bad = fresh(work / "bad")
    for name, entry in {
        "a parent path": "../evil.txt",
        "a nested parent path": "safe/../../evil.txt",
        "an absolute path": "/tmp/evil-esp386dx.txt",
        "a backslash parent path": "..\\evil.txt",
        "a drive letter": "C:/evil.txt",
    }.items():
        refused(tool, work, name, zip_with(bad / "traversal.zip", ["fine.txt", entry]), "points outside the target folder")
    subprocess.run(["/usr/bin/zip", "-q", "-P", "secret", str(bad / "encrypted.zip"), "Games/readme.txt"],
                   cwd=source, check=True)
    refused(tool, work, "an encrypted archive", bad / "encrypted.zip", "is encrypted")
    refused(tool, work, "an LZMA archive", zip_with(bad / "lzma.zip", ["fine.txt"], zipfile.ZIP_LZMA),
            "compression method other than stored or deflate")
    os.symlink("readme.txt", source / "Games" / "link")
    try:
        subprocess.run(["/usr/bin/zip", "-q", "-y", str(bad / "symlink.zip"), "Games/link"], cwd=source, check=True)
    finally:
        (source / "Games" / "link").unlink()
    refused(tool, work, "a symbolic link", bad / "symlink.zip", "is a symbolic link")
    with zipfile.ZipFile(bad / "directory.zip", "w", zipfile.ZIP_STORED) as archive:
        for number in range(8000):
            archive.writestr(f"{number:05d}-" + "n" * 60 + ".txt", b"")
    refused(tool, work, "a central directory beyond the archive memory", bad / "directory.zip",
            "the Device sets aside for archive work")
    (bad / "garbage.zip").write_bytes(b"not a zip archive at all")
    refused(tool, work, "a file that is no zip archive", bad / "garbage.zip", "is not a zip archive")
    corrupt = bytearray((work / "ours.zip").read_bytes())
    corrupt[corrupt.index(b"random.bin") + 4096] ^= 0xFF
    (bad / "corrupt.zip").write_bytes(corrupt)
    target = fresh(work / "refused" / "corrupt")
    result = run(tool, "unzip", bad / "corrupt.zip", target)
    report(result.returncode == 1 and "Cannot extract" in result.stderr and not (target / "Games/random.bin").exists(),
           f"stops at damaged data and removes the partial file: {result.stderr.strip()}")
    target = fresh(work / "twice")
    run(tool, "unzip", work / "ours.zip", target)
    (target / "Games/readme.txt").write_bytes(b"kept\r\n")
    result = run(tool, "unzip", work / "ours.zip", target)
    report(result.returncode == 1 and "exists already" in result.stderr and
           (target / "Games/readme.txt").read_bytes() == b"kept\r\n",
           f"never overwrites, checked before writing: {result.stderr.strip()}")


def peak(command):
    result = subprocess.run(["/usr/bin/time", "-l"] + [str(part) for part in command], capture_output=True, text=True)
    memory = next(int(line.split()[0]) for line in result.stderr.splitlines() if "maximum resident set size" in line)
    return result.returncode, memory


def check_traversal(tool, work):
    root = fresh(work / "deep")
    folder = root
    expected = {}
    for level in range(120):
        folder = folder / "d"
        folder.mkdir()
        sibling = folder / "file"
        data = str(level).encode()
        sibling.write_bytes(data)
        expected[sibling.relative_to(work).as_posix()] = data
    archive = work / "deep.zip"
    result = run(tool, "zip", root, archive)
    report(result.returncode == 0, f"zips 120 nested directories {result.stderr.strip()}")
    if result.returncode == 0:
        with zipfile.ZipFile(archive) as zipped:
            files = {entry.filename: zipped.read(entry) for entry in zipped.infolist() if not entry.is_dir()}
            report(files == expected, "restores parent paths across nested directories")
    os.mkfifo(folder / "unsupported")
    partial = work / "partial.zip"
    result = run(tool, "zip", root, partial)
    report(result.returncode == 1 and "neither a file nor a folder" in result.stderr and not partial.exists(),
           "removes the partial archive after a deeply nested failure")


def check_memory(tool, work):
    large = fresh(work / "large")
    with open(large / "disk.img", "wb") as image:
        generator = random.Random(1)
        for block in range(64):
            image.write(generator.randbytes(1 << 19) + bytes(1 << 19))
    archive = work / "large.zip"
    zipped, zip_memory = peak([tool, "zip", large / "disk.img", archive])
    target = fresh(work / "large-out")
    unzipped, unzip_memory = peak([tool, "unzip", archive, target])
    equal = (target / "disk.img").read_bytes() == (large / "disk.img").read_bytes()
    report(zipped == 0 and unzipped == 0 and equal and max(zip_memory, unzip_memory) < 8 << 20,
           f"a 64 MiB file goes through in {zip_memory >> 10} KiB (zip) and {unzip_memory >> 10} KiB (unzip) of resident memory")
    shutil.rmtree(large)
    shutil.rmtree(target)
    archive.unlink()


def main():
    if len(sys.argv) != 2:
        sys.exit("Usage: archive-check.py BUILD_DIRECTORY")
    build_directory = Path(sys.argv[1]).resolve()
    tool, work = build_directory / "archive-tool", fresh(build_directory / "archive")
    source = make_source(work)
    check_ours_read_by_others(tool, work, source)
    check_others_read_by_ours(tool, work, source)
    check_refusals(tool, work, source)
    check_traversal(tool, work)
    check_memory(tool, work)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
