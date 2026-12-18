import re
import struct
import sys
from pathlib import Path

source, requests, diagnostics = map(Path, sys.argv[1:])
card = source.read_text()
data = bytearray()
loud = []


def coverage(table, expected):
    body = card.split(f"{table}[256] = {{")[1].split("};")[0]
    rows = {int(key, 16) for key in re.findall(r"\[(0x\w+)\]", body)}
    assert rows == set(expected), (table, sorted(rows.symmetric_difference(expected)))
    print(f"{table}: {len(rows)} rows")


def write(port, value):
    data.extend(struct.pack("<HH", port, value))


def read(port, value):
    write(port, 0x100 | value)


def dsp(*values):
    for value in values:
        write(0x22C, value)


def reply(*values):
    for value in values:
        read(0x22E, 0xFF)
        read(0x22A, value)
    read(0x22E, 0x7F)


def reset():
    write(0x226, 0x81)
    write(0x226, 0x80)
    reply(0xAA)


groups = [
    "03 09 1C 1F 20 2C 30 31 34 35 36 37 45 47 7D 7F 90 91 98 99 D0 D1 D3 D4 D5 D6 D8 D9 DA E1 E3 E7 E8 F2 F3 F8 FC",
    "04 08 0F 10 38 40 E0 E2 E4 F9",
    "05 0E 14 16 17 24 41 42 48 74 75 76 77 80 FA",
]
counts = {op: n for n, group in enumerate(groups) for op in bytes.fromhex(group)}
counts.update(dict.fromkeys(range(0xB0, 0xD0), 3))
coverage("commands", counts)
stubs = bytes.fromhex("03 04 05 08 09 0E 0F 16 17 1F 20 24 2C 30 31 34 35 36 37 38 45 47 74 75 76 77 7D 7F 98 99 E7 F8 F9 FA FC")
responses = {
    0x08: [0xFF], 0x0F: [0xE0], 0x20: [0xFF],
    0xD8: [0], 0xE0: [0x1F], 0xE1: [4, 5], 0xE3: b"COPYRIGHT (C) CREATIVE TECHNOLOGY LTD, 1992.\0",
    0xE8: [0xE0], 0xF9: [0],
}
for op, count in sorted(counts.items()):
    reset()
    dsp(op, *([3] if op == 8 else [0xE0] * count))
    dsp(0xE1)
    reply(*responses.get(op, []), 4, 5)
    if op in stubs or (0xB0 <= op <= 0xCF and op & 0x09):
        loud.append(f"dsp {op:#x}")

reset()
dsp(0xD1, 0xD8, 0xE0, 0x55, 0xD3, 0xD8)
reply(0xFF, 0xAA, 0)


def put(reg, value):
    write(0x224, reg)
    write(0x225, value)


def check(reg, value):
    write(0x224, reg)
    read(0x225, value)


levels = {reg: (0xC0 if reg < 0x36 else 0, 0xF8) for reg in range(0x30, 0x3B)}
levels.update({0x3B: (0, 0xC0), 0x3C: (0x1F, 0x1F),
               0x3D: (0x15, 0x7F), 0x3E: (0x0B, 0x7F), 0x43: (0, 1)})
levels.update(dict.fromkeys(range(0x3F, 0x43), (0, 0xC0)))
levels.update(dict.fromkeys(range(0x44, 0x48), (0x80, 0xF0)))
stereo = {0x22: 0x30, 4: 0x32, 0x26: 0x34, 0x28: 0x36, 0x2E: 0x38}
mono = {2: 0x30, 6: 0x34, 8: 0x36}
coverage("mixer", [*levels, *stereo, *mono, 0, 10, 0x80, 0x81, 0x82])
put(0x0C, 2)
check(0x0C, 0xFF)
loud.extend(["mixer-write 0xc", "mixer-read 0xc"])
put(0x26, 0xAB)
for value in (0, 2):
    put(0x0E, value)
    check(0x0E, 0xFF)
    check(0x26, 0xAB)
put(0, 0xFF)
check(0, 0)
for reg, (initial, mask) in levels.items():
    check(reg, initial)
    for value in (0x55, 0xAA):
        put(reg, value)
        check(reg, value & mask)
put(0, 0)
for reg, (initial, _) in levels.items():
    check(reg, initial)
for reg, left in stereo.items():
    check(reg, 0xCC if left < 0x36 else 0)
    for value in (0x55, 0xAA):
        put(reg, value)
        check(reg, value)
    put(reg, 0x63)
    check(left, 0x60)
    check(left + 1, 0x30)
    put(left + 1, 0x8F)
    check(reg, 0x68)
put(0, 0)
for reg, left in mono.items():
    check(reg, 12 if left < 0x36 else 0)
    for value in (0x55, 0xAA):
        put(reg, value)
        check(reg, value & 14)
    put(reg, 0xFB)
    check(left, 0xA0)
    check(left + 1, 0xA0)
    put(left, 0x60)
    check(reg, 6)
check(10, 0)
for value in (0x55, 0xAA):
    put(10, value)
    check(10, value & 7)
put(10, 0xFE)
check(0x3A, 0xC0)
put(0x3A, 0x48)
check(10, 2)
check(0x80, 2)
for route in (1, 4, 8, 2):
    put(0x80, route | 0xF0)
    check(0x80, route)
check(0x81, 0x22)
put(0x81, 0x36)
check(0x81, 0x22)
put(0x81, 0x41)
check(0x81, 0x22)
check(0x82, 0x20)
put(0x82, 0xFF)
check(0x82, 0x20)
loud.extend(["mixer-write 0x81", "mixer-write 0x82"])
requests.write_bytes(data)
diagnostics.write_text("".join(f"Unsupported sound {line}\n" for line in loud))
