import struct


class Fat:
    def __init__(self, image, offset=None):
        self.raw = image
        if offset is None:
            offset = 0 if image[54:57] == b"FAT" else struct.unpack_from("<I", image, 0x1BE + 8)[0] * 512
        size, self.spc, reserved, fats, roots, total, _, per_fat = struct.unpack_from("<HBHBHHBH", image, offset + 11)
        total = total or struct.unpack_from("<I", image, offset + 32)[0]
        self.fat = offset + reserved * size
        self.root = self.fat + fats * per_fat * size
        self.roots = roots
        self.data = self.root + roots * 32
        self.cluster = self.spc * size
        self.wide = (total * size - (self.data - offset)) // self.cluster >= 4085

    def next(self, n):
        if self.wide:
            return struct.unpack_from("<H", self.raw, self.fat + 2 * n)[0]
        pair = struct.unpack_from("<H", self.raw, self.fat + n * 3 // 2)[0]
        return pair >> 4 if n & 1 else pair & 0xFFF

    def chain(self, n):
        seen = set()
        while 2 <= n < (0xFFF0 if self.wide else 0xFF0):
            if n in seen:
                raise ValueError("FAT chain loops")
            seen.add(n)
            at = self.data + (n - 2) * self.cluster
            yield bytes(self.raw[at : at + self.cluster])
            n = self.next(n)

    def entries(self, folder=None):
        area = self.raw[self.root : self.data] if folder is None else b"".join(self.chain(folder))
        for i in range(0, len(area), 32):
            entry = area[i : i + 32]
            if entry[0] == 0:
                return
            if entry[0] in (0xE5, 0x2E) or entry[11] & 8:
                continue
            name = entry[:8].decode("cp437").rstrip()
            kind = entry[8:11].decode("cp437").rstrip()
            yield f"{name}.{kind}".rstrip("."), entry[11], *struct.unpack_from("<HI", entry, 26)

    def files(self, folder=None, path=""):
        for name, kind, first, size in self.entries(folder):
            if kind & 16:
                yield from self.files(first, f"{path}{name}/")
            else:
                yield f"{path}{name}", b"".join(self.chain(first))[:size]


def floppy(files):
    fat, root, data = bytearray(9 * 512), bytearray(14 * 512), bytearray()
    fat[:3] = b"\xf0\xff\xff"
    cluster = 2
    for i, (name, content) in enumerate(files.items()):
        count = -(-len(content) // 512)
        stem, _, kind = name.partition(".")
        root[32 * i : 32 * i + 11] = f"{stem:8}{kind:3}".encode()
        root[32 * i + 11] = 32
        struct.pack_into("<HHHI", root, 32 * i + 22, 0, 0x1E42, cluster, len(content))
        for n in range(cluster, cluster + count):
            value = 0xFFF if n == cluster + count - 1 else n + 1
            at = n * 3 // 2
            old = struct.unpack_from("<H", fat, at)[0]
            struct.pack_into("<H", fat, at, old & 0xF | value << 4 if n & 1 else old & 0xF000 | value)
        cluster += count
        data += content.ljust(count * 512, b"\0")
    if len(data) > 2847 * 512:
        raise ValueError("files exceed a floppy")
    boot = bytearray(512)
    boot[:11] = b"\xeb\x3c\x90MSDOS5.0"
    struct.pack_into("<HBHBHHBHHH", boot, 11, 512, 1, 1, 2, 224, 2880, 0xF0, 9, 18, 2)
    boot[510:] = b"\x55\xaa"
    return bytes(boot + fat + fat + root + data).ljust(1474560, b"\0")
