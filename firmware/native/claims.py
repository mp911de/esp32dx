#!/usr/bin/env python3

import array
import re
import subprocess
import sys
import wave
from itertools import groupby
from pathlib import Path

TOLERANCE = 0.05
DROPOUT_S = 0.005
STUCK_S = 0.020
TONE_S = 0.030
LOWEST_HZ = 30
SAME_PITCH = 0.04
NAMES = {"C": 0, "D": 2, "E": 4, "F": 5, "G": 7, "A": 9, "B": 11}
NUMBER = r"(\d+(?:\.\d+)?)"
AREA = r"(?: in (\d+),(\d+) (\d+)x(\d+))?"
NOTE = r"[A-G]#?\d"


class Broken(Exception):
    pass


def require(held, expected, measured):
    if not held:
        raise Broken(f"expected {expected}, measured {measured}")
    return measured


def near(measured, expected):
    return abs(measured - expected) <= TOLERANCE * expected


def pitch(name):
    step = NAMES[name[0]] + name.count("#") + 12 * (int(name[-1]) - 4) - 9
    return 440 * 2 ** (step / 12)


class Sound:
    def __init__(self, path):
        with wave.open(str(path), "rb") as wav:
            self.rate, self.channels, width = wav.getframerate(), wav.getnchannels(), wav.getsampwidth()
            if width != 2:
                raise Broken(f"expected 16 bit samples, measured {width * 8} bit")
            samples = array.array("h", wav.readframes(wav.getnframes()))
        if sys.byteorder != "little":
            samples.byteswap()
        self.sides = [samples[side::self.channels] for side in range(self.channels)]
        self.left = self.sides[0]
        self.seconds = len(self.left) / self.rate
        self._tones = None

    def first(self):
        start = next((index for index, value in enumerate(self.left) if value), None)
        if start is None:
            raise Broken("expected sound, measured silence throughout")
        return start

    def gaps(self, start, end):
        position = start
        for value, run in groupby(self.left[start:end]):
            length = sum(1 for _ in run)
            if value == 0 or length > STUCK_S * self.rate:
                yield length / self.rate, position / self.rate
            position += length

    def periods(self):
        left = self.left
        edges = [index for index in range(1, len(left)) if left[index - 1] <= 0 < left[index]]
        return list(zip(edges, edges[1:]))

    def tones(self):
        if self._tones is None:
            runs = []
            for start, end in self.periods():
                length = end - start
                if length > self.rate / LOWEST_HZ:
                    continue
                last = runs[-1] if runs else None
                if last and last[1] == start and abs(last[3] - length) <= max(1.5, last[3] * SAME_PITCH):
                    last[1], last[2] = end, last[2] + 1
                    last[3] = (end - last[0]) / last[2]
                else:
                    runs.append([start, end, 1, length])
            tones = []
            for start, end, _, length in runs:
                if end - start < TONE_S * self.rate:
                    continue
                hertz = self.rate / length
                if tones and abs(tones[-1][2] - hertz) <= SAME_PITCH * hertz:
                    tones[-1][1] = end / self.rate
                else:
                    tones.append([start / self.rate, end / self.rate, hertz])
            self._tones = tones
        return self._tones


def wave_format(sound, rate, channels):
    expected = f"{rate} Hz {channels}"
    measured = f"{sound.rate} Hz {({1: 'mono', 2: 'stereo'}).get(sound.channels, sound.channels)}"
    return require(expected == measured, expected, measured)


def lasts(sound, seconds):
    return require(near(sound.seconds, float(seconds)), f"{seconds} s", f"{sound.seconds:.2f} s")


def silent_until(sound, seconds):
    start = sound.first() / sound.rate
    return require(start >= float(seconds), f"silence until {seconds} s", f"first sound at {start:.2f} s")


def same_sides(sound):
    where = next((index for index, pair in enumerate(zip(*sound.sides)) if len(set(pair)) > 1), None)
    return require(where is None, "equal channels", "equal channels" if where is None else f"a difference at {where / sound.rate:.4f} s")


def continuous(sound, start, end, gap, unit):
    limit = float(gap) / (1000 if unit == "ms" else 1)
    if end > len(sound.left):
        raise Broken(f"expected sound until {end / sound.rate:.2f} s, measured a recording of {sound.seconds:.2f} s")
    longest, where = max(sound.gaps(start, end), default=(0, 0))
    return require(longest <= limit * (1 + TOLERANCE), f"no gap over {gap} {unit}", f"longest gap {longest * 1000:.2f} ms at {where:.3f} s")


def plays(sound, seconds, gap, unit):
    start = sound.first()
    return continuous(sound, start, start + round(float(seconds) * sound.rate), gap, unit)


def plays_between(sound, start, end, gap, unit):
    return continuous(sound, round(float(start) * sound.rate), round(float(end) * sound.rate), gap, unit)


