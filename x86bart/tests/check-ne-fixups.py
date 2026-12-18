import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from win16 import code_segment


def executable(stored, allocation, kind, pos):
    data = bytearray(256)
    data[:2] = b"MZ"
    struct.pack_into("<I", data, 60, 64)
    data[64:66] = b"NE"
    struct.pack_into("<H", data, 64 + 28, 1)
    struct.pack_into("<H", data, 64 + 34, 64)
    struct.pack_into("<H", data, 64 + 50, 4)
    struct.pack_into("<4H", data, 128, 16, len(stored), 0x100, allocation)
    return data + stored + struct.pack("<HBB3H", 1, kind, 0, pos, 1, 0)


def main():
    targets = {}
    image, mutable = code_segment(
        executable(b"\xea\xff\xff", 5, 3, 1), 1, internal_targets=targets
    )
    assert image == b"\xea\xff\xff" and mutable == {1, 2, 3, 4}
    assert targets == {1: (3, (1, 0))}

    words = set()
    targets.clear()
    image, mutable = code_segment(
        executable(b"\x90\x90\xff\xff\x90\x02", 7, 2, 5),
        1,
        word_operands=words,
        internal_targets=targets,
    )
    assert image.endswith(b"\x02") and mutable == {2, 3, 5, 6}
    assert words == {2, 5} and targets == {2: (2, (1, 0)), 5: (2, (1, 0))}


if __name__ == "__main__":
    main()
