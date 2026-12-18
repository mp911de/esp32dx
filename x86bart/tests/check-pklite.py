import runpy
import struct
import sys
import tempfile
from pathlib import Path

tools = Path(__file__).resolve().parents[1] / "tools"
sys.path.insert(0, str(tools))
load_image = runpy.run_path(str(tools / "translate-mov.py"))["load_image"]


def packed(extra):
    image = bytearray(160)
    image[0] = 0xB8
    image[0x44:0x50] = bytes.fromhex("fd 8c db 53 81 c3 1a 00 03 da 8c cd")
    if extra:
        image[0x54:0x58] = bytes.fromhex("ac 32 c2 aa")
    table = bytes.fromhex(
        "01 02 00 00 03 04 05 06 00 00 00 00 00 00 00 00 07 08 09 0a 0b 0c 0d"
    )
    image[-len(table) - 1] = 24 if extra else 9
    image[-len(table) :] = table
    if extra:
        image.extend(bytes.fromhex("f8 0e 6e 6c 6e 03 ff 01 00 01 00 ff ff"))
    else:
        image.extend(bytes.fromhex("c8 06 61 62 63 03 ff 01 00 00 01 00 00"))
    image.extend(struct.pack("<4H", 0, 0x100, 0, 3))
    header = bytearray(128)
    struct.pack_into(
        "<15H",
        header,
        0,
        0x5A4D,
        128 + len(image),
        1,
        0,
        8,
        0,
        0xFFFF,
        0,
        0x100,
        0,
        0x100,
        0xFFF0,
        82,
        0,
        0x310D if extra else 0x010F,
    )
    header[30:36] = b"PKLITE"
    if not extra:
        struct.pack_into(
            "<13H", header, 82, 38, 1, 1, 2, 0, 0xFFFF, 0, 0x100, 0, 3, 0, 28, 0
        )
    return header + image


def main():
    with tempfile.TemporaryDirectory() as name:
        work = Path(name)
        for extra in (False, True):
            path = work / "sample.exe"
            path.write_bytes(packed(extra))
            image, lo, entry, fixups = load_image(path, work)
            assert image == b"ab\x83abc"
            assert (lo, entry, fixups) == (0x20000, (0x2000, 3), [1])
    print(
        "PKLITE literal, history match, end marker, relocation and entry passed in both encodings"
    )


if __name__ == "__main__":
    main()
