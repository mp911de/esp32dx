#!/usr/bin/env python3

import array
import collections
import random
import statistics
import sys
import wave

RATE = 44100
SEED = 0xACE1
TAPS = 0xB400
TICK = 1193 * RATE / 1193182
ADLIB_HZ = 408 * 49716 / 65536
WINDOW = 24
KEY = 40
LATENCY = 14
LIVE_LATENCY = 44
SHORTEST = 22
BLOCK = 128
RELEASE = 150
QUIET = 56
SETTLED = 4
TRIALS = 20
OPL_ROUNDING = 80
USAGE = "Usage: sound-signal.py speaker|live|sb|adlib WAV... | sound-signal.py --self-test speaker|sb|adlib WAV"


def states(count):
    state = SEED
    for _ in range(count):
        state = state >> 1 ^ (TAPS if state & 1 else 0)
        yield state


BITS = [state & 1 for state in states(65535)]
WAVE = [((state & 0xFF | 1) - 128) * 256 for state in states(65536)]


def position(bits):
    text = "".join(map(str, BITS + BITS[:WINDOW]))
    for start in range(0, len(bits) - WINDOW, WINDOW):
        found = text.find("".join(map(str, bits[start:start + WINDOW])))
        if found >= 0:
            return start, found
    raise ValueError("the sequence is not in the recording")


def clocked(edges, spacing, tolerance):
    if len(edges) < WINDOW:
        raise ValueError(f"only {len(edges)} level changes")
    bits = []
    starts = []
    for (at, level), (after, _) in zip(edges, edges[1:]):
        length = max(1, round((after - at) / spacing))
        bits += [level] * length
        starts += [at + index * spacing for index in range(length)]
    start, index = position(bits)
    changes = [k for k in range(1, len(BITS)) if BITS[k] != BITS[k - 1]]
    first = next(n for n, (at, _) in enumerate(edges) if at >= starts[start] - 1)
    wanted = [k for k in changes if k >= index - WINDOW]
    while BITS[wanted[0]] != edges[first][1] or round((edges[first + 1][0] - edges[first][0]) / spacing) != wanted[1] - wanted[0] \
            or round((edges[first + 2][0] - edges[first + 1][0]) / spacing) != wanted[2] - wanted[1] or wanted[0] < index:
        if wanted[0] < index:
            wanted.pop(0)
        else:
            first += 1
        if first + 2 >= len(edges) or len(wanted) < 3:
            raise ValueError("the level changes never match the sequence")
    origin = statistics.median(at - k * spacing for (at, level), k in zip(edges[first:], wanted) if level)
    worst = 0
    rises = []
    for (at, level), k in zip(edges[first:], wanted):
        off = at - (origin + k * spacing)
        worst = max(worst, abs(off))
        if level:
            rises.append(off)
        if abs(off) > tolerance:
            raise ValueError(f"level change at {at / RATE:.4f} s is {off / RATE * 1000:+.2f} ms away from its place")
    for split in range(SETTLED, len(rises) - SETTLED + 1):
        shift = statistics.fmean(rises[split:]) - statistics.fmean(rises[:split])
        if abs(shift) > BLOCK / 2:
            raise ValueError(f"everything after note {split} is {shift / RATE * 1000:+.2f} ms away from its place")
    return f"{len(edges) - first} changes in place, worst {worst / RATE * 1000:.2f} ms"


def speaker(samples, latency=LATENCY):
    if not set(samples) <= {0, 3072}:
        raise ValueError(f"levels {sorted(set(samples))[:8]}")
    edges = [(i, int(samples[i] > 0)) for i in range(1, len(samples)) if samples[i] != samples[i - 1]]
    return clocked(edges, TICK, latency)


def live(samples):
    return speaker(samples, LIVE_LATENCY)


