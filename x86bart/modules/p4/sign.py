import os
import struct
import sys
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
(root / "public.h").write_text(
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


def sign(payload, kind=1, version=1):
    if not 0 < len(payload) <= 0x300000:
        raise ValueError("Invalid payload size")
    if kind == 1:
        if len(payload) < 256:
            raise ValueError("Incomplete module header")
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
