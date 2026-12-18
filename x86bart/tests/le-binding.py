import struct


def samples(vectors):
    offset = 0
    while offset < len(vectors):
        sample = struct.unpack_from("<59I", vectors, offset)
        offset += 236 + (4 if sample[1] == 0x8B else 0)
        if offset > len(vectors):
            raise ValueError("truncated LE reference input")
        yield sample


def bindings(packet, vectors, memory):
    h = struct.unpack_from("<16I", packet, 80)
    records = {}
    for i in range(h[9]):
        pos = 80 + h[10] - 0x4A000000 + 88 * i
        row = struct.unpack_from("<7I", packet, pos)
        keys = [
            struct.unpack_from("<I16s", packet, pos + 28 + 20 * j) for j in range(3)
        ]
        records[row[0]] = (row, keys, pos)

    def word(address):
        return struct.unpack_from("<I", memory, address)[0]

    def read(cr3, address, n):
        result = bytearray()
        while n:
            pde = word((cr3 & ~4095) + 4 * (address >> 22))
            if pde & 129 != 1:
                raise ValueError("unmapped original x86 page table")
            pte = word((pde & ~4095) + 4 * ((address >> 12) & 1023))
            if not pte & 1:
                raise ValueError("unmapped original x86 page")
            start = (pte & ~4095) + (address & 4095)
            width = min(n, 4096 - (address & 4095))
            result.extend(memory[start : start + width])
            n -= width
            address += width
        return bytes(result)

    found = {}
    for sample in samples(vectors):
        off, opcode, imm = sample[:3]
        if off not in records:
            continue
        row, keys, pos = records[off]
        ip, cr3 = sample[19], sample[27]
        base = ip - off
        if read(cr3, ip, 5) != struct.pack("<BI", opcode, imm):
            raise ValueError("original x86 instruction changed")
        bases = [
            int.from_bytes(read(cr3, base + row[j], 4), "little") - row[j + 1]
            for j in (3, 5)
        ]
        if (
            bases[0] != bases[1]
            or bases[0] + row[1] != imm
            or any(read(cr3, bases[0] + k, 16) != key for k, key in keys)
        ):
            raise ValueError("live source or target does not identify this object")
        found[off] = (bases[0], pos)
    if not found:
        raise ValueError("no original cross-object operands observed")
    return found
