import struct
import sys
from pathlib import Path

SYSTEM_COLORS = [
    (192, 192, 192), (160, 160, 164), (164, 200, 240), (255, 255, 255), (255, 255, 255),
    (255, 255, 255), (0, 0, 0), (0, 0, 0), (0, 0, 0), (0, 0, 0),
    (192, 192, 192), (192, 192, 192), (255, 251, 240), (164, 200, 240), (0, 0, 0),
    (192, 192, 192), (128, 128, 128), (192, 192, 192), (0, 0, 0), (0, 0, 0),
]
LEVELS = (0, 128, 192, 255)
STOCK_FONTS = [
    (12, 8, 255, 1, b"Terminal"),
    (12, 9, 0, 1, b"Courier"),
    (12, 9, 0, 2, b"Helv"),
]


def colors(entries):
    return b"".join(bytes((red, green, blue, 0)) for red, green, blue in entries)


def config():
    thumb, icon_ratio, cursor_ratio, border = 17, 2, 1, 1
    return struct.pack("<9H", thumb, thumb, icon_ratio, icon_ratio, cursor_ratio, cursor_ratio, 0, border, border) + colors(SYSTEM_COLORS)


def color_table():
    entries = [(red, green, blue) for red in LEVELS for green in LEVELS for blue in LEVELS][:48]
    return struct.pack("<H", len(entries)) + colors(entries)


def fonts():
    precision, quality = 2, 2
    return b"".join(
        struct.pack("<5H8B", height, width, 0, 0, 0, 0, 0, 0, charset, 0, precision, quality, pitch) + face + b"\0"
        for height, width, charset, pitch, face in STOCK_FONTS)


out = Path(sys.argv[1])
(out / "config.bin").write_bytes(config())
(out / "colortab.bin").write_bytes(color_table())
(out / "fonts.bin").write_bytes(fonts())
