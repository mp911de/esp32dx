#!/usr/bin/env python3

import array
import csv
import math
import sys
import wave
from pathlib import Path

RATE = 44100
TOLERANCE_DB = 1
PRO_DB = (-46, -23, -19, -15, -11, -7, -4, 0)
OLD = (("power on", 0xFF, 0xFF, 0xFF), ("left only", 0xFF, 0xF0, 0xF0), ("right only", 0xFF, 0x0F, 0x0F),
       ("middle pair 77h", 0xFF, 0x77, 0x77), ("unequal pairs", 0xFF, 0xA4, 0x6E), ("unequal pairs and master", 0xBD, 0xA4, 0x6E),
       ("master", 0xBD, 0xFF, 0xFF), ("mixer reset", 0xFF, 0xFF, 0xFF))
NEW = (("32h to 35h", (31, 31), (21, 11), (17, 28)), ("30h to 35h", (24, 27), (21, 11), (17, 28)))


def old(card, value):
    levels = value >> 4, value & 15
    return [PRO_DB[level >> 1] if card == "sbpro" else 4 * (level - 15) for level in levels]


def new(levels):
    return [2 * (level - 31) for level in levels]


def expected(card):
    if card == "adlib":
        return [(name, {"FM": [0, 0]}) for name, *_ in OLD]
    rows = [(name, *(old(card, value) for value in values)) for name, *values in OLD]
    if card == "sb16":
        rows += [(name, *map(new, values)) for name, *values in NEW]
    return [(name, {source: [a + b for a, b in zip(master, own)] for source, own in (("DMA", voice), ("DAC", voice), ("FM", midi))})
            for name, master, voice, midi in rows]


def spans(rows):
    found = {"DMA": [], "FM": [], "DAC": []}
    begin = {}
    for row in rows:
        kind, value, reg = row["kind"], int(row["value"] or 0), int(row["reg"] or 0)
        frame = int(row["clock"]) * RATE // int(row["hz"])
        if kind == "dsp" and value == 0x14:
            begin["DMA"] = frame
        elif kind == "irq" and "DMA" in begin:
            found["DMA"].append((begin.pop("DMA"), frame))
        elif kind == "dac" and value != 0x80:
            begin.setdefault("DAC", frame)
        elif kind == "dac" and "DAC" in begin:
            found["DAC"].append((begin.pop("DAC"), frame))
        elif kind == "opl" and reg == 0xB0 and value & 0x20:
            begin["FM"] = frame
        elif kind == "opl" and reg == 0xB0 and "FM" in begin:
            found["FM"].append((begin.pop("FM"), frame))
    return {source: [(a + (b - a) // 5, b - (b - a) // 5) for a, b in places] for source, places in found.items()}


def strength(samples):
    mean = sum(samples) / len(samples)
    return math.sqrt(sum((value - mean) ** 2 for value in samples) / len(samples))


def measure(sides, places, wanted):
    lines = []
    for source in wanted[0][1]:
        if len(places[source]) != len(wanted):
            raise ValueError(f"{len(places[source])} {source} tones, expected {len(wanted)}")
    for index, (name, sources) in enumerate(wanted):
        parts = []
        for source, levels in sources.items():
            found = []
            for side, level, label in zip(sides, levels, ("left", "right")):
                full = strength(side[slice(*places[source][0])])
                now = strength(side[slice(*places[source][index])])
                if full < 1000:
                    raise ValueError(f"{source} {label} is silent at full volume")
                want = full * 10 ** (level / 20)
                heard = 20 * math.log10(now / full) if now else -math.inf
                found.append(f"{heard:.1f}")
                if abs(now - want) > max(1, want * (10 ** (TOLERANCE_DB / 20) - 1)):
                    raise ValueError(f"{name}: {source} {label} plays at {heard:.1f} dB, expected {level} dB")
            parts.append(f"{source} {'/'.join(found)}")
        lines.append(f"{name}: {', '.join(parts)} dB")
    full = [strength(side[slice(*places["FM"][0])]) for side in sides]
    if abs(20 * math.log10(full[0] / full[1])) > TOLERANCE_DB:
        raise ValueError("the sides differ at full volume")
    return lines


def main():
    card, path = sys.argv[1], Path(sys.argv[2])
    with wave.open(str(path), "rb") as source:
        if (source.getframerate(), source.getnchannels(), source.getsampwidth()) != (RATE, 2, 2):
            sys.exit(f"FAIL {path}: expected 44100 Hz s16 stereo")
        samples = array.array("h", source.readframes(source.getnframes()))
    left, right = samples[::2], samples[1::2]
    with path.with_suffix(".csv").open() as trace:
        places = spans(csv.DictReader(trace))
    wanted = expected(card)
    try:
        for line in measure((left, right), places, wanted):
            print(f"ok   {path.name} {line}")
    except ValueError as error:
        sys.exit(f"FAIL {path}: {error}")
    if card == "adlib":
        return
    failed = False
    for name, bad in (("swapped sides", (right, left)), ("the left side twice", (left, left)), ("the right side twice", (right, right))):
        try:
            measure(bad, places, wanted)
            print(f"FAIL volume {card}: accepted {name}")
            failed = True
        except ValueError as error:
            print(f"ok   volume {card}: rejected {name}: {error}")
    sys.exit(failed)


if __name__ == "__main__":
    main()
