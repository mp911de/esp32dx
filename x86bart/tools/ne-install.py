import argparse
import fcntl
import os
import re
import struct
import tempfile
from pathlib import Path

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import ec, utils
from neindex import LIMIT, RECORD, identifier


def modules(index):
    if index.stat().st_size > 12 + LIMIT * RECORD.size:
        raise ValueError(f"{index}: index too large")
    raw = index.read_bytes()
    if len(raw) < 12:
        raise ValueError(f"{index}: truncated index")
    magic, size, count = struct.unpack_from("<4sII", raw)
    if (
        magic != b"BNE1"
        or size != RECORD.size
        or not 1 <= count <= LIMIT
        or len(raw) != 12 + count * size
    ):
        raise ValueError(f"{index}: invalid index")
    names = {f"b{row[3]:08x}{row[4]:08x}.bin" for row in RECORD.iter_unpack(raw[12:])}
    return raw, names


def publish(data, target):
    with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as output:
        staged = Path(output.name)
    try:
        with staged.open("wb") as file:
            file.write(data)
            file.flush()
            os.fsync(file.fileno())
        staged.replace(target)
    finally:
        staged.unlink(missing_ok=True)


def deploy(action, index, root, host):
    if not root.is_dir() or not re.fullmatch(r"[a-z0-9._-]{1,44}\.idx", index.name):
        raise ValueError("expected an SD root directory and a generated .idx filename")
    folder = root / "ne"
    folder.mkdir(exist_ok=True)
    target = folder / index.name
    with (folder / ".install.lock").open("a+b") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        try:
            before = modules(target)[1] if target.exists() else set()
        except ValueError:
            before = set()
        raw_index, after = modules(index) if action == "install" else (b"", set())
        rows = len(raw_index) // RECORD.size
        peers = set()
        for other in folder.glob("*.idx"):
            if other != target:
                try:
                    data, names = modules(other)
                except ValueError:
                    before.clear()
                    continue
                rows += len(data) // RECORD.size
                peers.update(names)
        if action == "install":
            if rows > LIMIT:
                raise ValueError(f"installed indices would exceed {LIMIT} segments")
            publisher = (index.parent / "publisher.key").read_bytes()
            key = ec.EllipticCurvePublicKey.from_encoded_point(
                ec.SECP256R1(), publisher
            )
            for name in sorted(after):
                file = index.parent / name
                if not 336 <= file.stat().st_size <= 80 + 0x300000:
                    raise ValueError(f"{name}: invalid signed length")
                raw = file.read_bytes()
                if (
                    len(raw) < 336
                    or raw[:8] != b"BART\x01\x00\x01\x00"
                    or struct.unpack_from("<I", raw, 8)[0] != len(raw) - 80
                ):
                    raise ValueError(f"{name}: invalid signed container")
                a, b = identifier(publisher, raw[80:])
                if name != f"b{a:08x}{b:08x}.bin":
                    raise ValueError(f"{name}: payload identity mismatch")
                r = int.from_bytes(raw[16:48], "big")
                sig = utils.encode_dss_signature(r, int.from_bytes(raw[48:80], "big"))
                try:
                    key.verify(sig, raw[:16] + raw[80:], ec.ECDSA(hashes.SHA256()))
                except InvalidSignature:
                    raise ValueError(f"{name}: invalid publisher signature") from None
                publish(raw, folder / name)
                if host:
                    publish(
                        (index.parent / (name + ".dylib")).read_bytes(),
                        folder / (name + ".dylib"),
                    )
            publish(raw_index, target)
        else:
            target.unlink(missing_ok=True)
        for name in before - peers - after:
            (folder / name).unlink(missing_ok=True)
            (folder / (name + ".dylib")).unlink(missing_ok=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(
        description="Publish or remove one Win16 catalog on an SD card."
    )
    parser.add_argument("action", choices=("install", "remove"))
    parser.add_argument("index", type=Path)
    parser.add_argument("root", type=Path)
    parser.add_argument(
        "--host",
        action="store_true",
        help="also install developer-built Mac replay libraries",
    )
    args = parser.parse_args()
    try:
        deploy(args.action, args.index, args.root, args.host)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
