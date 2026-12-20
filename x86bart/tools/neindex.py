import struct
import zlib

RECORD = struct.Struct("<5I4H48s")
LIMIT = 16384


def identifier(payload):
    return zlib.crc32(payload), len(payload)
