import shutil
import struct
import sys
from pathlib import Path

BART = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(BART / "tools"))
import seal


def misplaced(word):
    if word & 0x707F == 0x2023 and word >> 25 == 0 and word >> 15 & 31 != 2:
        return 1 << 9
    if word & 0xE003 == 0xC000 and not word & 0x1020:
        return 1 << 6
    return 0


def main():
    modules, executed, fault = map(Path, sys.argv[1:])
    places, read = [], {}
    for line in sorted(set(executed.read_text().splitlines())):
        path, offset = line.split()
        module, at = modules / path, seal.HEADER + int(offset, 16)
        if module.name.startswith("l"):
            if module not in read:
                read[module] = module.read_bytes()
            word = int.from_bytes(read[module][at : at + 4], "little")
            if misplaced(word):
                places.append((module, at, word))
    if not places:
        raise SystemExit("no executed place to break")
    module, at, word = places[len(places) // 2]
    shutil.rmtree(fault, ignore_errors=True)
    fault.mkdir(parents=True)
    for other in modules.iterdir():
        if other.name != module.name:
            (fault / other.name).symlink_to(other)
    clean = read[module]
    broken = bytearray(clean)
    struct.pack_into("<I", broken, at, word ^ misplaced(word))
    (fault / module.name).write_bytes(seal.envelope(bytes(broken[seal.HEADER :]), struct.unpack_from("<H", clean, 6)[0]))
    print(f"{module.name}+{at - seal.HEADER:x} {word:08x} to {word ^ misplaced(word):08x}")


main()
