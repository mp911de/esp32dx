import hashlib
import struct

RECORD = struct.Struct("<5I4H48s")
LIMIT = 16384


def identifier(publisher, payload):
    return struct.unpack_from("<II", hashlib.sha256(publisher + payload).digest())