def tune(sound, names, seconds):
    wanted = [name for name, _ in groupby(names.split())]
    tones = sound.tones()
    best, best_at = -1, 0
    for start in range(len(tones)):
        held = 0
        while held < len(wanted) and start + held < len(tones) and near(tones[start + held][2], pitch(wanted[held])):
            held += 1
        if held == len(wanted):
            length = tones[start + held - 1][1] - tones[start][0]
            return require(near(length, float(seconds)), f"the tune in {seconds} s",
                           f"{len(wanted)} notes in {length:.2f} s from {tones[start][0]:.2f} s")
        if held > best:
            best, best_at = held, start
    if not tones:
        raise Broken("expected a tune, measured no tone")
    after = tones[best_at + best] if best_at + best < len(tones) else None
    heard = f"{after[2]:.0f} Hz at {after[0]:.3f} s" if after else "nothing"
    raise Broken(f"expected note {best + 1} {wanted[best]} {pitch(wanted[best]):.0f} Hz, measured {heard}")


def unbroken(sound, seconds):
    start = sound.first()
    end = start + round(float(seconds) * sound.rate)
    position = start
    for value, run in groupby(sound.left[start:end]):
        length = sum(1 for _ in run)
        if value == 0 and length < DROPOUT_S * sound.rate and position + length < len(sound.left):
            before, after = sound.left[position - 1], sound.left[position + length]
            if length > 1 or before * after > 0:
                raise Broken(f"expected no dropout, measured {length} missing samples ({length / sound.rate * 1000:.2f} ms) at {position / sound.rate:.4f} s")
        position += length
    return "none"


def unclipped(sound):
    for side in sound.sides:
        at = next((index for index, value in enumerate(side) if value in (-32768, 32767)), None)
        if at is not None:
            raise Broken(f"expected levels below full scale, measured full scale at {at / sound.rate:.4f} s")
    return f"peak {max(max(map(abs, side)) for side in sound.sides)}"


class Picture:
    def __init__(self, path, reader):
        data = path.read_bytes()
        fields = data.split(maxsplit=4)
        if len(fields) < 5 or fields[0] != b"P6" or fields[3] != b"255":
            raise Broken("expected a binary PPM, measured another format")
        self.path, self.reader = path, reader
        self.width, self.height = int(fields[1]), int(fields[2])
        self.pixels = data[len(data) - self.width * self.height * 3:]

    def rows(self, area):
        x, y, width, height = [int(value) for value in area] if area[0] else (0, 0, self.width, self.height)
        if x + width > self.width or y + height > self.height:
            raise Broken(f"expected an area inside the picture, measured {self.width}x{self.height}")
        for row in range(y, y + height):
            start = (row * self.width + x) * 3
            yield self.pixels[start:start + width * 3]

    def share(self, colour, area):
        wanted = int(colour, 16).to_bytes(3, "big")
        hits = total = 0
        for line in self.rows(area):
            hits += sum(line[index:index + 3] == wanted for index in range(0, len(line), 3))
            total += len(line) // 3
        return hits / total


def picture_size(picture, width, height):
    measured = f"{picture.width}x{picture.height}"
    return require(measured == f"{width}x{height}", f"{width}x{height}", measured)


def picture_mode(picture, mode, colours):
    frame = None
    for log in sorted(picture.path.parent.glob("*.log")):
        for line in log.read_text(errors="replace").splitlines():
            if line.startswith("Frame: "):
                frame = line
            elif line.startswith("Screenshot: ") and Path(line[12:]).name == picture.path.name:
                found = re.search(r"BIOS_mode=(\w+) colours=(\d+)", frame or "")
                measured = f"mode {found[1]} with {found[2]} colours" if found else "no mode"
                expected = f"mode {mode} with {colours} colours"
                return require(measured == expected, expected, measured)
    raise Broken("expected a video mode, measured no log entry of this picture")


def differs(picture, other, *area):
    before = Picture(picture.path.with_name(other), picture.reader)
    if (before.width, before.height) != (picture.width, picture.height):
        raise Broken(f"expected two pictures of one size, measured {before.width}x{before.height} and {picture.width}x{picture.height}")
    changed = any(old != new for old, new in zip(before.rows(area), picture.rows(area)))
    return require(changed, f"a difference from {other}", "a difference" if changed else "the same picture there")


def reads(picture, text, *area):
    screen = Path(f"{picture.path}.txt")
    seen = screen.read_text(errors="replace") if screen.is_file() else ""
    if not seen.strip():
        result = subprocess.run([picture.reader, str(picture.path), *[value for value in area if value]], capture_output=True, text=True)
        if result.returncode:
            raise Broken(f"expected readable text, measured {result.stderr.strip()}")
        seen = result.stdout
    seen = " ".join(seen.split())
    return require("".join(text.split()) in seen.replace(" ", ""), f'"{text}"', f'"{seen}"' if seen else "no text")


