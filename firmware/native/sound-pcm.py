import csv
import struct
import sys
import wave
from pathlib import Path


def frame(ns, rate, tick):
    return ((ns * rate + tick * 10**9) * 44100 - 1) // (10**9 * rate)


def ramp(path, samples, rows):
    stream = path.stem.startswith("stream-")
    pro = "sbpro" in path.stem
    bits = 16 if path.stem == "stream-16" else 8
    rates = [int(r["value"]) for r in rows if r["kind"] == "dsp-arg" and int(r["reg"]) == (0x40 if pro else 0x41)]
    rate = 10**6 // (256 - rates[0]) if pro else rates[0] * 256 + rates[1]
    if stream:
        assert rate == 22050 and rates[2:] == [0xac, 0x44]
    else:
        assert rate in (8000, 11025, 22000)
    command = 0x14 if pro else 0xb6 if bits == 16 else 0xc0
    args = [int(r["time_ns"]) for r in rows if r["kind"] == "dsp-arg" and int(r["reg"]) == command]
    assert len(args) == (2 if pro else 3), path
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


def fast(path, samples, rows):
    pro = "sbpro" in path.stem
    args = [int(r["value"]) for r in rows if r["kind"] == "dsp-arg"]
    rate, count = 10**6 // (256 - args[0]), args[1] + args[2] * 256 + 1
    audible, dac, starts, times, levels = True, [], [], [], 0
    for row in rows:
        now, value = int(row["time_ns"] or 0), int(row["value"])
        if row["kind"] == "dsp" and value in (0xd1, 0xd3):
            audible = value == 0xd1 or not pro
            dac.append((row, 0))
        elif row["kind"] == "dsp" and value == 0x91:
            starts.append(now)
            for tick in range(1, count + 1):
                for k in range(frame(now, rate, tick), frame(now, rate, tick + 1)):
                    samples[k] = ((tick - 1) * 8 % 256 - 128) * 256 if audible else 0
        elif row["kind"] == "irq":
            times.append(now - starts[-1])
        elif row["kind"] == "dac":
            levels += 1
            dac.append((row, (value - 128) * 256 if audible else 0))
    frames = [int(row["clock"]) * 44100 // int(row["hz"]) for row, _ in dac]
    for (_, level), start, end in zip(dac, frames, frames[1:]):
        if level:
            samples[start:end] = memoryview(struct.pack("<h", level) * (end - start)).cast("h")
    assert levels == 32 and len(starts) == len(times) == 2, f"{path}: the program did not run to its end"
    due = count * 10**9 // rate
    assert all(abs(time - due) < 10**5 for time in times), f"{path}: interrupts after {times} ns, expected {due} ns"
    print(f"{path.name}: interrupts after {times[0] / 1000:.1f} us and {times[1] / 1000:.1f} us, due after {due / 1000:.1f} us")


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
        elif path.stem.startswith("fast-"):
            fast(path, samples, list(rows))
        else:
            ramp(path, samples, list(rows))
    expected = bytearray(len(actual))
    expected[0::4] = expected[2::4] = mono[0::2]
    expected[1::4] = expected[3::4] = mono[1::2]
    if expected != actual:
        offset = next(i for i, pair in enumerate(zip(expected, actual)) if pair[0] != pair[1])
        wanted, played = (memoryview(data).cast("h")[offset // 2] for data in (expected, actual))
        raise SystemExit(f"{path}: PCM mismatch at frame {offset // 4}, expected {wanted}, recorded {played}")
    print(f"{path.name}: {len(samples)} stereo frames exact")


for name in sys.argv[1:]:
    check(Path(name))
