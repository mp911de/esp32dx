import shutil
import struct
import sys
import zlib
from pathlib import Path

CHECKED, HEADER, FLAT = 12, 80, 2
GUEST_REGISTERS = (9, 18, 19, 20, 22, 23, 24)


def add_to_guest_register(data, at):
    word = int.from_bytes(data[at : at + 4], "little")
    register = word >> 7 & 31
    if register not in GUEST_REGISTERS:
        return None
    if word & 0x707F == 0x13 and word >> 15 & 31 == register:
        amount, lowest = word >> 20, 20
    elif word & 0xE003 == 1:
        amount, lowest = word >> 7 & 32 | word >> 2 & 31, 2
    else:
        return None
    return at, word, word ^ 1 << lowest + (amount == 1)


def bank_offset(data):
    return len(data) - struct.unpack_from("<I", data, HEADER - 4)[0]


def spread(count):
    width = count.bit_length()
    turns = [*range(1, 1 << width), 0]
    return list(dict.fromkeys(int(f"{turn:0{width}b}"[::-1], 2) * count >> width for turn in turns))


def main():
    modules, executed, fault = map(Path, sys.argv[1:4])
    turn = int(sys.argv[4])
    places, read = [], {}
    for line in sorted(set(executed.read_text().splitlines())):
        path, offset = line.split()
        module = modules / path
        if module.suffix == ".bart":
            if module not in read:
                read[module] = module.read_bytes()
            data = read[module]
            flat = int.from_bytes(data[HEADER : HEADER + 4], "little") == FLAT
            add = add_to_guest_register(data, bank_offset(data) + int(offset, 16)) if flat else None
            if add:
                places.append((module, *add))
    if not places:
        raise SystemExit("no executed LE place to break")
    if turn >= len(places):
        raise SystemExit("no further executed LE place to break")
    module, at, word, wrong = places[spread(len(places))[turn]]
    shutil.rmtree(fault, ignore_errors=True)
    fault.mkdir(parents=True)
    for other in modules.iterdir():
        if other.name != module.name:
            (fault / other.name).symlink_to(other)
    clean = read[module]
    broken = bytearray(clean)
    struct.pack_into("<I", broken, at, wrong)
    struct.pack_into("<I", broken, 8, zlib.crc32(broken[CHECKED:]))
    (fault / module.name).write_bytes(broken)
    print(f"{module.name} {at - bank_offset(clean):x} {word:08x} to {wrong:08x}")


main()
