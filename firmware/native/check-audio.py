import array
import csv
import sys
import wave
from pathlib import Path

path = Path(sys.argv[1])
with wave.open(str(path), 'rb') as wav:
    if (wav.getnchannels(), wav.getsampwidth(), wav.getframerate()) != (2, 2, 44100):
        raise ValueError('Expected 44100 Hz s16 stereo')
    samples = array.array('h', wav.readframes(wav.getnframes()))
if sys.byteorder != 'little':
    samples.byteswap()
left, right = samples[::2], samples[1::2]
if left != right or set(left) != {-3072, 0, 3072}:
    raise ValueError('Speaker must have equal stereo channels and levels -3072, 0, 3072')
if any(left[:10*44100]):
    raise ValueError('Expected silence before the game starts')
rows = list(csv.DictReader(Path(sys.argv[2]).open()))
data_on = False
for row in rows:
    if row['kind'] == 'io' and int(row['port']) == 0x61:
        data_on = bool(int(row['value']) & 2)
    row['sounding'] = bool(int(row['active']) and data_on and
                            int(row['mode']) == 3 and int(row['divisor']) >= 55)

def segments(kind):
    result = []
    previous = None
    start = 0
    for row in rows:
        if row['kind'] != kind:
            continue
        time = int(row['time_us']) / 1000000 if kind == 'io' else int(row['start_frame']) / 44100
        if time >= 27:
            break
        key = (int(row['sounding']), int(row['divisor']), int(row['mode']))
        if key != previous:
            if previous is not None and time > start:
                result.append((previous, start, time))
            previous, start = key, time
    return result

io = [(k, a, b) for k, a, b in segments('io') if k[0] and k[2] == 3 and b-a >= .010]
mix = [(k, a, b) for k, a, b in segments('mix') if k[0] and k[2] == 3 and b-a >= .010]
for row in rows:
    if row['kind'] != 'mix':
        continue
    start, count = int(row['start_frame']), int(row['frames'])
    sounding = row['sounding']
    if any((value != 0) != bool(sounding) for value in left[start:start+count]):
        raise ValueError('PCM note boundaries disagree with sampled speaker state')
notes = []
for key, start, end in io:
    candidates = [(a, b) for k, a, b in mix if k == key and abs(a-start) < .030]
    if candidates:
        a, b = min(candidates, key=lambda x: abs(x[0]-start))
        notes.append(((end-start)*1000, (b-a)*1000))
if len(notes) != len(io) or len(mix) != len(io):
    raise ValueError('Title notes were lost or merged by mixer scheduling')
short = [(a, b) for a, b in notes if 50 <= a <= 60]
if not short:
    raise ValueError('No short title notes found in PIT write trace')
if not any(mix[i+1][1] > mix[i][2] for i in range(len(mix)-1)):
    raise ValueError('No silence between title notes')
title = left[10*44100:27*44100]
if not title.count(0) or not any(title):
    raise ValueError('Title must contain notes and silence')
print('Sound: silence before start, stereo levels -3072/0/3072, title gaps present')
print(f'Title notes: {len(short)}, PIT ms {sorted({round(a, 3) for a, _ in short})}, '
      f'WAV ms {sorted({round(b, 3) for _, b in short})}')
print(f'Maximum note length error: {max(abs(a-b) for a,b in short):.3f} ms')
