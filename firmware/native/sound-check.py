#!/usr/bin/env python3

import array
import math
import sys
import wave
from pathlib import Path


def main():
    for argument in sys.argv[1:]:
        path = Path(argument)
        with wave.open(str(path), "rb") as source:
            assert source.getnchannels() == 2
            assert source.getsampwidth() == 2
            assert source.getframerate() == 44100
            samples = array.array("h", source.readframes(source.getnframes()))
        if sys.byteorder != "little":
            samples.byteswap()
        left, right = samples[::2], samples[1::2]
        assert left == right, f"{path}: stereo duplication"
        audible = [value for value in left if value]
        assert len(audible) > 10000, f"{path}: no sustained signal"
        rms = math.sqrt(sum(value * value for value in audible) / len(audible))
        assert rms > 100, f"{path}: inaudible signal"
        onset = next(index for index, value in enumerate(left) if value)
        print(f"{path.name}: onset={onset / 44.1:.3f}ms nonzero={len(audible)} rms={rms:.1f}")
        width, height = 720, 240
        pixels = bytearray([240] * width * height * 3)
        for x in range(width):
            index = onset + x * 2
            value = left[index] if index < len(left) else 0
            y = min(height - 1, max(0, height // 2 - value * 110 // 32768))
            offset = (y * width + x) * 3
            pixels[offset:offset + 3] = bytes([20, 80, 20])
        path.with_suffix(".ppm").write_bytes(f"P6\n{width} {height}\n255\n".encode() + pixels)


if __name__ == "__main__":
    main()
