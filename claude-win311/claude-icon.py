import math
import struct
import sys
from pathlib import Path

SIZE = 32
MAROON = 1


def star():
    points = []
    for k in range(16):
        radius = 15 if k % 2 == 0 else 6
        angle = math.pi * k / 8
        points.append((15.5 + radius * math.cos(angle), 15.5 + radius * math.sin(angle)))
    return points


def inside(x, y, polygon):
    hit = False
    for (x1, y1), (x2, y2) in zip(polygon, polygon[1:] + polygon[:1]):
        if (y1 > y) != (y2 > y) and x < x1 + (y - y1) * (x2 - x1) / (y2 - y1):
            hit = not hit
    return hit


def main():
    output = Path(sys.argv[1])
    polygon = star()
    rows = [[MAROON if inside(x + 0.5, y + 0.5, polygon) else 0 for x in range(SIZE)] for y in range(SIZE)]
    palette = bytes([0, 0, 0, 0, 0, 0, 128, 0]) + bytes(14 * 4)
    color = b''.join(bytes((row[x] << 4) | row[x + 1] for x in range(0, SIZE, 2)) for row in reversed(rows))
    mask = b''.join(
        sum((0 if row[x] else 1) << (31 - x) for x in range(SIZE)).to_bytes(4, 'big') for row in reversed(rows))
    header = struct.pack('<IiiHHIIiiII', 40, SIZE, SIZE * 2, 1, 4, 0, len(color) + len(mask), 0, 0, 16, 0)
    image = header + palette + color + mask
    entry = struct.pack('<BBBBHHII', SIZE, SIZE, 16, 0, 1, 4, len(image), 22)
    output.write_bytes(struct.pack('<HHH', 0, 1, 1) + entry + image)


if __name__ == '__main__':
    main()
