import struct


def word(data, at):
    if not 0 <= at <= len(data) - 2:
        raise ValueError("truncated SLR word")
    return struct.unpack_from("<H", data, at)[0]


class Stream:
    def __init__(self, data, at):
        self.data = memoryview(data)
        if not 0 <= at <= len(data):
            raise ValueError("invalid SLR stream bounds")
        self.at = at
        self.left = 0

    def take(self, n):
        if n > len(self.data) - self.at:
            raise ValueError("truncated SLR stream")
        start = self.at
        self.at += n
        return self.data[start : self.at]

    def word(self):
        return int.from_bytes(self.take(2), "little")

    def bit(self):
        if not self.left:
            self.bits = self.word()
            self.left = 16
        self.left -= 1
        value = (self.bits >> self.left) & 1
        if not self.left:
            self.bits = self.word()
            self.left = 16
        return value

    def field(self, n):
        value = 0
        for _ in range(n):
            value = value * 2 + self.bit()
        return value

    def distance(self):
        if not self.bit():
            if not self.bit():
                return 0
            return 2 + self.bit() if self.bit() else 1
        if not self.bit():
            return 8 + self.field(3) if self.bit() else 4 + self.field(2)
        for base in (16, 32, 48):
            if not self.bit():
                return base + self.field(4)
        return 64 + self.field(6)


def expand(data, start):
    stub = data[start:]
    prefix = 16 * word(stub, 0x6A)
    if prefix != start - 16 * word(stub, 0x208):
        raise ValueError("invalid SLR prefix")
    src = Stream(data[:start], prefix)
    output = bytearray(data[:prefix])
    while len(output) < 0xA0000:
        if src.bit():
            output.extend(src.take(1))
            continue
        direct = False
        for base, bits in ((2, 1), (4, 1), (6, 1), (8, 2), (12, 3)):
            if not src.bit():
                count = base + src.field(bits)
                direct = base == count == 2
                break
        else:
            count = src.take(1)[0]
            if count > 0x81:
                return output, word(stub, 13), word(stub, 11)
            if count == 0x81:
                continue
        high = 0 if direct else src.distance()
        distance = high * 256 + src.take(1)[0] + 1
        if distance > len(output):
            raise ValueError("invalid SLR backreference")
        for _ in range(count):
            output.append(output[-distance])
    raise ValueError("SLR output exceeds conventional RAM")


def unpack(image, cs, ip):
    start = cs * 16
    stub = image[start:]
    if (
        ip
        or stub[:4] != bytes.fromhex("87c0eb0b")
        or stub[0x1E7:0x208] != b"Copyright (C) SLR Systems 1990-91"
    ):
        return None
    data, cs, ip = expand(image, start)
    start = cs * 16
    stub = data[start:]
    if (
        ip != 2
        or stub[2:10] != bytes.fromhex("87c0fc8cda83c210")
        or stub[0x7C:0x81] != bytes.fromhex("2eff2e4001")
    ):
        raise ValueError("unsupported SLR relocation loader")
    src = Stream(data[:start], start - 16 * word(stub, 0x144))
    output = bytearray()
    relocations = set()
    command = word(stub, 0x146)
    while len(output) <= 0xA0000:
        if command < 0x8000:
            output.extend(src.take(command + 1))
        elif command < 0xA000:
            output.extend(bytes(src.take(1)) * (command - 0x7FFF))
        elif command < 0xE000:
            output.extend(bytes(src.take(2)) * (command - 0x9FFF))
        elif command != 0xFFFF:
            output.extend(bytes(src.take(4)) * (command - 0xDFFF))
        else:
            count = src.word()
            if not count:
                return output, word(stub, 0x142), word(stub, 0x140), sorted(relocations)
            base = src.word() * 16
            for _ in range(count):
                offset, value = src.word(), src.word()
                while True:
                    pos = base + offset
                    if pos in relocations:
                        raise ValueError("duplicate SLR relocation")
                    offset = word(output, pos)
                    relocations.add(pos)
                    struct.pack_into("<H", output, pos, value)
                    if offset == 0xFFFF:
                        break
        command = src.word()
    raise ValueError("SLR output exceeds conventional RAM")
