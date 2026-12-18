import os
import struct
import sys
import tempfile
from pathlib import Path

from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives import serialization as se
from cryptography.hazmat.primitives.asymmetric import ec, utils

root = Path(sys.argv[1]).resolve()
root.mkdir(parents=True, exist_ok=True)
key = root / "lab.pem"
if not key.exists() and len(sys.argv) == 2:
    with os.fdopen(
        os.open(key, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb"
    ) as f:
        f.write(
            ec.generate_private_key(ec.SECP256R1()).private_bytes(
                se.Encoding.PEM, se.PrivateFormat.PKCS8, se.NoEncryption()
            )
        )
k = se.load_pem_private_key(key.read_bytes(), None)
public_text = (
    ",".join(
        map(
            str,
            k.public_key().public_bytes(
                se.Encoding.X962, se.PublicFormat.UncompressedPoint
            ),
        )
    )
    + "\n"
)
public = root / "public.h"
if not public.exists() or public.read_text() != public_text:
    with tempfile.NamedTemporaryFile(mode="w", dir=root, delete=False) as out:
        out.write(public_text)
    Path(out.name).replace(public)


def sign(payload, kind=1, version=1):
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
            start, end = struct.unpack_from("<II", payload, ranges - base + i * 8)
            if not (
                base + 256 <= pc < base + length
                and not pc % 2
                and lo <= start < end <= hi
            ):
                raise ValueError(f"Invalid translation {i}")
    header = struct.pack("<4sHHII", b"BART", version, kind, len(payload), 0x4A000000)
    r, s = utils.decode_dss_signature(
        k.sign(header + payload, ec.ECDSA(hashes.SHA256()))
    )
    sig = r.to_bytes(32, "big") + s.to_bytes(32, "big")
    k.public_key().verify(
        utils.encode_dss_signature(r, s), header + payload, ec.ECDSA(hashes.SHA256())
    )
    return header + sig + payload


if len(sys.argv) == 4:
    Path(sys.argv[3]).write_bytes(sign(Path(sys.argv[2]).read_bytes()))
elif len(sys.argv) == 2:
    tiny = lambda n: struct.pack("<II", 0x513 | (n << 20), 0x8067)
    a = sign(tiny(42), 0)
    for name, data in [
        ("xta", a),
        ("xtb", sign(tiny(43), 0)),
        ("xtbad", a[:-1] + bytes([a[-1] ^ 1])),
        ("xtabi", sign(tiny(42), 0, 2)),
        ("xtcut", a[:-2]),
    ]:
        (root / (name + ".bin")).write_bytes(data)
else:
    raise SystemExit("sign.py LAB [PAYLOAD OUTPUT]")
