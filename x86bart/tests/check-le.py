import runpy
import struct
from pathlib import Path

modules = runpy.run_path(Path(__file__).resolve().parents[1] / "tools/le.py")["modules"]

d = bytearray(0x200 + 8192 + 16)
d[:2] = b"LE"
struct.pack_into("<H", d, 8, 2)
for i, n in {
    0x14: 3,
    0x28: 4096,
    0x2C: 16,
    0x40: 0xC4,
    0x44: 2,
    0x48: 0xF4,
    0x68: 0x100,
    0x6C: 0x110,
    0x80: 0x200,
}.items():
    struct.pack_into("<I", d, i, n)
struct.pack_into("<6I", d, 0xC4, 4104, 0, 0x2045, 1, 2, 0)
struct.pack_into("<6I", d, 0xDC, 24, 0x2000, 0x2045, 3, 1, 0)
d[0xF4:0x100] = bytes.fromhex("00000200 00000100 00000300")
a = struct.pack("<BBhBH", 7, 0, 4095, 2, 12) + struct.pack(
    "<BBBBHhh", 40, 0, 2, 2, 4, 0x10, 0x20
)
b = struct.pack("<BBhBH", 7, 0, -1, 2, 12)
struct.pack_into("<4I", d, 0x100, 0, len(a), len(a + b), len(a + b))
d[0x110 : 0x110 + len(a + b)] = a + b
d[0x200:0x1200] = b"A" * 4096
d[0x1200:0x2200] = b"B" * 4096
d[0x2200:] = b"C" * 16
m = modules(d)[""]
assert m.objects[0].data == b"B" * 4096 + b"A" * 8
assert m.objects[1].data == b"C" * 16 + bytes(8)
assert len(m.objects[0].fixups) == 3
out = m.relocated(1, [0x20000000, 0x30000000])
assert struct.unpack_from("<I", out, 4095) == (0x3000000C,)
assert struct.unpack_from("<I", out, 0x10) == (0xFFFFFF0,)
assert struct.unpack_from("<I", out, 0x20) == (0xFFFFFE0,)
print("LE page map, cross-page fixup and relative source list passed")
