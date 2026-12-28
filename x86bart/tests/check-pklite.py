import runpy
import struct
import tempfile
from pathlib import Path

tools = Path(__file__).resolve().parents[1] / "tools"
load = runpy.run_path(str(tools / "frinc.py"))["load"]


TABLE = bytes.fromhex(
    "01 02 00 00 03 04 05 06 00 00 00 00 00 00 00 00 07 08 09 0a 0b 0c 0d"
)


def scrambled():
    image = bytearray(160)
    image[:6] = bytes.fromhex("b8 00 00 ba 34 12")
    image[0x33:0x46] = bytes.fromhex(
        "b9 2d 00 be 9c 01 8b fe fd 49 74 07 ad 92 03 c2 ab eb f6"
    )
    plain = bytes.fromhex(
        "be 9e 01 03 f2 8b ca d1 e9 f3 a5 ac 32 c2 aa b1 0a ac 02 c8"
        "80 eb 21 86 df fe c7 ac 8a d8 ad 86 e0 97"
    ).ljust(0x58, b"\x90")
    key = 0x1234
    for at in range(0x56, -1, -2):
        key = struct.unpack_from("<H", plain, at)[0] - key & 0xFFFF
        struct.pack_into("<H", image, 0x46 + at, key)
    return image + bytes.fromhex("f8 06 6e 6c 6e 03 ff 01 00 00 01 ff ff")


def packed(version):
    extra = version & 0x1000
    if version == 0x1114:
        image = scrambled()
    else:
        image = bytearray(160)
        image[0] = 0xB8
        at = 0x48 if version == 0x0100 else 0x44
        image[at : at + 12] = bytes.fromhex("fd 8c db 53 81 c3 1a 00 03 da 8c cd")
        if extra:
            image[0x54:0x58] = bytes.fromhex("ac 32 c2 aa")
        image[-len(TABLE) - 1] = 24 if extra else 9
        image[-len(TABLE) :] = TABLE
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
        version,
    )
    header[30:36] = b"PKlite" if version == 0x0201 else b"PKLITE"
    if not extra:
        struct.pack_into(
            "<13H", header, 82, 38, 1, 1, 2, 0, 0xFFFF, 0, 0x100, 0, 3, 0, 28, 0
        )
    return header + image


def main():
    with tempfile.TemporaryDirectory() as name:
        work = Path(name)
        for version in (0x0100, 0x010F, 0x0201, 0x1114, 0x310D):
            path = work / "sample.exe"
            path.write_bytes(packed(version))
            image, lo, entry, fixups = load(path, work)
            assert image == b"ab\x83abc"
            assert (lo, entry, fixups) == (0x20000, (0x2000, 3), [1])
    print(
        "PKLITE literal, history match, end marker, relocation and entry passed in five versions"
    )


if __name__ == "__main__":
    main()