def sb(samples):
    start = next((i for i, value in enumerate(samples) if value), len(samples))
    samples = samples[start:]
    if len(samples) < RATE:
        raise ValueError("less than one second of sound")
    places = {tuple(WAVE[(i + k) % 65536] for k in range(KEY)): i for i in range(65536)}
    origin = None
    for begin in (2, 3):
        key = tuple(samples[begin:begin + 2 * KEY:2])
        if key in places and samples[begin] == samples[begin + 1]:
            origin = begin - 2 * places[key]
            break
    if origin is None:
        raise ValueError("the sequence is not in the recording")
    for i in range(4, len(samples)):
        if samples[i] != WAVE[(i - origin) // 2 % 65536]:
            raise ValueError(f"sample at {(start + i) / RATE:.4f} s is {samples[i]}, expected {WAVE[(i - origin) // 2 % 65536]}")
    return f"{len(samples) - 4} samples in place"


def adlib(samples):
    peak = max(abs(value) for value in samples)
    if peak < 1000:
        raise ValueError(f"peak {peak}")
    period = RATE / ADLIB_HZ
    half = round(period / 2)
    loud = [i for i, value in enumerate(samples) if abs(value) > peak / 8]
    edges = []
    last = None
    for i in loud:
        if last is None or i - last > half:
            if last is not None:
                edges.append((last + 1, 0))
            edges.append((i, 1))
        last = i
    result = clocked(edges, 50 * TICK, 1.5 * period)
    shape = None
    for begin, level in edges:
        if level and begin + RELEASE < len(samples):
            note = samples[begin:begin + RELEASE]
            shape = shape or note
            if max(abs(a - b) for a, b in zip(note, shape)) > OPL_ROUNDING:
                raise ValueError(f"the note at {begin / RATE:.4f} s starts unlike the others")
    limit = peak * (2 * 3.14159 * ADLIB_HZ / RATE) ** 2 + OPL_ROUNDING
    cycles = length = 0
    for (begin, level), (end, _) in zip(edges, edges[1:]):
        if not level:
            continue
        inner = range(begin + 4, end - RELEASE)
        for i in inner:
            if abs(samples[i + 1] - 2 * samples[i] + samples[i - 1]) > limit:
                raise ValueError(f"break in the tone at {i / RATE:.4f} s")
        rising = [i for i in inner if samples[i - 1] < 0 <= samples[i]]
        cycles += len(rising) - 1
        length += rising[-1] - rising[0]
    pitch = cycles * RATE / length
    if abs(pitch / ADLIB_HZ - 1) > 0.002:
        raise ValueError(f"pitch {pitch:.2f} Hz, expected {ADLIB_HZ:.2f} Hz")
    return f"{result}, pitch {pitch:.2f} Hz"


CHECKS = {"speaker": speaker, "live": live, "sb": sb, "adlib": adlib}


def read(path):
    with wave.open(path, "rb") as source:
        if (source.getframerate(), source.getnchannels(), source.getsampwidth()) != (RATE, 2, 2):
            raise ValueError("expected 44100 Hz s16 stereo")
        samples = array.array("h", source.readframes(source.getnframes()))
    if samples[::2] != samples[1::2]:
        raise ValueError("the stereo channels differ")
    return list(samples[::2])


def longest(flags):
    best = run = 0
    for flag in flags:
        run = run + 1 if flag else 0
        best = max(best, run)
    return best


def damaged(samples):
    sounding = [i for i, value in enumerate(samples) if value]
    low, high = sounding[0] + 2 * RATE, sounding[-1] - RATE
    places = random.Random(386)

    def silence(at, length):
        return [0] * length, length

    def repeat(at, length):
        return samples[at - length:at] + samples[at:at + length], length

    def replace(at, length):
        return samples[at - length:at], length

    def skip(at, length):
        return samples[at + length:at + 2 * length], 2 * length

    for name, change, length in (("0.5 ms gap", silence, SHORTEST), ("3 ms gap", silence, 132), ("repeated block", repeat, 128),
                                 ("replaced block", replace, 128), ("skipped block", skip, 128)):
        for _ in range(TRIALS):
            while True:
                at = places.randrange(low, high)
                patch, covered = change(at, length)
                altered = longest(a != b for a, b in zip(patch, samples[at:at + length]))
                after = at + length
                fading = change is replace and not (any(samples[after:after + QUIET]) and any(samples[after + RELEASE:after + RELEASE + QUIET]))
                if not fading and (altered >= SHORTEST or len(patch) != covered):
                    break
            yield name, samples[:at] + patch + samples[at + covered:]
    yield "pitch and tempo 1% fast", [samples[int(i * 1.01)] for i in range(int(len(samples) / 1.01))]


def main():
    arguments = sys.argv[1:]
    test = arguments[:1] == ["--self-test"]
    arguments = arguments[test:]
    if len(arguments) < 2 or arguments[0] not in CHECKS:
        sys.exit(USAGE)
    check = CHECKS[arguments[0]]
    failed = False
    for path in arguments[1:]:
        try:
            samples = read(path)
            print(f"ok   {path}: {check(samples)}")
        except ValueError as error:
            print(f"FAIL {path}: {error}")
            failed = True
            continue
        if test:
            rejected = collections.Counter()
            tried = collections.Counter()
            for name, bad in damaged(samples):
                tried[name] += 1
                try:
                    check(bad)
                except ValueError:
                    rejected[name] += 1
            for name, count in tried.items():
                missed = rejected[name] != count
                print(f"{'FAIL' if missed else 'ok  '} {arguments[0]}: rejected {rejected[name]} of {count} with a {name}")
                failed |= missed
    sys.exit(failed)


if __name__ == "__main__":
    main()
