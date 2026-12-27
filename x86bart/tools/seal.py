#!/usr/bin/env python3
import struct
import sys
import zlib
from pathlib import Path

FIRMWARE = (Path(__file__).resolve().parents[2] / "firmware/version.txt").read_text().strip()
ABI = 2
HEADER = 80
SLOT = 0x4A000000


def envelope(payload, kind, firmware=FIRMWARE):
    version = firmware.encode("ascii")
    if not 0 < len(version) < 32:
        raise ValueError("invalid firmware version")
    head = struct.pack("<4sHHII", b"BART", ABI, kind, len(payload), SLOT)
    rest = version.ljust(HEADER - 20, b"\0")
    crc = zlib.crc32(payload, zlib.crc32(head + rest))
    return head + struct.pack("<I", crc) + rest + payload


def check(module, kind, firmware=FIRMWARE):
    if not HEADER < len(module) <= HEADER + (3 << 20):
        raise ValueError("invalid module length")
    payload = module[HEADER:]
    if struct.unpack_from("<4sHHII", module) != (b"BART", ABI, kind, len(payload), SLOT):
        raise ValueError("invalid module envelope")
    if module[20:52] != firmware.encode("ascii").ljust(32, b"\0"):
        raise ValueError("module built for another firmware version")
    if struct.unpack_from("<I", module, 16)[0] != zlib.crc32(payload, zlib.crc32(module[:16] + module[20:HEADER])):
        raise ValueError("module checksum differs")


def seal(payload, kind=1, firmware=FIRMWARE):
    if not 0 < len(payload) <= 0x300000:
        raise ValueError("Invalid payload size")
    if kind == 1 and payload[4:8] in (struct.pack("<I", 4), struct.pack("<I", 0x10004), struct.pack("<I", 0x20004)):
        if len(payload) < 256:
            raise ValueError("Incomplete LE module")
        h = struct.unpack_from("<16I", payload)
        slot = 0x4A000000
        if not (
            h[0] == 0x54524142
            and h[2]
            and not h[3]
            and (4 if h[1] == 0x20004 else 16) <= h[4] <= 0xA0000
            and h[5] == 1
            and (h[6] == slot + 256 or (h[1] == 0x20004 and slot + 256 <= h[6] < h[8] and not h[6] % 2))
            and h[7] == (h[4] + 4095) // 4096
            and h[6] < h[8] <= slot + len(payload)
            and h[8] % 4 == 0
            and h[14] == slot + len(payload) - h[4]
            and (
                (h[9] == h[10] == 0 and (h[8] + 2 * h[7] + (3 if h[1] == 0x20004 else 0)) & (~3 if h[1] == 0x20004 else ~0) == h[14])
                or (
                    h[9]
                    and h[10] == (h[8] + 2 * h[7] + 3) & ~3
                    and h[10] + 88 * h[9] == h[14]
                )
            )
            and h[15] == len(payload)
            and payload[132:134] == b"\x01\0"
            and payload[254:256] == b"\x08\0"
        ):
            raise ValueError("Invalid LE module")
        kind = 4
    if kind == 1:
        if len(payload) < 256:
            raise ValueError("Incomplete module header")
        if struct.unpack_from("<H", payload, 254)[0] not in (0, 1, 2, 4, 5, 6, 7):
            raise ValueError("Unknown module mode")
        magic, abi, _, lo, hi, count, slots, shift, signature = struct.unpack_from(
            "<4s8I", payload
        )
        if magic != b"BART" or abi != 1 or not 0 < lo < hi <= 0xA0000:
            raise ValueError("Invalid guest image or ABI")
        if not (
            signature < count <= 1024
            and 14 <= shift <= 30
            and slots == 1 << (32 - shift)
        ):
            raise ValueError("Invalid dispatch table")
        if payload[254:256] == b"\x07\0":
            first, last, ordinal, units = struct.unpack_from("<IIHH", payload, 184)
            if not (
                first <= last
                and ordinal < units
                and any(payload[152:184])
                and any(payload[200:232])
                and struct.unpack_from("<H", payload, 132)[0] == 1
                and payload[150:152] == payload[196:198]
                and signature == 0
            ):
                raise ValueError("invalid DOS bank descriptor")
        if payload[254:256] == b"\x05\0":
            origin, entry, jump, first = struct.unpack_from("<4H", payload, 152)
            copied, destination, terminal = struct.unpack_from("<3H", payload, 216)
            if not jump:
                transfer, offset = struct.unpack_from("<2H", payload, 160)
                valid = (
                    not (first or copied or destination or terminal)
                    and transfer + 5 <= offset <= 0x7C00 - origin * 16
                    and any(payload[222:254])
                )
                limit = 0xA0000
            else:
                valid = (
                    0x7C00 <= first <= 0x7E00 - 56
                    and jump == first + 51
                    and payload[211:216] == struct.pack("<BHH", 0xEA, entry, origin)
                )
                limit = 0x7C00
            if not (
                valid
                and struct.unpack_from("<H", payload, 132)[0] == 1
                and 0x500 <= origin * 16 < 0x7C00
                and origin * 16 + hi - lo <= limit
                and entry < hi - lo
            ):
                raise ValueError("invalid DOS bootstrap handoff")
            if (copied or destination or terminal) and not (
                0 < copied <= hi - lo and destination < copied and terminal < hi - lo
            ):
                raise ValueError("invalid bootstrap copy bounds")
            kind = 5
        if payload[254:256] == b"\x06\0":
            kind = 6
        table, functions, ranges, segments, reloc, image, length = struct.unpack_from(
            "<7I", payload, 36
        )
        base = 0x4A000000
        if length != len(payload) or not base <= image <= base + length - (hi - lo):
            raise ValueError("Invalid guest image extent")
        for address, size in (
            (table, slots * 8),
            (functions, count * 4),
            (ranges, count * 8),
            (segments, count * 2),
            (reloc, 4),
        ):
            if not base + 256 <= address <= base + length - size:
                raise ValueError("Invalid table extent")
        for i in range(count):
            pc = struct.unpack_from("<I", payload, functions - base + i * 4)[0]
            valid = base + 256 <= pc < base + length and not pc % 2
            row, last = i, 0
            while valid and (row or not last):
                if ranges + row * 8 + 8 > base + length:
                    raise ValueError(f"Invalid translation {i}")
                start, end = struct.unpack_from("<II", payload, ranges - base + row * 8)
                row, end = end >> 21, end & 0x1FFFFF
                valid = max(lo, last) <= start < end <= hi and (not row or row >= count)
                last = end
            if not valid:
                raise ValueError(f"Invalid translation {i}")
    return envelope(payload, kind, firmware)


def probes(folder):
    folder.mkdir(parents=True, exist_ok=True)
    tiny = lambda n: struct.pack("<II", 0x513 | (n << 20), 0x8067)
    good = seal(tiny(42), 0)
    for name, data in [
        ("xta", good),
        ("xtb", seal(tiny(43), 0)),
        ("xtbad", good[:-1] + bytes([good[-1] ^ 1])),
        ("xtabi", seal(tiny(42), 0, "other")),
        ("xtcut", good[:-2]),
    ]:
        (folder / (name + ".bin")).write_bytes(data)


if __name__ == "__main__":
    if len(sys.argv) == 3:
        Path(sys.argv[2]).write_bytes(seal(Path(sys.argv[1]).read_bytes()))
    elif len(sys.argv) == 2:
        probes(Path(sys.argv[1]))
    else:
        raise SystemExit("seal.py PAYLOAD OUTPUT | seal.py PROBE-DIRECTORY")
