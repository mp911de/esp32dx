import struct
import zlib

GAP, BACK = 8, b"\x40\x40\x40"


def read(path):
    kind, size, depth, pixels = path.read_bytes().split(b"\n", 3)
    width, height = map(int, size.split())
    return width, height, pixels


def write(path, rows):
    rows = [[read(picture) for picture in row] for row in rows]
    columns = [max(row[i][0] for row in rows) for i in range(len(rows[0]))]
    lines = []
    for row in rows:
        for y in range(max(height for _, height, _ in row) + GAP):
            line = b"\0"
            for (width, height, pixels), room in zip(row, columns):
                shown = pixels[y * width * 3 : (y + 1) * width * 3] if y < height else b""
                line += shown + BACK * (room + GAP - len(shown) // 3)
            lines.append(line)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    size = struct.pack(">IIBBBBB", len(lines[0]) // 3, len(lines), 8, 2, 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", size) + chunk(b"IDAT", zlib.compress(b"".join(lines), 1)) + chunk(b"IEND", b""))
