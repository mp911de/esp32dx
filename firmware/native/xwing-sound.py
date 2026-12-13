#!/usr/bin/env python3

import array
import csv
import sys
import wave
from pathlib import Path

RATE, BLOCK = 44100, 128
PIT_CONTROL = 0x43
KEY_ON, RHYTHM, DRUMS = 0x20, 0x20, 0x1F

folder = Path(sys.argv[1])
ends = {name: int(ms) * RATE // 1000 for name, ms in (segment.split('=') for segment in sys.argv[2:])}
with (folder / 'flight.csv').open() as trace:
    rows = [(row['kind'], int(row['clock']) * RATE // int(row['hz']), int(row['port'] or 0), int(row['reg'] or 0), int(row['value']))
            for row in csv.DictReader(trace) if row['kind'] in ('opl', 'io', 'dsp')]
with wave.open(str(folder / 'flight.wav'), 'rb') as recording:
    data = recording.readframes(max(ends.values()))
samples = array.array('h', data)
if sys.byteorder != 'little':
    samples.byteswap()


def music(name, start, end, steady, said):
    voices, drums, since, keyed = set(), 0, None, set()
    writes = commands = 0
    for kind, frame, _, reg, value in rows:
        if frame >= end:
            break
        commands += kind == 'dsp' and frame >= start
        if kind != 'opl':
            continue
        writes += frame >= start
        if 0xB0 <= reg <= 0xB8:
            (voices.add if value & KEY_ON else voices.discard)(reg)
        elif reg == 0xBD:
            drums = value & DRUMS if value & RHYTHM else 0
        sounding = bool(voices or drums)
        if sounding and since is None:
            since = frame
        elif not sounding and since is not None:
            keyed.update(range(-(-max(since, start) // BLOCK), frame // BLOCK))
            since = None
    if since is not None:
        keyed.update(range(-(-max(since, start) // BLOCK), end // BLOCK))
    silent = sorted(block for block in keyed if not any(samples[block * BLOCK * 2:(block + 1) * BLOCK * 2]))
    if not keyed:
        sys.exit(f'{name}: no FM voice is keyed on {said}')
    if silent:
        sys.exit(f'{name}: {len(silent)} mixer blocks are silent while an FM voice is keyed on, the first at frame {silent[0] * BLOCK}, {said}')
    seconds = {block * BLOCK // RATE for block in keyed}
    quiet = [second for second in range(-(-start // RATE), end // RATE) if second not in seconds] if steady else []
    if quiet:
        sys.exit(f'{name}: {len(quiet)} whole seconds pass without a keyed FM voice, the first is second {quiet[0]}, {said}')
    return (f'{name}: FM music {said}: {writes} OPL writes, {len(keyed)} mixer blocks with a voice keyed on, none silent, '
            f'{"no whole second without one, " if steady else ""}{commands} DSP commands')


title = ends['title']
with wave.open(str(folder / 'title.wav'), 'wb') as cut:
    cut.setparams((2, 2, RATE, 0, 'NONE', 'not compressed'))
    cut.writeframes(data[:title * 4])
print(music('title', 0, title, False, f'from the start to the first timed input at {title / RATE:.3f} s'))
if 'mission' in ends:
    steered = ends['mission']
    loaded = max(frame for kind, frame, port, _, _ in rows if kind == 'io' and port == PIT_CONTROL and frame < steered)
    print(music('mission', loaded, steered, True,
                f'from the last PIT control write at {loaded / RATE:.3f} s to the first flight input at {steered / RATE:.3f} s'))
