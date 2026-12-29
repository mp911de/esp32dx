import hashlib
import io
import os
import resource
import runpy
import signal
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
MEDIA = ROOT / "software/.bart-corpus-v1"
Fat = runpy.run_path(str(HERE.parent / "emulator/arm64/fat_disk_image.py"))["Fat"]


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
        embedded = runpy.run_path(str(ROOT / "x86bart/tests/frinc.py"))["members"]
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

    def test_exepack_runs_and_fixups(self):
        load = runpy.run_path(str(ROOT / "x86bart/tests/frinc.py"))["load"]
        prefix = b"abc"
        stream = prefix + b"X\x1a\x00\xb1yz!\x03\x00\xb2"
        stub = bytearray(0x100 + 34)
        struct.pack_into("<7H", stub, 0, 0, 0, 0, len(stub), 0x100, 2, 2)
        stub[14:20] = b"RB\x8b\xe8\x8c\xc0"
        stub[0xA1:0xA6] = b"\xbe\x00\x01\x0e\x1f"
        struct.pack_into("<HH", stub, 0x100, 1, 7)
        packed = stream.ljust(16, b"\xff") + stub
        data = bytearray(32) + packed
        struct.pack_into("<5H", data, 0, 0x5A4D, len(data) % 512, len(data) // 512 + 1, 0, 2)
        struct.pack_into("<HH", data, 20, 16, 1)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "packed.exe"
            path.write_bytes(data)
            image, lo, entry, relocations = load(path, path.parent)
        expected = bytearray(prefix + b"X" * 26 + b"yz!")
        struct.pack_into("<H", expected, 7, struct.unpack_from("<H", expected, 7)[0] + 0x2000)
        self.assertEqual(image, expected)
        self.assertEqual((lo, entry, relocations), (0x20000, (0x2000, 0), [7]))

    def test_driver_requires_full_chain_terminator(self):
        frinc = Path(os.environ["FRINC"])
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "bad.sys"
            path.write_bytes(bytes.fromhex("ffff0000 0000 1200 1800") + bytes(22))
            for command in ([frinc, "driver", path], [frinc.parent / "cle/clets", path, "-o", "-"]):
                with self.subTest(tool=command[0].name):
                    result = subprocess.run(command, capture_output=True)
                    self.assertEqual((result.returncode, result.stdout), (1, b""), result.stderr)

    def test_clets_format_overrides_name_and_content(self):
        clets = Path(os.environ["FRINC"]).parent / "cle/clets"
        com = b"\xb4\x4c\xcd\x21"
        mz = bytearray(48)
        struct.pack_into("<5H", mz, 0, 0x5A4D, 48, 1, 0, 2)
        mz = bytes(mz)

        def run(source, *options, stdin=None):
            done = subprocess.run([clets, source, "-o", "-", *options], input=stdin, capture_output=True)
            return done.returncode, done.stdout

        def flat(data):
            body = struct.pack("<4I", 0x100, len(data), 0, 1) + data + struct.pack("<HHI", 0x100, 0, zlib.crc32(data))
            return 0, body + struct.pack("<I", zlib.crc32(body))

        with tempfile.TemporaryDirectory() as tmp:
            for name, data in (("a.com", com), ("a.exe", com), ("m.exe", mz), ("m.com", mz), ("n.com", com)):
                (Path(tmp) / name).write_bytes(data)
            t = Path(tmp)
            self.assertEqual(run(t / "a.com"), flat(com))
            self.assertEqual(run("-", "--format", "com", stdin=com), flat(com))
            self.assertEqual(run(t / "a.exe", "--format", "com"), flat(com))
            self.assertEqual(run(t / "m.exe", "--format", "com"), flat(mz))
            self.assertEqual(run("-", "--format", "com", stdin=mz), flat(mz))
            parsed = run(t / "m.exe")
            self.assertEqual(parsed[0], 0)
            self.assertNotEqual(parsed, flat(mz))
            self.assertEqual(run(t / "m.com", "--format", "exe"), parsed)
            self.assertEqual(run("-", "--format", "exe", stdin=mz), parsed)
            self.assertEqual(run(t / "n.com", "--format", "exe"), (1, b""))
            self.assertEqual(run("-", stdin=com), (1, b""))
            self.assertEqual(run("-", "--format", "com", stdin=b""), (1, b""))
            self.assertEqual(run("-", "--format", "com", stdin=bytes(0xFF01)), (1, b""))
            self.assertEqual(run(t / "a.com", "--format", "bin"), (1, b""))

    def test_clets_entries_of_drivers_and_roms(self):
        clets = Path(os.environ["FRINC"]).parent / "cle/clets"

        def entries(data, *options):
            done = subprocess.run([clets, "-", "-o", "-", *options], input=data, capture_output=True)
            if done.returncode:
                return None
            size, fixups, count = struct.unpack_from("<3I", done.stdout, 4)
            at = 16 + size + 4 * fixups
            return [offset for offset, _ in struct.iter_unpack("<2H", done.stdout[at:at + 4 * count])]

        chain = struct.pack("<2H3H", 18, 0, 0, 40, 41) + bytes(8) + struct.pack("<2H3H", 0xFFFF, 0, 0, 42, 43) + bytes(8) + b"\xcb" * 12
        header = struct.pack("<14H", 0x5A4D, 32 + len(chain), 1, 0, 2, 0, 0xFFFF, 0, 0, 0, 40, 0, 0, 0) + bytes(4)
        self.assertEqual(entries(header + chain, "--format", "exe"), [40, 41, 42, 43])
        option = b"\x55\xaa\x02\xcb".ljust(1024, b"\0")
        self.assertEqual(entries(option, "--format", "rom"), [3])
        system = bytearray(0x20000)
        system[-16] = 0xEA
        found = entries(bytes(system), "--format", "rom")
        self.assertIn(0xFFF0, found)
        self.assertIn(0xF065, found)
        self.assertIsNone(entries(bytes(0x20000), "--format", "rom"))

    def test_failed_clets_publish(self):
        clets = Path(os.environ["FRINC"]).parent / "cle/clets"

        def limit_output():
            signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
            resource.setrlimit(resource.RLIMIT_FSIZE, (8, 8))

        with tempfile.TemporaryDirectory() as tmp:
            output = Path(tmp) / "program.cle"
            command = [clets, "-", "--format", "com", "-o", output]
            invalid = subprocess.run(command, input=b"", capture_output=True)
            self.assertEqual(invalid.returncode, 1)
            self.assertFalse(output.exists())
            output.write_bytes(b"previous")
            failed = subprocess.run(command, input=b"\xc3", capture_output=True, preexec_fn=limit_output)
            self.assertEqual(failed.returncode, 1, failed.stderr)
            self.assertIn(b"cannot write", failed.stderr)
            self.assertEqual(output.read_bytes(), b"previous")

    def test_rejected_mz_keeps_notes(self):
        load = runpy.run_path(str(ROOT / "x86bart/tests/frinc.py"))["load"]
        note = "MZ final page short by 432 bytes, translating through EOF\n"
        for ip, options, message in (
            (0, {"dos_primary": True}, "expected an MZ DOS primary with an NE, LE or W3 header"),
            (0x200, {}, "entry or image outside supported conventional memory"),
        ):
            data = bytearray(80)
            struct.pack_into("<5H", data, 0, 0x5A4D, 0, 1, 0, 2)
            struct.pack_into("<H", data, 20, ip)
            with tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / "short.exe"
                path.write_bytes(data)
                with patch("sys.stderr", new_callable=io.StringIO) as notes:
                    with self.assertRaisesRegex(ValueError, message):
                        load(path, path.parent, short_final_page=True, **options)
            self.assertEqual(notes.getvalue(), note)

    def test_uppercase_com(self):
        load = runpy.run_path(str(ROOT / "x86bart/tests/frinc.py"))["load"]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "DEMO.COM"
            path.write_bytes(b"\xc3")
            self.assertEqual(load(path, path.parent), (b"\xc3", 0x20100, (0x2000, 0x100), []))

    def test_wrapped_mz_entry(self):
        load = runpy.run_path(str(ROOT / "x86bart/tests/frinc.py"))["load"]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "entry.exe"
            data = bytearray(35)
            struct.pack_into("<5H", data, 0, 0x5A4D, len(data), 1, 0, 2)
            struct.pack_into("<HH", data, 20, 0x100, 0xFFF0)
            data[32:] = bytes.fromhex("b87306")
            path.write_bytes(data)
            image, lo, (cs, ip), _ = load(path, path.parent)
            self.assertEqual((cs, ip), (0x2000 - 16, 0x100))
            self.assertEqual(cs * 16 + ip, lo)
            self.assertEqual(image, data[32:])

    def test_primary_mz_overlay(self):
        load = runpy.run_path(str(ROOT / "x86bart/tests/frinc.py"))["load"]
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
        load = runpy.run_path(str(ROOT / "x86bart/tests/frinc.py"))["load"]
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

    @unittest.skipIf("--focused" in sys.argv, "private media checked in the full suite")
    def test_manifest(self):
        programs = table("Development executables")
        self.assertEqual(programs.keys(), table("Runs and observable results").keys())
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
                data = dict(Fat((MEDIA / image).read_bytes()).files())[member]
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


if __name__ == "__main__":
    unittest.main(argv=[arg for arg in sys.argv if arg != "--focused"], verbosity=2)
