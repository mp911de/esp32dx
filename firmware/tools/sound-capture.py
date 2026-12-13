import struct
import sys
import time
import wave

from browser import WebSocket

USAGE = "Usage: sound-capture.py BASE_URL SECONDS WAV"
RATE = 44100


def frame(stream):
    first, second = stream.read(2)
    length = second & 0x7F
    if length == 126:
        length = struct.unpack(">H", stream.read(2))[0]
    elif length == 127:
        length = struct.unpack(">Q", stream.read(8))[0]
    return first & 0x0F, stream.read(length)


def main():
    if len(sys.argv) != 4:
        sys.exit(USAGE)
    stream = WebSocket(sys.argv[1].replace("http://", "ws://", 1) + "api/v1/sound")
    print("Sound stream open", flush=True)
    end = time.monotonic() + float(sys.argv[2])
    data = b""
    while time.monotonic() < end:
        kind, payload = frame(stream)
        if kind == 2:
            data += payload
    samples = struct.unpack(f"<{len(data) // 2}h", data[:len(data) // 2 * 2])
    with wave.open(sys.argv[3], "wb") as out:
        out.setnchannels(2)
        out.setsampwidth(2)
        out.setframerate(RATE)
        out.writeframes(data)
    levels = sorted(set(samples))
    shown = " ".join(str(level) for level in levels) if len(levels) <= 8 else f"{len(levels)} distinct"
    print(f"frames {len(samples) // 2} peak {max((abs(sample) for sample in samples), default=0)} levels {shown}")


if __name__ == "__main__":
    main()
