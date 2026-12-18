import struct


def unpack(image, cs, ip):
    stub = cs * 16
    header = memoryview(image)[stub:]
    if ip == 16 and header[14:20] == b"RB\x8b\xe8\x8c\xc0":
        table_load = 0xA1
    elif ip == 18 and header[14:20] == b"\x01\x00RB\x8c\xc0":
        table_load = 0x9E
    else:
        return None
    entry_ip, entry_cs, _, stub_size, _, _, paragraphs = struct.unpack_from(
        "<7H", header
    )
    if (
        len(header) != stub_size
        or len(header) < table_load + 5
        or header[table_load] != 0xBE
        or header[table_load + 3 : table_load + 5] != b"\x0e\x1f"
    ):
        raise ValueError("unsupported EXEPACK decompressor")
    output = bytearray(paragraphs * 16)
    if not 0 < stub <= len(output):
        raise ValueError("invalid EXEPACK segment bounds")
    source = stub
    while source and image[source - 1] == 0xFF and stub - source < 16:
        source -= 1
    dest = len(output)
    while source >= 3:
        count, op = struct.unpack_from("<HB", image, source - 3)
        source -= 3
        if count > dest or op not in (0xB0, 0xB1, 0xB2, 0xB3):
            raise ValueError("invalid EXEPACK run")
        dest -= count
        size = count if op & 2 else 1
        if size > source:
            raise ValueError("truncated EXEPACK run")
        source -= size
        if dest < source:
            raise ValueError("EXEPACK run overwrites unread input")
        run = image[source : source + size]
        output[dest : dest + count] = run if op & 2 else run * count
        if op & 1:
            break
    else:
        raise ValueError("missing final EXEPACK run")
    if source != dest:
        raise ValueError("unsupported EXEPACK prefix")
    output[:dest] = image[:source]
    at = struct.unpack_from("<H", header, table_load + 1)[0]
    if at < table_load + 5:
        raise ValueError("invalid EXEPACK relocation table")
    fixups = []
    for group in range(16):
        if at + 2 > stub_size:
            raise ValueError("truncated EXEPACK relocation count")
        count = struct.unpack_from("<H", header, at)[0]
        at += 2
        end = at + count * 2
        if end > stub_size:
            raise ValueError("truncated EXEPACK relocations")
        for (offset,) in struct.iter_unpack("<H", header[at:end]):
            fixups.append(group * 65536 + offset)
        at = end
    if at != stub_size:
        raise ValueError("unexpected EXEPACK relocation trailer")
    return output, entry_cs, entry_ip, fixups
