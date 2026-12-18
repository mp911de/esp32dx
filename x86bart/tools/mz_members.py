import hashlib
import re
import struct


def candidate(data, offset):
    if offset <= 0 or offset + 28 > len(data) or data[offset : offset + 2] != b"MZ":
        return None
    image = memoryview(data)[offset:]
    last, pages, count, paragraphs, minimum, maximum = struct.unpack_from(
        "<6H", image, 2
    )
    size = pages * 512 - (512 - last) % 512
    header = paragraphs * 16
    if last > 511 or not 28 <= header < size <= len(image) or minimum > maximum:
        return None
    ip, cs, table = struct.unpack_from("<3H", image, 20)
    if count and (table < 28 or table + count * 4 > header):
        return None
    body = size - header
    relocations = struct.iter_unpack("<HH", image[table : table + 4 * count])
    if cs * 16 + ip >= body or any(
        seg * 16 + off + 2 > body for off, seg in relocations
    ):
        return None
    return {
        "offset": offset,
        "bytes": size,
        "sha256": hashlib.sha256(image[:size]).hexdigest(),
        "cs": cs,
        "ip": ip,
        "relocations": count,
    }


def members(data):
    for match in re.finditer(b"MZ", data):
        if record := candidate(data, match.start()):
            yield record
