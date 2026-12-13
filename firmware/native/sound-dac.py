#!/usr/bin/env python3

import csv
import struct
import sys
import wave

with open(sys.argv[1]) as trace:
    rows = [row for row in csv.DictReader(trace)
            if row["kind"] == "dac" or row["kind"] == "dsp" and int(row["value"]) == 0xD3]
assert [(row["kind"], int(row["value"])) for row in rows] == [("dac", sample) for sample in range(0, 256, 8)] + [("dsp", 0xD3)], rows
clocks = [int(row["clock"]) for row in rows]
periods = {later - earlier for earlier, later in zip(clocks, clocks[1:-1])}
assert len(periods) == 1, periods

with wave.open(sys.argv[2]) as source:
    rate = source.getframerate()
    frames = [int(row["clock"]) * rate // int(row["hz"]) for row in rows]
    start = frames[0] - 1
    source.setpos(start)
    data = source.readframes(frames[-1] - start + 2)

edges = []
previous = 0
for frame, (left, right) in enumerate(struct.iter_unpack("<hh", data), start):
    assert left == right, (frame, left, right)
    if left != previous:
        edges.append((frame, left))
        previous = left

expected = list(zip(frames, list(range(-32768, 32768, 2048)) + [0]))
assert edges == expected, [pair for pair in zip(edges, expected) if pair[0] != pair[1]]
print(f"DAC ramp: 32 samples {periods.pop()} Guest clocks apart, "
      "each level on the frame that holds the clock count of its sample write, on both channels")
