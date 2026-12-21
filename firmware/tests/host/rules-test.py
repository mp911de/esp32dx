#!/usr/bin/env python3

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


class Hashes(unittest.TestCase):
    def check(self, files, expected):
        with tempfile.TemporaryDirectory() as folder:
            firmware = Path(folder) / "firmware"
            firmware.mkdir()
            for name, text in files.items():
                path = firmware / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text)
            result = subprocess.run(
                [sys.executable, "-B", Path(__file__).with_name("rules.py"), "hashes", firmware],
                capture_output=True, text=True)
            self.assertEqual(result.returncode, int(bool(expected)), result.stderr or result.stdout)
            for name in expected:
                self.assertIn(name, result.stdout)

    def test_stored(self):
        digest = "AB" * 32
        files = {
            "native/check.py": f'assert hashlib.sha256(frame).hexdigest() == "{digest}"',
            "tools/check.sh": f'test "$(sha256sum frame)" = "{digest}"',
            "tools/verify.sh": 'shasum -a 256 -c "./expected.txt"',
            "../.agents/skills/check/SKILL.md": "sha256sum --check frames.txt",
            "../.claude/skills/check/SKILL.md": f'expected = "{digest}"',
            "frame.ppm": "", "sound.wav": "", "output.sha256": "",
        }
        self.check(files, files)

    def test_inputs_and_live_comparisons(self):
        self.check({
            "cmake/dependencies.json": '{"sha256": "' + "ab" * 32 + '"}',
            "native/check.py": "assert hashlib.sha256(a).digest() == hashlib.sha256(b).digest()",
            "tools/check.sh": 'test "$(shasum < a)" = "$(shasum < b)"',
            "build/frame.ppm": "", "nested/managed_components/audio.wav": "", ".git/output.sha256": "",
        }, [])


if __name__ == "__main__":
    unittest.main()
