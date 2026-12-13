import array
import sys
import wave

RATE = 44100
LEVEL = 3072
GAP = RATE // 100
CLICK = RATE // 400

path, start, moves = sys.argv[1], float(sys.argv[2]), int(sys.argv[3])
with wave.open(path, 'rb') as wav:
    if (wav.getnchannels(), wav.getsampwidth(), wav.getframerate()) != (2, 2, RATE):
        raise ValueError('Expected 44100 Hz s16 stereo')
    samples = array.array('h', wav.readframes(wav.getnframes()))
if sys.byteorder != 'little':
    samples.byteswap()
left, right = samples[::2], samples[1::2]
if left != right or not set(left) <= {-LEVEL, 0, LEVEL}:
    raise ValueError(f'Speaker must have equal stereo channels and levels -{LEVEL}, 0, {LEVEL}')

bursts = []
for index, value in enumerate(left):
    if value:
        if bursts and index - bursts[-1][1] <= GAP:
            bursts[-1][1] = index
        else:
            bursts.append([index, index])
if not bursts or bursts[0][0] < start * RATE:
    raise ValueError(f'Expected silence until the first move at {start} s')
clicks = [b for b in bursts if b[1] - b[0] < CLICK and min(left[b[0]:b[1] + 1]) >= 0]
tones = [b for b in bursts if b[1] - b[0] >= CLICK and min(left[b[0]:b[1] + 1]) < 0]
if len(clicks) < moves:
    raise ValueError(f'{len(clicks)} speaker clicks for {moves} moves')
if len(tones) < 4 or tones[0][0] < clicks[-1][1]:
    raise ValueError(f'Expected the level jingle after the last move, found {len(tones)} tones')
if len(clicks) + len(tones) != len(bursts):
    raise ValueError(f'{len(bursts) - len(clicks) - len(tones)} sounds are neither clicks nor tones')
print(f'Sound: {len(clicks)} clicks from {clicks[0][0] / RATE:.3f} s, '
      f'{len(tones)} jingle tones from {tones[0][0] / RATE:.3f} s')
