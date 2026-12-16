#!/usr/bin/env python3

import array
import sys
import tempfile
import unittest
import wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "native"))
import claims

RATE = 44100
NOTES = "C4 E4 G4 C5"
LEVEL = 3000
BLUE = bytes.fromhex("0000a8")
WHITE = bytes.fromhex("ffffff")


def song(names=NOTES, speed=1.0, seconds=0.5):
    samples = array.array("h", bytes(2 * RATE))
    for name in names.split():
        step = claims.pitch(name) * speed / RATE
        samples.extend(LEVEL if int(index * step * 2) % 2 == 0 else -LEVEL for index in range(round(seconds * RATE / speed)))
    return samples


class Case(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def judge(self, name, said):
        path = self.folder / "test.claims"
        path.write_text(f"{name} {said}\n")
        ((held, _, measured),) = claims.judge(claims.parse(path), self.folder, "/usr/bin/false")
        return held, measured

    def sound(self, samples, said, rate=RATE, channels=2):
        with wave.open(str(self.folder / "a.wav"), "wb") as wav:
            wav.setnchannels(channels)
            wav.setsampwidth(2)
            wav.setframerate(rate)
            wav.writeframes(array.array("h", (value for value in samples for _ in range(channels))).tobytes())
        return self.judge("a.wav", said)

    def picture(self, pixels, said, width=40, height=20):
        (self.folder / "a.ppm").write_bytes(b"P6\n%d %d\n255\n" % (width, height) + pixels)
        return self.judge("a.ppm", said)

    def holds(self, outcome):
        self.assertTrue(outcome[0], outcome[1])

    def fails(self, outcome, *words):
        self.assertFalse(outcome[0], outcome[1])
        for word in words:
            self.assertIn(word, outcome[1])


class SoundClaims(Case):
    TUNE = f"plays the tune {NOTES} in 2 s"
    PLAYS = "plays for 2 s from its first sound with no gap over 5 ms"
    WHOLE = "has no dropouts for 2 s from its first sound"

    def test_good_sound_holds(self):
        for said in (self.TUNE, self.PLAYS, self.WHOLE, "is 44100 Hz stereo", "lasts 3 s", "is silent until 1 s",
                     "plays the same on both sides", "does not clip"):
            self.holds(self.sound(song(), said))

    def test_later_start_holds(self):
        samples = array.array("h", bytes(6 * RATE)) + song()
        for said in (self.TUNE, self.PLAYS, self.WHOLE):
            self.holds(self.sound(samples, said))

    def test_three_percent_holds_and_eight_fails(self):
        self.holds(self.sound(song(speed=1.03), self.TUNE))
        self.fails(self.sound(song(speed=1.08), self.TUNE), "note 1 C4 262 Hz", "283 Hz")

    def test_fixed_times(self):
        self.holds(self.sound(song(), "plays from 1 s to 3 s with no gap over 5 ms"))
        self.fails(self.sound(song(), "plays from 0 s to 3 s with no gap over 5 ms"), "1000.00 ms at 0.000 s")
        self.fails(self.sound(song(), "plays from 1 s to 4 s with no gap over 5 ms"), "a recording of 3.00 s")

    def test_silence_fails(self):
        self.fails(self.sound(array.array("h", bytes(6 * RATE)), self.PLAYS), "silence throughout")

    def test_sound_that_stops_fails(self):
        samples = song()
        samples[2 * RATE:] = array.array("h", bytes(2 * RATE))
        self.fails(self.sound(samples, self.PLAYS), "1000.00 ms at 2.000 s")

    def test_stuck_level_fails(self):
        samples = song()
        samples[2 * RATE:] = array.array("h", [LEVEL] * RATE)
        self.fails(self.sound(samples, self.PLAYS), "longest gap 1000")

    def test_ten_missing_samples_fail(self):
        samples = song()
        samples[2 * RATE:2 * RATE + 10] = array.array("h", bytes(20))
        self.fails(self.sound(samples, self.WHOLE), "10 missing samples (0.23 ms) at 2.0000 s")

    def test_wrong_note_fails(self):
        self.fails(self.sound(song("C4 F4 G4 C5"), self.TUNE), "note 2 E4")

    def test_wrong_tempo_fails(self):
        self.fails(self.sound(song(seconds=0.6), self.TUNE), "the tune in 2 s")

    def test_wrong_format_fails(self):
        self.fails(self.sound(song(), "is 44100 Hz stereo", channels=1), "44100 Hz mono")
        self.fails(self.sound(song(), "is 44100 Hz stereo", rate=22050), "22050 Hz stereo")

    def test_clipping_fails(self):
        samples = song()
        samples[2 * RATE] = 32767
        self.fails(self.sound(samples, "does not clip"), "full scale at 2.0000 s")


class PictureClaims(Case):
    HALF = (BLUE * 20 + WHITE * 20) * 20

    def test_colours(self):
        self.holds(self.picture(self.HALF, "is 50% 0000a8"))
        self.holds(self.picture(self.HALF, "is 100% ffffff in 20,0 20x20"))
        self.fails(self.picture(self.HALF, "is at most 10% ffffff in 20,0 20x20"), "100.0%")
        self.fails(self.picture(bytes(40 * 20 * 3), "is at least 40% 0000a8"), "0.0%")

    def test_difference(self):
        self.picture(self.HALF, "is 40x20")
        (self.folder / "b.ppm").write_bytes((self.folder / "a.ppm").read_bytes())
        changed = bytearray(self.HALF)
        changed[:3] = WHITE
        self.holds(self.picture(bytes(changed), "differs from b.ppm in 0,0 4x4"))
        self.fails(self.picture(bytes(changed), "differs from b.ppm in 8,8 4x4"), "the same picture there")

    def test_size(self):
        self.holds(self.picture(self.HALF, "is 40x20"))
        self.fails(self.picture(self.HALF, "is 50% 0000a8 in 30,0 20x20"), "40x20")

    def test_mode_comes_from_the_entry_of_this_picture(self):
        (self.folder / "run.log").write_text("Frame: BIOS_mode=04 colours=4 palette=0\nScreenshot: /x/a.ppm\n"
                                             "Frame: BIOS_mode=03 colours=2 palette=0\nScreenshot: /x/b.ppm\n")
        self.holds(self.picture(self.HALF, "is in mode 04 with 4 colours"))
        self.fails(self.picture(self.HALF, "is in mode 03 with 2 colours"), "mode 04 with 4 colours")


class Warnings(Case):
    def test_a_warning_never_fails(self):
        import contextlib
        import io
        from unittest import mock
        (self.folder / "a.txt").write_text("one")
        for lines, code, said in (('warn a.txt reads "two"', 0, "WARN a.txt"), ('a.txt reads "two"', 1, "FAIL a.txt")):
            (self.folder / "x.claims").write_text(lines + "\n")
            out = io.StringIO()
            with mock.patch.object(sys, "argv", ["claims.py", str(self.folder / "x.claims"), str(self.folder), "none"]), contextlib.redirect_stdout(out):
                self.assertEqual(claims.main(), code)
            self.assertIn(said, out.getvalue())


class OtherFiles(Case):
    def test_text(self):
        (self.folder / "a.txt").write_text("one\n  two\n")
        self.holds(self.judge("a.txt", 'reads "one two"'))
        self.fails(self.judge("a.txt", 'reads "three"'), "one two")

    def test_packed_pixels(self):
        self.picture(WHITE * 4, "is 2x2", 2, 2)
        (self.folder / "a.ppm.rgb565").write_bytes(b"\xff" * 8)
        self.holds(self.judge("a.ppm.rgb565", "is a.ppm in RGB565"))
        (self.folder / "a.ppm.rgb565").write_bytes(b"\xff" * 6 + b"\xfe\xff")
        self.fails(self.judge("a.ppm.rgb565", "is a.ppm in RGB565"), "another pixel at 1,1")


class Sentences(Case):
    def test_reason_and_quoted_colon(self):
        (self.folder / "a.ppm.txt").write_text("pushes: 0028\n")
        self.holds(self.picture(PictureClaims.HALF, 'reads "pushes:0028": the first crate'))
        self.fails(self.picture(PictureClaims.HALF, 'reads "pushes:0029": the first crate'), "pushes: 0028")

    def test_missing_file_fails(self):
        self.fails(self.judge("gone.wav", "does not clip"), "measured none")

    def test_unknown_sentence_stops(self):
        with self.assertRaises(SystemExit):
            self.judge("a.wav", "sounds nice")


if __name__ == "__main__":
    unittest.main()
