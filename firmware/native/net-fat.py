import struct
from itertools import islice


class Fat:
    def __init__(self, data):
        self.data = bytearray(data)
        self.base = 0 if self.data[54:62].startswith(b'FAT') else struct.unpack_from('<I', self.data, 454)[0] * 512
        b = self.base
        self.sector = struct.unpack_from('<H', self.data, b + 11)[0]
        self.cluster_size = self.sector * self.data[b + 13]
        self.reserved = struct.unpack_from('<H', self.data, b + 14)[0]
        self.fats = self.data[b + 16]
        self.entries = struct.unpack_from('<H', self.data, b + 17)[0]
        self.fat_sectors = struct.unpack_from('<H', self.data, b + 22)[0]
        self.fat = b + self.reserved * self.sector
        self.root = self.fat + self.fats * self.fat_sectors * self.sector
        self.start = self.root + self.entries * 32
        total = struct.unpack_from('<H', self.data, b + 19)[0] or struct.unpack_from('<I', self.data, b + 32)[0]
        self.clusters = (total * self.sector - (self.start - b)) // self.cluster_size
        self.bits = 12 if self.clusters < 4085 else 16

    def next(self, cluster):
        if self.bits == 16:
            return struct.unpack_from('<H', self.data, self.fat + cluster * 2)[0]
        value = struct.unpack_from('<H', self.data, self.fat + cluster * 3 // 2)[0]
        return (value >> 4) if cluster & 1 else (value & 4095)

    def chain(self, cluster):
        seen = set()
        while 2 <= cluster < (4088 if self.bits == 12 else 65528):
            if cluster in seen or cluster >= self.clusters + 2:
                raise ValueError('Invalid FAT chain')
            seen.add(cluster)
            yield self.start + (cluster - 2) * self.cluster_size
            cluster = self.next(cluster)

    def directory(self, cluster=0):
        offsets = [self.root] if not cluster else list(self.chain(cluster))
        length = self.entries * 32 if not cluster else self.cluster_size
        for offset in offsets:
            for i in range(offset, offset + length, 32):
                e = self.data[i:i + 32]
                if not e[0]:
                    return
                if e[0] == 229 or e[11] & 8:
                    continue
                name = e[:8].decode('cp437').rstrip()
                ext = e[8:11].decode('cp437').rstrip()
                yield name + ('.' + ext if ext else ''), e[11], struct.unpack_from('<H', e, 26)[0], struct.unpack_from('<I', e, 28)[0]

    def read(self, path):
        cluster = 0
        for part in path.upper().split('/'):
            matches = [e for e in self.directory(cluster) if e[0] == part]
            if len(matches) != 1:
                raise FileNotFoundError(path)
            _, _, cluster, size = matches[0]
        return b''.join(self.data[o:o + self.cluster_size] for o in self.chain(cluster))[:size]

    def files(self, cluster=0, prefix=''):
        for name, attr, child, size in self.directory(cluster):
            if name in ('.', '..'):
                continue
            path = prefix + name
            if attr & 16:
                yield from self.files(child, path + '/')
            else:
                yield path

    def set_next(self, cluster, value):
        for copy in range(self.fats):
            offset = self.fat + copy * self.fat_sectors * self.sector
            if self.bits == 16:
                struct.pack_into('<H', self.data, offset + cluster * 2, value)
            else:
                offset += cluster * 3 // 2
                old = struct.unpack_from('<H', self.data, offset)[0]
                encoded = ((old & 15) | (value << 4)) if cluster & 1 else ((old & 61440) | value)
                struct.pack_into('<H', self.data, offset, encoded)

    def add(self, name, payload):
        stem, _, ext = name.upper().partition('.')
        if len(stem) > 8 or len(ext) > 3 or not stem:
            raise ValueError(name)
        if any(e[0] == name.upper() for e in self.directory()):
            raise ValueError('Duplicate FAT file: ' + name)
        count = (len(payload) + self.cluster_size - 1) // self.cluster_size
        available = (c for c in range(2, self.clusters + 2) if self.next(c) == 0)
        free = list(islice(available, count))
        if len(free) != count:
            raise ValueError('FAT volume full')
        for i, c in enumerate(free):
            self.set_next(c, free[i + 1] if i + 1 < count else (4095 if self.bits == 12 else 65535))
            offset = self.start + (c - 2) * self.cluster_size
            block = payload[i * self.cluster_size:(i + 1) * self.cluster_size]
            self.data[offset:offset + self.cluster_size] = block.ljust(self.cluster_size, b'\0')
        for offset in range(self.root, self.start, 32):
            if self.data[offset] in (0, 229):
                entry = bytearray(32)
                entry[:11] = (stem.ljust(8) + ext.ljust(3)).encode('ascii')
                entry[11] = 32
                struct.pack_into('<H', entry, 24, 10273)
                struct.pack_into('<H', entry, 26, free[0] if free else 0)
                struct.pack_into('<I', entry, 28, len(payload))
                self.data[offset:offset + 32] = entry
                return
        raise ValueError('FAT root full')
