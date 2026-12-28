import binascii
import os
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

FIRMWARE = Path(__file__).resolve().parents[2]
TOOL = FIRMWARE / "tools/nvs-dump.py"
KEYS = FIRMWARE / "components/nvs_seed"
IDF = Path(os.environ["IDF_PATH"])
SEED = bytes(range(32))
MAC = "aa:bb:cc:dd:ee:ff"
NETWORK = "SYNTH-NETWORK-0451"
PASSWORD = "synth-passphrase-7731"


def run(*command, cwd=None):
    return subprocess.run([str(part) for part in command], cwd=cwd, capture_output=True, text=True)


class NvsSeed(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.work = Path(cls.folder.name)
        cls.keys = cls.work / "nvs-keys-test"
        built = run("cc", "-Wall", "-Wextra", "-Werror", "-I", KEYS, "-o", cls.keys, Path(__file__).with_name("nvs-keys-test.c"), KEYS / "nvs-keys.c")
        assert built.returncode == 0, built.stderr
        derived = run(cls.keys, SEED.hex(), MAC.replace(":", ""))
        assert derived.returncode == 0, derived.stderr
        cls.derived = bytes.fromhex(derived.stdout.strip())
        (cls.work / "needles").write_text(f"{NETWORK}\n{PASSWORD}\n")
        (cls.work / "seed.csv").write_text(f"key,type,encoding,value\nseed,namespace,,\nseed,data,hex2bin,{SEED.hex()}\n")
        station = NETWORK.encode().ljust(32, b"\0") + PASSWORD.encode().ljust(64, b"\0")
        (cls.work / "nvs.csv").write_text(f"key,type,encoding,value\nwifi,namespace,,\nstation,data,hex2bin,{station.hex()}\n")
        checksum = binascii.crc32(cls.derived, 0xFFFFFFFF)
        (cls.work / "keys.bin").write_bytes((cls.derived + struct.pack("<I", checksum)).ljust(4096, b"\xff"))
        generator = (sys.executable, "-m", "esp_idf_nvs_partition_gen")
        for made in (
            run(*generator, "generate", "seed.csv", "seed.bin", "0x3000", cwd=cls.work),
            run(*generator, "generate", "nvs.csv", "plain.bin", "0x6000", cwd=cls.work),
            run(*generator, "encrypt", "nvs.csv", "encrypted.bin", "0x6000", "--inputkey", "keys.bin", cwd=cls.work),
            run(sys.executable, IDF / "components/partition_table/gen_esp32part.py", "--flash-size", "16MB", FIRMWARE / "partitions.csv", cls.work / "table.bin"),
        ):
            assert made.returncode == 0, made.stdout + made.stderr
        cls.table = (cls.work / "table.bin").read_bytes()

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def dump(self, nvs, seed=SEED):
        image = bytearray(b"\xff" * 0x1000000)
        image[0x8000 : 0x8000 + len(self.table)] = self.table
        image[0x9000:0xF000] = (self.work / nvs).read_bytes()
        stored = bytearray((self.work / "seed.bin").read_bytes())
        at = stored.index(SEED)
        stored[at : at + 32] = seed
        image[0xF7D000:0xF80000] = stored
        path = self.work / "dump.bin"
        path.write_bytes(image)
        return path

    def tool(self, dump, *arguments):
        return run(sys.executable, TOOL, dump, "--needles", self.work / "needles", *arguments)

    def test_rfc_5869(self):
        result = run(self.keys)
        self.assertEqual((result.returncode, result.stdout), (0, "RFC 5869 test cases 1 to 3 match\n"))

    def test_firmware_and_tool_derive_the_same_keys(self):
        derived = run(sys.executable, "-c", f"import runpy; print(runpy.run_path({str(TOOL)!r})['derive'](bytes.fromhex({SEED.hex()!r}), bytes.fromhex('aabbccddeeff')).hex())")
        self.assertEqual(derived.stdout.strip(), self.derived.hex())
        self.assertEqual(len(self.derived), 64)

    def test_seed_partition_keeps_the_other_partitions_in_place(self):
        listed = run(sys.executable, IDF / "components/partition_table/gen_esp32part.py", self.work / "table.bin").stdout
        for line in (
            "nvs,data,nvs,0x9000,24K,",
            "factory,app,factory,0x90000,15284K,",
            "seed,data,nvs,0xf7d000,12K,",
            "coredump,data,coredump,0xf80000,512K,",
        ):
            self.assertIn(line, listed)

    def test_plain_dump_shows_the_credentials(self):
        result = self.tool(self.dump("plain.bin"))
        self.assertEqual(result.returncode, 1, result.stdout)
        self.assertEqual(result.stdout.count("partition nvs in wifi/station"), 2)
        self.assertNotIn(NETWORK, result.stdout)
        self.assertNotIn(PASSWORD, result.stdout)

    def test_encrypted_dump_shows_none(self):
        result = self.tool(self.dump("encrypted.bin"))
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertEqual(result.stdout.count(": absent"), 2)

    def test_seed_and_mac_decrypt_the_dump(self):
        result = self.tool(self.dump("encrypted.bin"), "--mac", MAC, "--keys")
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertIn(" 0 without", result.stdout)
        self.assertIn("wifi/station", result.stdout)
        self.assertEqual(result.stdout.count("partition nvs in wifi/station"), 2)

    def test_changed_seed_does_not_decrypt(self):
        changed = bytes([SEED[0] ^ 1]) + SEED[1:]
        result = self.tool(self.dump("encrypted.bin", changed), "--mac", MAC)
        self.assertEqual(result.returncode, 2, result.stdout)
        self.assertIn(" 0 entries with a valid checksum", result.stdout)

    def test_other_mac_does_not_decrypt(self):
        result = self.tool(self.dump("encrypted.bin"), "--mac", "aa:bb:cc:dd:ee:fe")
        self.assertEqual(result.returncode, 2, result.stdout)


if __name__ == "__main__":
    unittest.main()
