import struct
import sys
from pathlib import Path

card, requests = sys.argv[1], Path(sys.argv[2])
data = bytearray()
refused = []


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


def absent(*ports):
    for port in ports:
        read(port, 0xFF)
    for port in (0x220, 0x22E):
        write(port, 0xFFFF)


def opl(base, reg, value):
    write(base, reg)
    write(base + 1, value)


def lacking(command, *parameters):
    refused.append(f"dsp {command:#x}\n")
    dsp(command, *parameters)


def put(reg, value):
    write(0x224, reg)
    write(0x225, value)


def check(reg, value):
    write(0x224, reg)
    read(0x225, value)


def missing(reg, value):
    put(reg, value)
    check(reg, 0xFF)
    refused.extend((f"mixer-write {reg:#x}\n", f"mixer-read {reg:#x}\n"))


def interrupt(*pending):
    dsp(0xF2)
    read(0x22C, 0)
    for irq in pending:
        write(0x20, 0x0C)
        read(0x20, irq)


def raised_interrupt(irq):
    write(0x20, 0x0C)
    read(0x20, irq)


def transfer(mode, *commands):
    for port, value in ((0x0A, 5), (0x0C, 0), (0x0B, mode), (0x83, 1), (2, 0), (2, 0), (3, 15), (3, 0)):
        write(port, value)
    dsp(*commands)


def release():
    write(0x0A, 1)
    for _ in range(12):
        read(0x22D, 0xFF)


def speaker(value):
    dsp(0xD8)
    reply(value)


def start_timer(base):
    opl(base, 4, 0x60)
    opl(base, 4, 0x80)
    opl(base, 2, 0xFF)
    opl(base, 4, 0x21)


if card == "none":
    ports = (*range(0x388, 0x38C), *range(0x220, 0x230))
    absent(*ports)
    write(0x226, 1)
    write(0x226, 0)
    for base in (0x388, 0x220, 0x228):
        start_timer(base)
        absent(*ports)
elif card == "adlib":
    ports = range(0x220, 0x230)
    start_timer(0x388)
    absent(*ports)
    read(0x388, 0xC6)
    opl(0x388, 4, 0x60)
    opl(0x388, 4, 0x80)
    read(0x388, 0x06)
    write(0x226, 1)
    write(0x226, 0)
    for base in (0x220, 0x228):
        start_timer(base)
        absent(*ports)
        read(0x388, 0x06)
