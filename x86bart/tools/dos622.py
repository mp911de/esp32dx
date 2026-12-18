import re
import struct
import subprocess


def layout(data):
    if data[:1] != b"\xe9" or data[9:11] != b"\x06\x16":
        raise ValueError("expected MS-DOS 6.22 kernel header")
    initialization = 3 + struct.unpack_from("<h", data, 1)[0]
    origin = struct.unpack_from("<H", data, 3)[0]
    if not 0 < initialization < len(data) or origin + initialization > 65536:
        raise ValueError("resident extent exceeds code segment")
    startup = data[initialization:]
    copy = re.search(rb"\x33\xff\xb9(..)\xf3\xa4", startup[:128], re.DOTALL)
    if not copy or b"\x81\xe9" + data[3:5] not in startup:
        raise ValueError("unsupported kernel initialization")
    signature = int.from_bytes(copy[1], "little")
    if signature + 32 > initialization:
        raise ValueError("signature outside resident extent")

    return data[:initialization], origin, signature


def resident(data, segment):
    image, origin, signature = layout(data)
    listing = subprocess.check_output(["ndisasm", "-b", "16", "-"], input=image)
    entries = []
    for line in listing.splitlines():
        fields = line.split()
        if len(fields) < 3:
            continue
        offset = int(fields[0], 16)
        op = image[offset]
        if op == 0xFA and fields[2] == b"cli":
            width = 1
        elif 0xB0 <= op <= 0xBF and fields[2] == b"mov":
            width = 2 if op < 0xB8 else 3
        else:
            continue
        if len(fields[1]) == 2 * width and offset + width <= len(image):
            entries.append(((segment << 16) | (origin + offset), (offset, width)))
    if not 0 < len(entries) < 1024:
        raise ValueError("resident entries exceed module capacity")
    return image, segment * 16 + origin, entries, signature