def covered(picture, bound, percent, colour, *area):
    share, wanted = 100 * picture.share(colour, area), float(percent)
    held = {"at least": share >= wanted, "at most": share <= wanted}.get(bound, near(share, wanted))
    return require(held, f"{bound + ' ' if bound else ''}{percent}% {colour}", f"{share:.1f}%")


class Text:
    def __init__(self, path):
        self.text = " ".join(path.read_bytes().decode("utf-8", "replace").split())


def says(text, wanted):
    return require(" ".join(wanted.split()) in text.text, f'"{wanted}"', f'"{text.text[:200]}"' if text.text else "no text")


class Raw:
    def __init__(self, path):
        self.path, self.data = path, path.read_bytes()


def packed(raw, other):
    picture = Picture(raw.path.with_name(other), None)
    pixels = picture.pixels
    expected = bytearray()
    for index in range(0, len(pixels), 3):
        value = (pixels[index] >> 3) << 11 | (pixels[index + 1] >> 2) << 5 | pixels[index + 2] >> 3
        expected += value.to_bytes(2, "little")
    where = next((index // 2 for index, pair in enumerate(zip(expected, raw.data)) if pair[0] != pair[1]), None)
    if len(expected) != len(raw.data):
        raise Broken(f"expected {len(expected)} bytes, measured {len(raw.data)}")
    return require(where is None, f"the pixels of {other}",
                   "the same pixels" if where is None else f"another pixel at {where % picture.width},{where // picture.width}")


SOUND = [
    (r"is (\d+) Hz (mono|stereo)", wave_format),
    (rf"lasts {NUMBER} s", lasts),
    (rf"is silent until {NUMBER} s", silent_until),
    (r"plays the same on both sides", same_sides),
    (rf"plays for {NUMBER} s from its first sound with no gap over {NUMBER} (ms|s)", plays),
    (rf"plays from {NUMBER} s to {NUMBER} s with no gap over {NUMBER} (ms|s)", plays_between),
    (rf"plays the tune ({NOTE}(?: {NOTE})*) in {NUMBER} s", tune),
    (rf"has no dropouts for {NUMBER} s from its first sound", unbroken),
    (r"does not clip", unclipped),
]
PICTURE = [
    (r"is (\d+)x(\d+)", picture_size),
    (r"is in mode (\w\w) with (\d+) colours", picture_mode),
    (rf"differs from (\S+\.ppm){AREA}", differs),
    (rf'reads "([^"]+)"{AREA}', reads),
    (rf"is (?:(at least|at most) )?{NUMBER}% ([0-9a-f]{{6}}){AREA}", covered),
]
TEXT = [
    (r'reads "([^"]+)"', says),
]
RAW = [
    (r"is (\S+\.ppm) in RGB565", packed),
]
KINDS = {".wav": (Sound, SOUND), ".ppm": (Picture, PICTURE), ".txt": (Text, TEXT), ".rgb565": (Raw, RAW)}


def kind(name):
    ending = Path(name).suffix
    if ending not in KINDS:
        sys.exit(f"FAIL {name} is no file this tool can check")
    return KINDS[ending]


def parse(path):
    claims = []
    for number, line in enumerate(path.read_text().splitlines(), 1):
        if not line.strip():
            continue
        line = line.strip()
        level = "warn " if line.startswith("warn ") else ""
        name, _, said = line.removeprefix("warn ").partition(" ")
        for pattern, check in kind(name)[1]:
            found = re.fullmatch(rf"{pattern}(?:: .+)?", said)
            if found:
                stems, _, ending = name.partition(".")
                for stem in stems.split(","):
                    claims.append((f"{stem}.{ending}", f"{level}{stem}.{ending} {said}", check, found.groups()))
                break
        else:
            sys.exit(f"FAIL {path.name}:{number} says nothing this tool can check: {line}")
    if not claims:
        sys.exit(f"FAIL {path.name} holds no claim")
    return claims


def judge(claims, folder, reader):
    loaded = {}
    for name, sentence, check, values in claims:
        try:
            path = folder / name
            if not path.is_file():
                raise Broken("expected the file, measured none")
            if name not in loaded:
                loaded[name] = Picture(path, reader) if name.endswith(".ppm") else kind(name)[0](path)
            yield True, sentence, check(loaded[name], *values)
        except (Broken, wave.Error, EOFError) as problem:
            yield False, sentence, str(problem)


def main():
    if len(sys.argv) != 4:
        sys.exit("Usage: claims.py CLAIMS FOLDER TEXT_READER")
    failed = warned = 0
    claims = parse(Path(sys.argv[1]))
    for held, sentence, measured in judge(claims, Path(sys.argv[2]), sys.argv[3]):
        warning = sentence.startswith("warn ")
        failed += not held and not warning
        warned += not held and warning
        print(f"{'PASS' if held else 'WARN' if warning else 'FAIL'} {sentence.removeprefix('warn ')}  ({measured})")
    print(f"{len(claims) - failed - warned} of {len(claims)} claims hold" + (f", {warned} warnings" if warned else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