elif card == "sbpro":
    raised, quiet = 5, 7
    reset()
    dsp(0xE1)
    reply(3, 2)
    for command in (0x41, 0x42):
        lacking(command, 0xE1, 0xE1)
        read(0x22E, 0x7F)
        dsp(0xE1)
        reply(3, 2)
    write(0x21, 0xDF)
    for command in (4, 5, 8, 0x0E, 0x0F, *range(0xB0, 0xD0), 0xD5, 0xD6, 0xD9, 0xE3, 0xF3, 0xF9, 0xFA):
        lacking(command)
        read(0x22E, 0x7F)
        write(0x20, 0x0C)
        read(0x20, quiet)
        dsp(0xE1)
        reply(3, 2)
    for command in (0xA0, 0xA8):
        dsp(command)
        read(0x22E, 0x7F)
        dsp(0xE1)
        reply(3, 2)
    dsp(0xE4, 0x5A, 0xE8)
    reply(0x5A)
    interrupt(raised, quiet)
    read(0x22F, 0xFF)
    interrupt(quiet)
    read(0x22E, 0x7F)
    interrupt(raised, quiet)
    dsp(0xE1)
    write(0x22E, 0xFFFF)
    reply(3, 2)
    interrupt(raised)
    read(0x22E, 0x7F)
    levels = dict.fromkeys((0x04, 0x22, 0x26), (0xFF, 0xEE, 0x11))
    levels.update(dict.fromkeys((0x28, 0x2E), (0x11, 0xEE, 0x11)))
    levels.update({0x0A: (0, 0x06, 0), 0x0C: (0, 0x2E, 0), 0x0E: (0x11, 0x22, 0x11)})
    for reg, (initial, mask, ones) in levels.items():
        check(reg, initial)
        for value in (0x55, 0xAA):
            put(reg, value)
            check(reg, value & mask | ones)
    for reg in (0x02, 0x06, 0x08, *range(0x30, 0x48), 0x82):
        missing(reg, 0x55)
    for route in (1, 4, 8):
        missing(0x80, route)
    for route in (0x01, 0x08, 0x40):
        missing(0x81, route)
    for reg, (_, mask, ones) in levels.items():
        check(reg, 0xAA & mask | ones)
    put(0, 0)
    for reg, (initial, _, _) in levels.items():
        check(reg, initial)
    interrupt(raised, quiet)
    check(0x82, 0xFF)
    refused.append("mixer-read 0x82\n")
    read(0x22E, 0x7F)
    interrupt(raised, quiet)
    read(0x22E, 0x7F)
    for port, value in ((0x0A, 5), (0x0C, 0), (0x0B, 0x49), (0x83, 1), (2, 0), (2, 0), (3, 0), (3, 0), (0x0A, 1)):
        write(port, value)
    dsp(0x40, 0xF0, 0x14, 0, 0)
    read(0x22C, 0)
    for irq in (raised, quiet):
        write(0x20, 0x0C)
        read(0x20, irq)
    for _ in range(2):
        read(3, 0xFF)
    read(0x22E, 0x7F)
    reset()
    speaker(0)
    dsp(0xD1)
    speaker(0xFF)
    transfer(0x59, 0x40, 0xF0, 0x48, 15, 0, 0x90)
    read(0x22C, 0x80)
    dsp(0xE1)
    read(0x22E, 0x7F)
    dsp(0x40, 0, 0xD3, 0xB0, 0xE3)
    release()
    read(0x22C, 0x80)
    write(0x0A, 5)
    raised_interrupt(raised)
    read(0x22E, 0x7F)
    reset()
    read(0x22C, 0)
    release()
    raised_interrupt(quiet)
    dsp(0xE1)
    reply(3, 2)
    speaker(0xFF)
    transfer(0x49, 0x91)
    read(0x22C, 0x80)
    dsp(0xE1)
    release()
    read(0x22C, 0)
    raised_interrupt(raised)
    read(0x22E, 0x7F)
    dsp(0xE1)
    reply(3, 2)
    speaker(0xFF)
    dsp(0xD3)
    speaker(0)
    transfer(0x49, 0x14, 15, 0)
    speaker(0)
    release()
    raised_interrupt(raised)
    read(0x22E, 0x7F)
    speaker(0)
    dsp(0xD1)
    transfer(0x59, 0x90)
    read(0x22C, 0x80)
    reset()
    speaker(0xFF)
    reset()
    speaker(0)
    transfer(0x49, 0x14, 15, 0)
    release()
    raised_interrupt(quiet)
    for _ in range(3):
        release()
    raised_interrupt(raised)
    read(0x22E, 0x7F)
requests.with_suffix(".refused").write_text("".join(refused))
if card != "sb16":
    requests.write_bytes(data)
    sys.exit()

reset()
dsp(0xE1)
reply(4, 5)
dsp(0xE3)
reply(*b"COPYRIGHT (C) CREATIVE TECHNOLOGY LTD, 1992.\0")
dsp(0xE4, 0x5A, 0xE8)
reply(0x5A)
reset()
dsp(0xD1, 0xD8, 0xE0, 0x55, 0xD3, 0xD8)
reply(0xFF, 0xAA, 0)


levels = {reg: (0xF8 if reg < 0x36 else 0, 0xF8) for reg in range(0x30, 0x3B)}
levels.update({0x3B: (0, 0xC0), 0x3C: (0x1F, 0x1F),
               0x3D: (0x15, 0x7F), 0x3E: (0x0B, 0x7F), 0x43: (0, 1)})
levels.update(dict.fromkeys(range(0x3F, 0x43), (0, 0xC0)))
levels.update(dict.fromkeys(range(0x44, 0x48), (0x80, 0xF0)))
stereo = {0x22: 0x30, 4: 0x32, 0x26: 0x34, 0x28: 0x36, 0x2E: 0x38}
mono = {2: 0x30, 6: 0x34, 8: 0x36}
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
    check(reg, 0xFF if left < 0x36 else 0)
    for value in (0x55, 0xAA):
        put(reg, value)
        check(reg, value)
    put(reg, 0x63)
    check(left, 0x68)
    check(left + 1, 0x38)
    put(left + 1, 0x8F)
    check(reg, 0x68)
put(0, 0)
for reg, left in mono.items():
    check(reg, 14 if left < 0x36 else 0)
    for value in (0x55, 0xAA):
        put(reg, value)
        check(reg, value & 14)
    put(reg, 0xFB)
    check(left, 0xB8)
    check(left + 1, 0xB8)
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
check(0x82, 0x20)
requests.write_bytes(data)
