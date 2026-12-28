import shutil
import struct
import sys
import zlib
from pathlib import Path

CHECKED, FLAT, HEADER = 12, 72, 80
LOAD_RESULT_ONE, RETURN = 0x4505, 0x8082


def next_ip_store(data, at):
    if int.from_bytes(data[at : at + 2], "little") != LOAD_RESULT_ONE:
        return None
    at += 2
    found = []
    while (word := int.from_bytes(data[at : at + 4], "little")) & 0xFFFF != RETURN:
        if word & 0x707F == 0x2023:
            if word & 0xFE000F80 == 0x02000000 and word >> 15 & 31 != 2:
                found.append((at, word, word ^ 1 << 9))
            at += 4
        elif word & 0xE003 == 0xC000:
            if word & 0x1C60 == 0x1000:
                found.append((at, word, word ^ 1 << 6))
            at += 2
        else:
            return None
    return found[0] if len(found) == 1 else None


def bank_offset(data):
    return len(data) - struct.unpack_from("<I", data, HEADER - 4)[0]


def main():
    modules, executed, fault = map(Path, sys.argv[1:])
    places, read = [], {}
    for line in sorted(set(executed.read_text().splitlines())):
        path, offset = line.split()
        module = modules / path
        if module.suffix == ".bart":
            if module not in read:
                read[module] = module.read_bytes()
            data = read[module]
            store = next_ip_store(data, bank_offset(data) + int(offset, 16)) if data[FLAT] else None
            if store:
                places.append((module, *store))
    if not places:
        raise SystemExit("no executed LE place to break")
    module, at, word, wrong = places[len(places) // 2]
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
    print(f"{module.name}+{at - bank_offset(clean):x} {word:08x} to {wrong:08x}")


main()
