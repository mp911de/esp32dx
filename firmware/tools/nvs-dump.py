#!/usr/bin/env python3
import argparse
import binascii
import hashlib
import hmac
import struct
import sys
from pathlib import Path

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

PAGE = 4096
ENTRY = 32
ENTRIES = 126
INFO = b"esp386dx nvs xts v1"


def hkdf(salt, secret, info, length):
    key = hmac.new(salt, secret, "sha256").digest()
    output = block = b""
    counter = 1
    while len(output) < length:
        block = hmac.new(key, block + info + bytes([counter]), "sha256").digest()
        output += block
        counter += 1
    return output[:length]


def derive(seed, mac):
    return hkdf(mac, seed, INFO, 64)


def partitions(image, table=0x8000):
    found = []
    for at in range(table, table + 0xC00, 32):
        raw = image[at : at + 32]
        if len(raw) < 32 or raw[:2] != b"\xaa\x50":
            break
        kind, subtype, offset, size = struct.unpack_from("<BBII", raw, 2)
        found.append((raw[12:28].rstrip(b"\0").decode(), kind, subtype, offset, size))
    return found


def decrypt(nvs, keys):
    plain = bytearray(nvs)
    for page in range(0, len(nvs), PAGE):
        for slot in range(ENTRIES):
            at = page + 64 + slot * ENTRY
            raw = nvs[at : at + ENTRY]
            if raw == b"\xff" * ENTRY:
                continue
            tweak = struct.pack("<I", at) + bytes(12)
            decryptor = Cipher(algorithms.AES(keys), modes.XTS(tweak)).decryptor()
            plain[at : at + ENTRY] = decryptor.update(raw) + decryptor.finalize()
    return bytes(plain)


def entries(nvs):
    names = {}
    rows = []
    broken = 0
    for page in range(0, len(nvs), PAGE):
        if nvs[page : page + 4] == b"\xff\xff\xff\xff":
            continue
        states = nvs[page + 32 : page + 64]
        slot = 0
        while slot < ENTRIES:
            at = page + 64 + slot * ENTRY
            if (states[slot // 4] >> (slot % 4 * 2)) & 3 != 2:
                slot += 1
                continue
            raw = nvs[at : at + ENTRY]
            space, kind, span = raw[0], raw[1], raw[2]
            checksum = binascii.crc32(raw[0:4] + raw[8:32], 0xFFFFFFFF)
            if struct.unpack_from("<I", raw, 4)[0] != checksum or not 0 < span <= ENTRIES:
                broken += 1
                slot += 1
                continue
            key = raw[8:24].split(b"\0")[0].decode("latin1")
            if space == 0:
                names[raw[24]] = key
            rows.append((at, space, key, kind, span))
            slot += span
    return [(at, names.get(space, "") if space else None, key, kind, span) for at, space, key, kind, span in rows], broken


def blob(nvs, space, key):
    for at, owner, name, kind, span in entries(nvs)[0]:
        if owner == space and name == key and kind == 0x42:
            size = struct.unpack_from("<H", nvs, at + 24)[0]
            return nvs[at + ENTRY : at + ENTRY + size]
    return None


def needles(path):
    found = []
    for line in Path(path).read_text().splitlines():
        if line:
            found.append(bytes.fromhex(line[4:]) if line.startswith("hex:") else line.encode())
    return found


def main():
    parser = argparse.ArgumentParser(
        description="Finds plain credentials in a flash dump and decrypts its NVS partition with the keys derived from the seed and the base MAC."
    )
    parser.add_argument("dump")
    parser.add_argument("--needles", help="file outside the repository, one credential per line, hex: for bytes")
    parser.add_argument("--mac", help="base MAC, decrypts the NVS partition")
    parser.add_argument("--seed", help="file with the seed, instead of the seed partition of the dump")
    parser.add_argument("--keys", action="store_true", help="list namespaces and keys")
    arguments = parser.parse_args()
    image = Path(arguments.dump).read_bytes()
    table = partitions(image)
    area = {name: (offset, size) for name, kind, subtype, offset, size in table}
    if "nvs" not in area:
        print("no nvs partition in the dump")
        return 2
    offset, size = area["nvs"]
    nvs = image[offset : offset + size]
    status = 0
    if arguments.mac:
        if arguments.seed:
            seed = Path(arguments.seed).read_bytes()
        else:
            at, length = area.get("seed", (0, 0))
            seed = blob(image[at : at + length], "seed", "seed")
        if seed is None or len(seed) != 32:
            print("no seed of 32 bytes")
            return 2
        nvs = decrypt(nvs, derive(seed, bytes.fromhex(arguments.mac.replace(":", ""))))
        image = image[:offset] + nvs + image[offset + size :]
    rows, broken = entries(nvs)
    print(f"nvs at 0x{offset:x}: {len(rows)} entries with a valid checksum, {broken} without")
    if arguments.mac and (broken or not rows):
        status = 2
    if arguments.keys:
        for at, space, key, kind, span in rows:
            if space is not None:
                print(f"  0x{offset + at:06x} {space}/{key} type 0x{kind:02x} entries {span}")
    for needle in needles(arguments.needles) if arguments.needles else []:
        label = hashlib.sha256(needle).hexdigest()[:8]
        at = image.find(needle)
        if at < 0:
            print(f"credential {label}: absent")
        while at >= 0:
            if not arguments.mac:
                status = 1
            where = next((name for name, kind, subtype, start, length in table if start <= at < start + length), "no partition")
            owner = next(
                (f" in {space}/{key}" for entry, space, key, kind, span in rows if space is not None and offset + entry <= at < offset + entry + span * ENTRY),
                "",
            )
            print(f"credential {label}: plain at 0x{at:06x}, partition {where}{owner}")
            at = image.find(needle, at + 1)
    return status


if __name__ == "__main__":
    sys.exit(main())
