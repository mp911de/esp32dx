import hashlib
import re
import runpy
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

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
    def test_file_backed_mz_members(self):
        embedded = runpy.run_path(str(ROOT / "x86bart/tools/mz_members.py"))["members"]
        member = bytearray(36)
        member[:2] = b"MZ"
        struct.pack_into("<4H", member, 2, 36, 1, 1, 2)
        struct.pack_into("<H", member, 24, 28)
        struct.pack_into("<H", member, 28, 1)
        member[32:] = bytes.fromhex("b80000cb")
        outside = bytearray(member)
        struct.pack_into("<H", outside, 28, 4)
        data = bytes(member + outside + member)
        self.assertEqual(
            list(embedded(data)),
            [
                {
                    "offset": 72,
                    "bytes": 36,
                    "sha256": hashlib.sha256(member).hexdigest(),
                    "cs": 0,
                    "ip": 0,
                    "relocations": 1,
                }
            ],
        )

    def test_win16_instruction_uses_allocated_tail(self):
        with patch.object(sys, "path", [str(ROOT / "x86bart/tools"), *sys.path]):
            from win16full import decode, emit

        image = bytes.fromhex("90 ca 02")
        sites = decode(image, set(), {0}, allocation=16)
        self.assertEqual(
            sites, {0: (b"\x90", "nop", ""), 1: (b"\xca\x02\0", "retf", "word 0x2")}
        )
        self.assertEqual(emit(sites, set(), set())[1], [0, 1])

    def test_win16_address_override(self):
        tools = ROOT / "x86bart/tools"
        with patch.object(sys, "path", [str(tools), *sys.path]):
            from ne_roots import Disassembly
            from win16full import emit

        image = bytes.fromhex("678b0424 678b140d00000100")
        generated, sites = emit(Disassembly(image), set(), set())
        self.assertEqual(sites, [0, 4])
        driver = """
static int read_operand(NeFrame *s,N32 seg,N32 addr,N32 width,N32 *out) {
    if(width != 2 || (s->ip == 0 ? seg != 2 || addr != 0x10021
                                   : seg != 3 || addr != 0x20042)) return 0;
    *out = 391;
    return 1;
}
static int charge(NeFrame *s,N32 kind,N32 ea,N32 op) {
    return kind == 6;
}
int main(void) {
    unsigned char bytes[] = {0x67,0x8b,4,0x24,0x67,0x8b,0x14,0x0d,0,0,1,0};
    NeFrame s = {.r = {[1] = 0x10042, [4] = 0x10021}, .read = read_operand, .transfer = charge};
    if(ne_native(&s,bytes,4) != 1 || s.r[0] != 391 || s.ip != 4) return 1;
    return ne_native(&s,bytes+4,8) != 1 || s.r[2] != 391 || s.ip != 12;
}
"""
        with tempfile.TemporaryDirectory() as work:
            program = Path(work) / "address"
            subprocess.run(
                ["cc", "-x", "c", "-I", ROOT / "x86bart/modules", "-", "-o", program],
                input=generated + driver,
                text=True,
                check=True,
            )
            subprocess.run([program], check=True)

    def test_win16_float_emulator_calls(self):
        tools = ROOT / "x86bart/tools"
        with patch.object(sys, "path", [str(tools), *sys.path]):
            producer = runpy.run_path(str(tools / "win16full.py"))
        body = bytes.fromhex("9b dd 07 90 9b cb")
        ne = 64
        data = bytearray(256)
        data[:2] = b"MZ"
        struct.pack_into("<I", data, 60, ne)
        data[ne : ne + 2] = b"NE"
        struct.pack_into("<H", data, ne + 28, 1)
        struct.pack_into("<H", data, ne + 34, 64)
        struct.pack_into("<H", data, ne + 50, 4)
        struct.pack_into("<4H", data, ne + 64, 16, len(body), 0x100, len(body))
        data += body + struct.pack("<H", 2)
        for offset, subtype in ((0, 5), (3, 6)):
            data += struct.pack("<BB3H", 5, 7, offset, subtype, 0)
        os_fixups, words = {}, set()
        image, fixed = producer["code_segment"](
            data, 1, os_fixups=os_fixups, word_operands=words
        )
        sites = producer["decode"](image, fixed, {0}, os_fixups)
        self.assertEqual(os_fixups, {0: 5, 3: 6})
        self.assertEqual(words, set())
        self.assertEqual(sites[0], (bytes.fromhex("cd 39 07"), "fpint", "57"))
        self.assertEqual(sites[3], (bytes.fromhex("cd 3d"), "fpint", "61"))
        self.assertEqual(sites[5][1], "retf")
        self.assertEqual(producer["emit"](sites, fixed, words)[1], [0, 3, 5])

    def test_ne_conditional_loop_and_interrupt_return(self):
        with patch.object(sys, "path", [str(ROOT / "x86bart/tools"), *sys.path]):
            from win16full import decode

        for opcode in (0xE0, 0xE1):
            image = bytes([opcode, 4, 0xCF, 0x90, 0x90, 0x90, 0x40, 0xCB])
            sites = decode(image, set(), {0})
            self.assertEqual(sorted(sites), [0, 2, 6, 7])
            self.assertEqual(sites[6][1:], ("inc", "ax"))

    def test_ne_bounded_switch(self):
        with patch.object(sys, "path", [str(ROOT / "x86bart/tools"), *sys.path]):
            from win16full import decode, emit

        image = bytes.fromhex("3d0100 770e d1e0 93 2effa70d00 1100 1200 cb cb cb")
        sites = decode(image, set(), {0})
        self.assertEqual(set(sites), {0, 3, 5, 7, 8, 17, 18, 19})
        self.assertIn(8, emit(sites, set(), set(), frame=3)[1])
        self.assertEqual(set(decode(image, {13}, {0})), {0, 3, 5, 7, 8, 19})

    def test_ne_internal_far_call(self):
        with patch.object(sys, "path", [str(ROOT / "x86bart/tools"), *sys.path]):
            from ne_roots import discover
        data = bytearray(256)
        data[:2] = b"MZ"
        struct.pack_into("<I", data, 60, 64)
        data[64:66] = b"NE"
        struct.pack_into("<HH", data, 64 + 20, 0, 1)
        struct.pack_into("<H", data, 64 + 28, 2)
        struct.pack_into("<H", data, 64 + 34, 64)
        struct.pack_into("<4H", data, 128, 160, 6, 0x100, 6)
        struct.pack_into("<4H", data, 136, 192, 3, 0, 3)
        data[160:166] = bytes.fromhex("9a ff ff 00 00 cb")
        struct.pack_into("<HBBHHH", data, 166, 1, 3, 0, 1, 2, 2)
        data[192:195] = bytes.fromhex("eb fe cb")
        self.assertEqual(discover(data), {1: {0}, 2: {2}})

    def test_ne_overlapping_and_long_instructions(self):
        with patch.object(sys, "path", [str(ROOT / "x86bart/tools"), *sys.path]):
            from win16full import decode
        image = bytes.fromhex("6667c78078563412efcdab89c3")
        decoded = decode(image, set(), {0, 3})
        self.assertEqual(decoded[0][0], image[:12])
        self.assertEqual(decoded[3][0], image[3:7])
        self.assertEqual(decoded[12][0], image[12:])

    def test_exepack_runs_and_fixups(self):
        unpack = runpy.run_path(str(ROOT / "x86bart/tools/exepack.py"))["unpack"]
        prefix = b"abc"
        stream = prefix + b"X\x1a\x00\xb1yz!\x03\x00\xb2"
        stub = bytearray(0x100 + 34)
        struct.pack_into("<7H", stub, 0, 0, 0, 0, len(stub), 0x100, 2, 2)
        stub[14:20] = b"RB\x8b\xe8\x8c\xc0"
        stub[0xA1:0xA6] = b"\xbe\x00\x01\x0e\x1f"
        struct.pack_into("<HH", stub, 0x100, 1, 7)
        packed = stream.ljust(16, b"\xff") + stub
        image, cs, ip, relocations = unpack(packed, 1, 16)
        self.assertEqual(image, prefix + b"X" * 26 + b"yz!")
        self.assertEqual((cs, ip, relocations), (0, 0, [7]))

    def test_wrapped_mz_entry(self):
        tools = ROOT / "x86bart/tools"
        with patch.object(sys, "path", [str(tools), *sys.path]):
            producer = runpy.run_path(str(tools / "translate-mov.py"))
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "entry.exe"
            data = bytearray(35)
            struct.pack_into("<5H", data, 0, 0x5A4D, len(data), 1, 0, 2)
            struct.pack_into("<HH", data, 20, 0x100, 0xFFF0)
            data[32:] = bytes.fromhex("b87306")
            path.write_bytes(data)
            image, lo, (cs, ip), _ = producer["load_image"](path, path.parent)
            self.assertEqual((cs, ip), (producer["BASE"] - 16, 0x100))
            self.assertEqual(cs * 16 + ip, lo)
            self.assertEqual(image, data[32:])

    def test_primary_mz_overlay(self):
        tools = ROOT / "x86bart/tools"
        with patch.object(sys, "path", [str(tools), *sys.path]):
            load = runpy.run_path(str(tools / "translate-mov.py"))["load_image"]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "primary.exe"
            data = bytearray(80)
            struct.pack_into("<5H", data, 0, 0x5A4D, 80, 1, 0, 4)
            data[64:] = bytes(range(16))
            path.write_bytes(data + b"overlay")
            self.assertEqual(load(path, path.parent)[0], bytes(range(16)))
            struct.pack_into("<I", data, 60, 80)
            for magic in (b"NE", b"LE", b"W3"):
                path.write_bytes(data + magic)
                with self.assertRaisesRegex(ValueError, "extended executable"):
                    load(path, path.parent)

    def test_short_final_page(self):
        tools = ROOT / "x86bart/tools"
        with patch.object(sys, "path", [str(tools), *sys.path]):
            load = runpy.run_path(str(tools / "translate-mov.py"))["load_image"]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "short.exe"
            data = bytearray(48)
            struct.pack_into("<5H", data, 0, 0x5A4D, 64, 1, 0, 2)
            data[32:] = bytes(range(16))
            path.write_bytes(data)
            with self.assertRaisesRegex(ValueError, "image extent"):
                load(path, path.parent)
            self.assertEqual(
                load(path, path.parent, short_final_page=True)[0], data[32:]
            )
            struct.pack_into("<H", data, 20, 16)
            path.write_bytes(data)
            with self.assertRaisesRegex(ValueError, "entry or image"):
                load(path, path.parent, short_final_page=True)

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
