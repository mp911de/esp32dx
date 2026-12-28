import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path


def words(*values):
    return struct.pack(f"<{len(values)}I", *values)


def with_crc(data):
    return data + words(zlib.crc32(data))


def cle_file(origin=0, image=b"1234", fixups=(0, 2), entries=(0, 3)):
    header = words(origin, len(image), len(fixups), len(entries))
    return with_crc(header + image + words(*fixups, *entries, 0))


def flip(data, bit):
    damaged = bytearray(data)
    damaged[bit // 8] ^= 1 << (bit % 8)
    return damaged


def cases():
    small = cle_file()
    large = cle_file(image=bytes(1 << 20))
    legal = {
        "adjacent words": small,
        "minimum": cle_file(image=b"x", fixups=(), entries=(0,)),
        "20-bit wrap": cle_file(entries=(0xFFFF0010,)),
        "relative segment": cle_file(0x100, entries=(0x100, 0x100003)),
        "maximum": large,
        "last origin": cle_file(0xFFFF, entries=(0xFFFF,)),
        "odd word": cle_file(image=b"abc", fixups=(1,), entries=(2,)),
    }
    for name, data in legal.items():
        origin, size, fixes, entries = struct.unpack_from("<4I", data)
        fields = origin, size, fixes, entries, 16, 16 + size, 16 + size + 4 * fixes
        yield name, data, " ".join(map(str, fields))

    malformed = {
        "short": b"",
        "trailing byte": with_crc(small[:-4] + b"!"),
        "truncated entry": with_crc(small[:-5]),
        "no entries": cle_file(entries=()),
        "origin overflow": cle_file(0x10000, entries=(0x10000000,)),
        "oversize": cle_file(image=bytes((1 << 20) + 1)),
        "overlap": cle_file(fixups=(0, 1)),
        "reversed": cle_file(fixups=(2, 0)),
        "last-byte fixup": cle_file(fixups=(3,)),
        "fixup overflow": cle_file(fixups=(0xFFFFFFFF,)),
        "before image": cle_file(1, entries=(0,)),
        "after image": cle_file(entries=(0, 4)),
        "large entry damage": flip(large, (len(large) - 9) * 8),
        "large image damage": flip(large, 66000 * 8),
    }
    for name, data in malformed.items():
        yield name, data, "rejected"
    for bit in range(8 * len(small)):
        yield f"bit {bit}", flip(small, bit), "rejected"


def main(build):
    source = Path(__file__).resolve().with_suffix(".c")
    tests = list(cases())
    packets = b"".join(words(len(data)) + data for _, data, _ in tests)
    with tempfile.TemporaryDirectory() as tmp:
        probe = Path(tmp) / "reader"
        library = build / "frinc/cle/libcle.a"
        subprocess.run(["cc", "-I", source.parents[1] / "cle", source, library, "-o", probe], check=True)
        output = subprocess.check_output([probe], input=packets, timeout=10).decode().splitlines()
    for (name, _, expected), actual in zip(tests, output, strict=True):
        if actual != expected:
            raise SystemExit(f"CLE {name}: expected {expected}, got {actual}")
    print(f"CLE reader checked {len(tests)} cases, including decoded fields and table offsets")


if __name__ == "__main__":
    main(Path(sys.argv[1]))
