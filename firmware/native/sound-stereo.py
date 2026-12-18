#!/usr/bin/env python3

import array
import csv
import math
import sys
import wave
from pathlib import Path

RATE = 44100
TONES = (("left", 400), ("right", 800))
TOLERANCE = 0.05
WINDOW = RATE // 10
PERIOD = 54


def pitch(side):
    rising = [i for i in range(1, len(side)) if side[i - 1] < 0 <= side[i]]
    if len(rising) < 2:
        raise ValueError("no tone")
    return (len(rising) - 1) * RATE / (rising[-1] - rising[0])


def strength(side, hertz):
    turn = 2 * math.pi * hertz / RATE
    return math.hypot(sum(v * math.cos(turn * i) for i, v in enumerate(side)),
                      sum(v * math.sin(turn * i) for i, v in enumerate(side))) * 2 / len(side)


def tones(sides):
    sounding = [i for i, pair in enumerate(zip(*sides)) if any(pair)]
    if not sounding or sounding[-1] - sounding[0] < RATE:
        raise ValueError("less than one second of sound")
    for start in range(sounding[0], sounding[-1] - WINDOW, WINDOW):
        parts = [side[start:start + WINDOW] for side in sides]
        for part, (name, hertz) in zip(parts, TONES):
            found = pitch(part)
            if abs(found / hertz - 1) > TOLERANCE:
                raise ValueError(f"{name} plays {found:.1f} Hz at {start / RATE:.2f} s, expected {hertz} Hz")
        pitches = [pitch(part) for part in parts]
        for part, own, other, (name, _) in zip(parts, pitches, pitches[::-1], TONES):
            share = strength(part, other) / strength(part, own)
            if share > TOLERANCE:
                raise ValueError(f"{name} holds {share:.0%} of the other side's tone at {start / RATE:.2f} s")
    return [pitch(side[sounding[0]:sounding[-1] + 1]) for side in sides]


def block(path, left):
    with path.with_suffix(".csv").open() as trace:
        rows = list(csv.DictReader(trace))
    start = next(int(row["time_ns"]) for row in rows if row["kind"] == "dsp" and int(row["value"]) == 0x91)
    end = next(int(row["time_ns"]) for row in rows if row["kind"] == "irq" and int(row["time_ns"]) > start)
    low, high = [int(row["value"]) for row in rows if row["kind"] == "dsp-arg" and int(row["reg"]) == 0x48]
    count = low + high * 256 + 1
    frames = (end - start) * left * PERIOD / 10**9
    if abs(frames / (count / 2) - 1) > TOLERANCE:
        raise ValueError(f"interrupt after {frames:.0f} frames for {count} bytes, expected {count // 2}")
    return f"interrupt after {frames:.0f} frames for {count} bytes"


def damaged(left, right):
    mixed = array.array("h", ((a + b) // 2 for a, b in zip(left, right)))
    half = len(left) // 2
    yield "swapped sides", [right, left]
    yield "the left tone on both sides", [left, left]
    yield "the right tone on both sides", [right, right]
    yield "both tones on both sides", [mixed, mixed]
    yield "sides that swap halfway", [left[:half] + right[half:], right[:half] + left[half:]]


def main():
    path = Path(sys.argv[1])
    with wave.open(str(path), "rb") as source:
        if (source.getframerate(), source.getnchannels(), source.getsampwidth()) != (RATE, 2, 2):
            sys.exit(f"FAIL {path}: expected 44100 Hz s16 stereo")
        samples = array.array("h", source.readframes(source.getnframes()))
    sides = [samples[::2], samples[1::2]]
    try:
        left, right = tones(sides)
        print(f"ok   {path.name}: left {left:.1f} Hz only, right {right:.1f} Hz only, {block(path, left)}")
    except ValueError as error:
        sys.exit(f"FAIL {path}: {error}")
    failed = False
    for name, bad in damaged(*sides):
        try:
            tones(bad)
            print(f"FAIL stereo: accepted {name}")
            failed = True
        except ValueError as error:
            print(f"ok   stereo: rejected {name}: {error}")
    sys.exit(failed)


if __name__ == "__main__":
    main()
