import os
import struct
import sys
from pathlib import Path

from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import ec, utils


def verify(module, key, kind=4):
    if len(module) < 336 or len(module) > 80 + (3 << 20):
        raise ValueError("invalid LE module length")
    if struct.unpack_from("<4sHHII", module) != (
        b"BART",
        1,
        kind,
        len(module) - 80,
        0x4A000000,
    ):
        raise ValueError("invalid LE envelope")
    public = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), key)
    signature = utils.encode_dss_signature(
        int.from_bytes(module[16:48], "big"), int.from_bytes(module[48:80], "big")
    )
    public.verify(signature, module[:16] + module[80:], ec.ECDSA(hashes.SHA256()))


if __name__ == "__main__":
    public = Path(os.environ["BART_LE_PUBLIC_KEY"]).read_text().strip().split(",")
    verify(
        sys.stdin.buffer.read(81 + (3 << 20)),
        bytes(map(int, public)),
        int(sys.argv[1]) if len(sys.argv) > 1 else 4,
    )
