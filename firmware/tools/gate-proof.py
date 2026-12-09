#!/usr/bin/env python3

import struct
import sys
import zlib
from pathlib import Path

COLUMNS = 3
GAP = 4


def frame(path):
    data = path.read_bytes()
    fields = data.split(maxsplit=4)
    if len(fields) < 5 or fields[0] != b"P6" or fields[3] != b"255":
        raise ValueError(f"{path} is not a binary PPM")
    width, height = int(fields[1]), int(fields[2])
    pixels = data[len(data) - width * height * 3:]
    return [pixels[y * width * 3:(y + 1) * width * 3] for y in range(height)]


def chunk(kind, body):
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))


def png(width, rows):
    raw = b"".join(b"\0" + row for row in rows)
    header = struct.pack(">IIBBBBB", width, len(rows), 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b"")


def sheet(frames):
    cell_width = max(len(rows[0]) for rows in frames) // 3
    cell_height = max(len(rows) for rows in frames)
    columns = min(COLUMNS, len(frames))
    width = columns * cell_width + (columns - 1) * GAP
    rows = []
    for start in range(0, len(frames), columns):
        band = frames[start:start + columns]
        for y in range(cell_height):
            row = (b"\x40" * 3 * GAP).join(
                (cells[y] if y < len(cells) else b"").ljust(cell_width * 3, b"\x40") for cells in band)
            rows.append(row.ljust(width * 3, b"\x40"))
        rows.extend([b"\x40" * width * 3] * GAP)
    return png(width, rows[:-GAP])


def main():
    if len(sys.argv) < 4:
        sys.exit("Usage: gate-proof.py GATE STATUS SINCE_EPOCH_SECONDS [FOLDER | SOUND.wav]...")
    gate, status, since = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    inputs = [Path(argument) for argument in sys.argv[4:]]
    paths = [path for folder in inputs if folder.is_dir() for path in folder.glob("*.ppm") if path.stat().st_mtime >= since]
    paths.sort(key=lambda path: (path.stat().st_mtime_ns, path.name))
    if paths:
        output = Path(__file__).resolve().parent.parent / "build" / "proof" / f"{gate}.png"
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_bytes(sheet([frame(path) for path in paths]))
        print(f"Proof: {output} ({len(paths)} frames)")
    else:
        print(f"Proof: none, {gate} captured no frames")
    for sound in inputs:
        if sound.suffix == ".wav" and sound.is_file() and sound.stat().st_mtime >= since:
            print(f"Sound: {sound.resolve()}")
    print(f"{gate} passed" if status == 0 else f"{gate} FAILED")
    return status


if __name__ == "__main__":
    sys.exit(main())
