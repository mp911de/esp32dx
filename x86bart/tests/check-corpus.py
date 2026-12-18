import hashlib
import re
import runpy
import struct
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
MEDIA = ROOT / "software/.bart-corpus-v1"
NATIVE = ROOT / "firmware/native"
Fat = runpy.run_path(str(NATIVE / "net-fat.py"))["Fat"]


def table(section):
    contents = (HERE / "corpus.md").read_text().split(f"## {section}\n", 1)[1]
    lines = contents.split("\n## ", 1)[0].splitlines()
    rows = {}
    for line in [row for row in lines if row.startswith("|")][2:]:
        key, value, check = [cell.strip() for cell in line.strip("|").split("|")]
        if key in rows or not all((key, value, check)):
            raise ValueError(f"{section}: duplicate or empty row {key}")
        rows[key] = (value, check)
    return rows


def check_mz(data):
    if len(data) < 28 or data[:2] != b"MZ":
        raise ValueError("invalid MZ header")
    last, pages, count, paragraphs = struct.unpack_from("<4H", data, 2)
    size = 512 * pages - ((512 - last) % 512)
    header = 16 * paragraphs
    if not pages or last > 511 or not 28 <= header <= size <= len(data):
        raise ValueError("invalid MZ extent")
    offset = struct.unpack_from("<H", data, 24)[0]
    if count and (offset < 28 or offset + 4 * count > header):
        raise ValueError("truncated MZ relocation table")


class Corpus(unittest.TestCase):
    def test_manifest(self):
        programs = table("Development executables")
        self.assertEqual(programs.keys(), table("Runs and observable results").keys())
        scenarios = {
            name.removeprefix("test_")
            for name in dir(Scenarios)
            if name.startswith("test_")
        }
        self.assertEqual({Path(name).stem for name in programs}, scenarios)
        self.assertEqual(len(programs), len(scenarios))
        media = table("Local input media")
        self.assertEqual(
            set(media),
            {
                "plain.img",
                "emm.img",
                "perf.img",
                "wolf-fd.img",
                "bios.bin",
                "vgabios.bin",
            },
        )
        for name, (_, pin) in media.items():
            with (MEDIA / name).open("rb") as f:
                self.assertEqual(
                    hashlib.sha256(f.read()).hexdigest(), pin.strip("`"), name
                )
        for name, (source, pin) in programs.items():
            location = source.split("`")[1]
            if ":/" in location:
                image, member = location.split(":/")
                self.assertIn(image, media)
                data = Fat((MEDIA / image).read_bytes()).read(member)
            else:
                data = ((ROOT if "/" in location else MEDIA) / location).read_bytes()
            self.assertEqual(hashlib.sha256(data).hexdigest(), pin.strip("`"), name)
            if name == "SORT.EXE":
                self.assertEqual(len(data), 7018)
                self.assertEqual(struct.unpack_from("<HH", data, 2), (375, 14))
                with self.assertRaisesRegex(ValueError, "invalid MZ extent"):
                    check_mz(data)
            elif name.endswith(".EXE"):
                check_mz(data)

    def test_malformed_mz(self):
        valid = bytearray(48)
        struct.pack_into("<5H", valid, 0, 0x5A4D, 48, 1, 1, 2)
        struct.pack_into("<H", valid, 24, 28)
        check_mz(valid)
        with self.assertRaisesRegex(ValueError, "invalid MZ header"):
            check_mz(valid[:27])
        invalid = valid.copy()
        invalid[0:2] = b"XX"
        with self.assertRaisesRegex(ValueError, "invalid MZ header"):
            check_mz(invalid)
        invalid = valid.copy()
        struct.pack_into("<H", invalid, 4, 0)
        with self.assertRaisesRegex(ValueError, "invalid MZ extent"):
            check_mz(invalid)
        struct.pack_into("<H", valid, 6, 2)
        with self.assertRaisesRegex(ValueError, "truncated MZ relocation table"):
            check_mz(valid)


