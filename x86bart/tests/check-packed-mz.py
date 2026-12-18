import argparse
import runpy
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "tools"))
import exepack
import slr


def check(path, data, folder):
    if data[:2] != b"MZ" or len(data) < 28:
        return False
    last, pages, nr, paragraphs = struct.unpack_from("<4H", data, 2)
    end = (pages - 1) * 512 + (last or 512)
    if nr or not 28 <= paragraphs * 16 < end <= len(data):
        return False
    ip, cs = struct.unpack_from("<HH", data, 20)
    packed = data[paragraphs * 16 : end]
    result = exepack.unpack(packed, cs, ip) or slr.unpack(packed, cs, ip)
    if result is None:
        return False
    image, cs, ip, fixups = result
    original = folder / "original.mz"
    snapshot = folder / "guest.bin"
    original.write_bytes(data)
    for base in (0x1100, 0x2301, 0x293D, 0x4010):
        expected = bytearray(image)
        for pos in fixups:
            value = struct.unpack_from("<H", image, pos)[0]
            struct.pack_into("<H", expected, pos, (value + base) & 65535)
        subprocess.run(
            [
                folder / "oracle",
                original,
                hex(base),
                hex(cs),
                hex(ip),
                str(len(expected)),
                snapshot,
            ],
            check=True,
        )
        if snapshot.read_bytes() != expected:
            raise ValueError(f"{path} at {base:04x}: x86 unpacked bytes differ")
    print(f"{path}: {len(image)} bytes, {len(fixups)} fixups, four load bases")
    return True


def main():
    parser = argparse.ArgumentParser(
        description="Compare EXEPACK and SLR decoding with the original x86 unpackers"
    )
    parser.add_argument("--image", required=True, type=Path)
    parser.add_argument(
        "--tiny386", required=True, type=Path, help="directory containing i386.c"
    )
    parser.add_argument("--cc", default="cc")
    args = parser.parse_args()
    fat = runpy.run_path(str(HERE.parents[1] / "firmware/native/net-fat.py"))["Fat"](
        args.image.read_bytes()
    )
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        subprocess.run(
            [
                args.cc,
                "-std=gnu17",
                "-O1",
                "-I",
                args.tiny386,
                HERE / "packed-mz-oracle.c",
                "-o",
                folder / "oracle",
            ],
            check=True,
        )
        passed = sum(
            check(name, fat.read(name), folder) for name in sorted(fat.files())
        )
        if not passed:
            raise SystemExit("no supported packed executables found")
        print(f"{passed} file images matched original x86 at entry")


if __name__ == "__main__":
    main()
