import re
import struct


def codes(patterns, symbols):
    return {
        int("1" + bits, 2): symbol
        for bits, symbol in zip(patterns.split(), symbols, strict=True)
    }


SMALL = codes("010 00 100 101 1100 1101 1110 1111 011", [*range(2, 10), 0])
LARGE = codes(
    "10 11 000 0010 0011 0100 01010 01011 01100 011010 011011 "
    "0111010 0111011 0111100 01111010 01111011 01111100 "
    "011111010 011111011 011111100 011111101 011111110 011111111 011100",
    [*range(2, 25), 0],
)
OFFSET = {3: 0}
for start, stop, width, value in (
    (1, 3, 4, 0),
    (3, 7, 5, 4),
    (7, 14, 6, 16),
    (14, 32, 7, 46),
):
    for symbol in range(start, stop):
        OFFSET[(1 << width) + value + symbol - start] = symbol


class Stream:
    def __init__(self, data, offset):
        self.data = data
        self.pos = offset
        self.bits = self.word()
        self.remaining = 16

    def byte(self):
        if self.pos >= len(self.data):
            raise ValueError("truncated PKLITE stream")
        self.pos += 1
        return self.data[self.pos - 1]

    def word(self):
        return self.byte() | self.byte() << 8

    def bit(self):
        value = self.bits & 1
        self.bits >>= 1
        self.remaining -= 1
        if not self.remaining:
            self.bits = self.word()
            self.remaining = 16
        return value

    def symbol(self, table):
        node = 1
        while node not in table:
            node = (node << 1) | self.bit()
        return table[node]


def unpack(data, header):
    version = struct.unpack_from("<H", data, 28)[0]
    if version not in (0x010F, 0x210C, 0x210F, 0x110D, 0x310D):
        raise ValueError("unsupported PKLITE version or flags")
    stub = data[header:]
    if struct.unpack_from("<HH", data, 20) != (0x100, 0xFFF0) or stub[:1] != b"\xb8":
        raise ValueError("unsupported PKLITE DOS entry")
    pattern = rb"\xfd\x8c\xdb\x53(?:\x81\xc3(.)\x00|\x83\xc3(.))\x03\xda\x8c\xcd"
    match = re.match(pattern, stub[0x44:0x54], re.DOTALL)
    if not match:
        raise ValueError("unknown PKLITE compressed stream setup")
    para = int.from_bytes(match[1] or match[2], "little", signed=match[2] is not None)
    start = (para - 16) * 16
    large = bool(version & 0x2000)
    extra = bool(version & 0x1000)
    table_end = bytes.fromhex(
        "01 02 00 00 03 04 05 06 00 00 00 00 00 00 00 00 07 08 09 0a 0b 0c 0d"
    )
    table = stub.find(table_end, 0x54, start)
    if (
        not (0 < table < start < len(stub))
        or (table + len(table_end) + 15) // 16 * 16 != start
        or stub[table - 1] != (24 if large else 9)
    ):
        raise ValueError("unsupported PKLITE codebook")
    if extra != (b"\xac\x32\xc2\xaa" in stub[0x54:table]):
        raise ValueError("PKLITE literal decoder disagrees with flags")
    stream = Stream(stub, start)
    out = bytearray()
    while True:
        if not stream.bit():
            out.append(stream.byte() ^ (stream.remaining if extra else 0))
        else:
            length = stream.symbol(LARGE if large else SMALL)
            if not length:
                count = stream.byte()
                if count == 255:
                    break
                if count == 254 and large:
                    continue
                if count >= 253:
                    raise ValueError("unsupported PKLITE uncompressed region")
                length = count + (25 if large else 10)
            high = 0 if length == 2 else stream.symbol(OFFSET)
            distance = high * 256 + stream.byte()
            if not 0 < distance <= len(out):
                raise ValueError("invalid PKLITE match distance")
            first = len(out) - distance
            chunk = out[first : first + min(distance, length)]
            out.extend((chunk * ((length + len(chunk) - 1) // len(chunk)))[:length])
        if len(out) > 0xA0000:
            raise ValueError("PKLITE output exceeds conventional DOS memory")
    relocs = []
    segment = 0
    while True:
        count = stream.word() if extra else stream.byte()
        if count == (65535 if extra else 0):
            break
        if not extra:
            segment = stream.word()
        for _ in range(count):
            off = segment * 16 + stream.word()
            if off + 2 > len(out):
                raise ValueError("PKLITE fixup outside decoded image")
            relocs.append(off)
        if extra:
            segment += 0xFFF
    ss, sp, cs, ip = [stream.word() for _ in range(4)]
    if not extra:
        pos = (
            struct.unpack_from("<H", data, 24)[0]
            + 4 * struct.unpack_from("<H", data, 6)[0]
        )
        if pos + 26 > header:
            raise ValueError("truncated original PKLITE DOS header")
        last, pages, nr, paragraphs, _, _, hss, hsp, _, hip, hcs, _, _ = (
            struct.unpack_from("<13H", data, pos)
        )
        size = (pages - 1) * 512 + (last or 512) - paragraphs * 16
        if (len(out), len(relocs), ss, sp, cs, ip) != (size, nr, hss, hsp, hcs, hip):
            raise ValueError("PKLITE original header disagrees with decoded image")
    return out, cs, ip, sorted(relocs)
