import argparse
import struct
import sys
import zlib
from pathlib import Path

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "tools"))
from dosblocks import tables

import seal


def check(source, work, directory):
    source_id = struct.pack("<I28x", zlib.crc32(source.read_bytes()))
    release = zlib.crc32(b"BART-DOS-BANK-1\0" + source_id)
    owner = set()
    keys = {}
    image = (work / "loaded.image").read_bytes()
    banks = sorted(directory.glob("b*.bin"))
    assert banks
    for ordinal, path in enumerate(banks):
        module = path.read_bytes()
        seal.check(module, 1)
        p = module[80:]
        h = struct.unpack_from("<16I", p)
        base = 0x4A000000
        assert h[5] <= 1024 and len(p) == h[15] <= 0x300000
        assert p[200:232] == source_id and struct.unpack_from("<H", p, 254) == (7,)
        assert struct.unpack_from("<HH", p, 192) == (ordinal, len(banks))
        assert p[h[14] - base : h[14] - base + len(image)] == image
        owner.add(p[152:184])
        release = zlib.crc32(p[:152] + bytes(32) + p[184:], release)
        local = []
        for i in range(h[6]):
            key, fn, label = struct.unpack_from("<IHH", p, h[9] - base + i * 8)
            if not key:
                continue
            assert 0 < fn < h[5] and key not in keys
            address = struct.unpack_from("<I", p, h[10] - base + 4 * fn)[0]
            assert base + 256 <= address < base + len(p)
            row, extents = fn, ()
            while row or not extents:
                lo, hi = struct.unpack_from("<II", p, h[11] - base + 8 * row)
                extents += (lo - h[3], (hi & 0x1FFFFF) - h[3])
                row = hi >> 21
            keys[key] = (label, extents)
            local.append(key)
        assert struct.unpack_from("<II", p, 184) == (min(local), max(local))
    expected, bounds = tables(work / "code", h[3], len(image), 0, 65536)
    assert keys == {key: (label, bounds[fn]) for key, fn, label in expected}
    assert owner == {struct.pack("<I28x", release)}
    print(f"{len(banks)} banks, {len(keys)} original dispatch keys and extents")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for name in ("source", "work", "directory"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    check(args.source, args.work, args.directory)
