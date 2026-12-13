import csv
import sys
import wave
from pathlib import Path


def frame(ns, rate, tick):
    return ((ns * rate + tick * 10**9) * 44100 - 1) // (10**9 * rate)


def ramp(path, samples, rows):
    stream = path.stem.startswith("stream-")
    bits = 16 if path.stem == "stream-16" else 8
    rates = [int(r["value"]) for r in rows if r["kind"] == "dsp-arg" and int(r["reg"]) == 0x41]
    rate = rates[0] * 256 + rates[1]
    if stream:
        assert rate == 22050 and rates[2:] == [0xac, 0x44]
    else:
        assert rate in (8000, 11025, 22000)
    command = 0xb6 if bits == 16 else 0xc0
    args = [int(r["time_ns"]) for r in rows if r["kind"] == "dsp-arg" and int(r["reg"]) == command]
    assert len(args) == 3, path
    start = args[-1]
    count = (512 if bits == 8 else 1024) if stream else 4096
    raw = bytes(i * 8 % 256 for i in range(count * bits // 8))
    levels = [(v - 128) * 256 for v in raw] if bits == 8 else memoryview(raw).cast("h")
    if stream:
        mask, unmask = [int(r["time_us"]) * 1000 for r in rows if r["kind"] == "dma"
                        and int(r["port"]) in (10, 212) and int(r["time_us"]) * 1000 > start][:2]
        halt, resume = [int(r["time_ns"]) for r in rows if r["kind"] == "dsp"
                        and int(r["value"]) in (0xd0, 0xd4)]
        change = [int(r["time_ns"]) for r in rows if r["kind"] == "dsp-arg" and int(r["reg"]) == 0x41][-1]

        def ticks(ns):
            return (ns - start) * rate // 10**9

        assert ticks(mask) == ticks(mask + 999) and ticks(unmask) == ticks(unmask + 999)
        first = ticks(mask)
        lost = ticks(unmask) - first
        before_halt = ticks(halt) - lost
        before_change = before_halt + (change - resume) * rate // 10**9
        assert 0 < first < before_halt < before_change < count and lost > 0
    for i, level in enumerate(levels, 1):
        origin, hz, tick = start, rate, i
        if stream:
            if i > before_change:
                origin, hz, tick = change, 44100, i - before_change
            elif i > before_halt:
                origin, tick = resume, i - before_halt
            elif i > first:
                tick += lost
        end = frame(origin, hz, tick + 1)
        if stream and i == before_change:
            end = frame(change, 44100, 1)
        assert end <= len(samples), f"{path}: truncated ramp"
        for k in range(frame(origin, hz, tick), end):
            samples[k] = level


def flight(samples, rows):
    segments = []
    opl = bytearray()
    for row in rows:
        kind = row["kind"]
        if kind == "pcm":
            assert int(row["port"]) == 8 and int(row["reg"]) == 0
            segments.append((int(row["time_ns"]), int(row["value"]), bytearray()))
        elif kind == "grant":
            segments[-1][2].extend(bytes.fromhex(row["value"]))
        elif kind == "adlib":
            opl.extend(bytes.fromhex(row["value"]))
    assert len(opl) == len(samples) * 2 and any(opl) and any(raw for _, _, raw in segments)
    samples[:] = memoryview(opl).cast("h")
    for start, rate, raw in segments:
        for tick, byte in enumerate(raw, 1):
            for k in range(frame(start, rate, tick), frame(start, rate, tick + 1)):
                samples[k] = max(-32768, min(32767, samples[k] + (byte - 128) * 256))


def check(path):
    with wave.open(str(path)) as wav:
        assert (wav.getframerate(), wav.getnchannels(), wav.getsampwidth()) == (44100, 2, 2)
        actual = wav.readframes(wav.getnframes())
        assert len(actual) == wav.getnframes() * 4
    mono = bytearray(len(actual) // 2)
    samples = memoryview(mono).cast("h")
    with path.with_suffix(".csv").open() as trace:
        rows = csv.DictReader(trace)
        if path.name == "flight.wav":
            flight(samples, rows)
        else:
            ramp(path, samples, list(rows))
    expected = bytearray(len(actual))
    expected[0::4] = expected[2::4] = mono[0::2]
    expected[1::4] = expected[3::4] = mono[1::2]
    if expected != actual:
        offset = next(i for i, pair in enumerate(zip(expected, actual)) if pair[0] != pair[1])
        raise SystemExit(f"{path}: PCM mismatch at frame {offset // 4}")
    print(f"{path.name}: {len(samples)} stereo frames exact")


for name in sys.argv[1:]:
    check(Path(name))