class Scenarios(unittest.TestCase):
    def controls(self, accepts, good, *bad):
        self.assertTrue(accepts(good))
        for index, observed in enumerate(bad):
            with self.subTest(wrong_result=index):
                self.assertFalse(accepts(observed))

    def test_MARK(self):
        writes = [(0x8910, 2), (0x8910, 17)]
        self.controls(
            lambda events: events == writes, writes.copy(), writes[::-1], writes * 2
        )

    def test_MORE(self):
        expected = [b"\r\nBETA\r\nALPHA\r\n", b"\r\nALPHA\r\n"]
        self.controls(
            lambda runs: runs == expected,
            expected.copy(),
            [b"BETA\r\nALPHA\r\n", b"\r\nALPHA\r\n"],
            [b"\r\nBETA\r\n", b"\r\nALPHA\r\n"],
        )

    def test_FIND(self):
        def accepts(runs):
            return [(status, out.splitlines()) for status, out in runs] == [
                (0, [b"BETA"]),
                (1, []),
            ]

        self.controls(
            accepts,
            [(0, b"BETA\r\n"), (1, b"")],
            [(0, b"BETA\r\n"), (0, b"")],
            [(0, b"ALPHA\r\n"), (1, b"")],
        )

    def test_SORT(self):
        def accepts(runs):
            return [out.splitlines() for out in runs] == [
                [b"ALPHA", b"BETA"],
                [b"ALPHA"],
            ]

        self.controls(
            accepts,
            [b"ALPHA\r\nBETA\r\n", b"ALPHA\r\n"],
            [b"BETA\r\nALPHA\r\n", b"ALPHA\r\n"],
        )

    def test_XCOPY(self):
        source = bytes(i % 251 for i in range(65537))
        self.controls(
            lambda files: files == {"DATA.BIN": source},
            {"DATA.BIN": source},
            {"DATA.BIN": source[:-1]},
            {"DATA.BIN": source[:-1] + b"\xff"},
        )

    def test_CAT(self):
        claims = runpy.run_path(str(NATIVE / "claims.py"))
        (claim,) = [
            (check, args)
            for name, _, check, args in claims["parse"](NATIVE / "alleycat.claims")
            if name == "jump.ppm" and args[:2] == ("at least", "22")
        ]
        check, args = claim
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "jump.ppm"
            pixels = bytearray(b"\xff" * (640 * 480 * 3))
            for y in range(336, 368):
                start = (640 * y + 146) * 3
                pixels[start : start + 120] = bytes(120)

            def capture():
                path.write_bytes(b"P6\n640 480\n255\n" + pixels)
                return claims["Picture"](path, None)

            check(capture(), *args)
            pixels[:] = b"\xff" * len(pixels)
            with self.assertRaises(claims["Broken"]):
                check(capture(), *args)

    def test_TOPBENCH(self):
        def accepts(screen):
            heading, _, times = screen.partition("\n")
            return bool(
                re.fullmatch(
                    r"\s*SCORE:\s*[1-9]\d*\s+MemTest:\s+MemEA:\s+Opcodes:\s+VidMem:\s+3DGames:\s+Total:\s*",
                    heading,
                )
                and re.fullmatch(r"(?:\s*\d+ µsec){6}\s*", times)
            )

        row = " SCORE: 63    MemTest:   MemEA:     Opcodes:   VidMem:    3DGames:   Total:\n"
        times = "220 µsec 127 µsec 272 µsec 236 µsec 118 µsec 973 µsec"
        self.controls(
            accepts, row + times, row + times.split(" ", 2)[2], "║" + row + times
        )

    def test_WOLF3D(self):
        def accepts(observed):
            level, start, turning, released, idle = observed
            return level == 1 and turning < start and released == idle

        self.controls(
            accepts, (1, 90, 75, 74, 74), (1, 90, 90, 90, 90), (1, 90, 75, 74, 73)
        )

    def test_PFTEST(self):
        words = tuple(range(16)) + (0x55,)
        records = [tuple(range(8)), tuple(range(8, 16))]

        def accepts(capture):
            result, count, log = capture
            return (
                struct.unpack("<17H", result) == words
                and count == len(records)
                and list(struct.iter_unpack("<8I", log)) == records
            )

        raw = struct.pack("<17H", *words)
        first, second = [struct.pack("<8I", *r) for r in records]
        self.controls(
            accepts,
            (raw, 2, first + second),
            (raw[:-2] + b"\x11\x00", 2, first + second),
            (raw, 2, second + first),
        )


if __name__ == "__main__":
    unittest.main(verbosity=2)
