import importlib.util
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HOOK = Path(__file__).with_name("hook-stop.py")
spec = importlib.util.spec_from_file_location("hook_stop", HOOK)
hook = importlib.util.module_from_spec(spec)
spec.loader.exec_module(hook)

VALID = """STOP REQUEST
No fast command arrives.
- Closed: 06:3e, all 256 values, fast command test with a slow control.
- Untested, I can run: none
- Needs Mark: page 05, it may hold voltages.
- Next experiment: page 05, one bit per try, asleep."""
BODY = VALID.split("\n", 1)[1]


class StopHookTest(unittest.TestCase):
    def test_allows_valid_stop_requests(self):
        bold = BODY.replace("- Closed:", "- **Closed:**").replace("- Needs Mark:", "- **Needs Mark:**")
        for text in (VALID, "## STOP REQUEST\n" + bold):
            self.assertIsNone(hook.verdict(text))

    def test_rejects_invalid_stop_requests(self):
        for text in (VALID.replace("run: none", "run: pages 02 and 07"),
                     VALID.replace("run: none", "run: none yet, but page 07 is open"),
                     VALID.replace("- Untested, I can run: none\n", ""),
                     VALID.rsplit("\n", 1)[0],
                     VALID.replace("- Needs Mark: page 05, it may hold voltages.\n", ""),
                     VALID.replace("06:3e, all 256 values, fast command test with a slow control.", "")):
            self.assertIsNotNone(hook.verdict(text), text)

    def test_rejects_a_ledger_outside_a_stop_request(self):
        for text in (BODY, "I will not file a STOP REQUEST yet.\n" + BODY):
            self.assertIsNotNone(hook.verdict(text), text)

    def test_allows_ordinary_replies(self):
        for text in ("Bars are running. Next I read 06:88 again.",
                     "This is not a stop request, untested items remain."):
            self.assertIsNone(hook.verdict(text))

    def run_hook(self, data):
        return subprocess.run([sys.executable, "-I", str(HOOK)], input=json.dumps(data),
                              capture_output=True, text=True, check=False)

    def test_reads_the_transcript_and_the_message_field(self):
        invalid = VALID.replace("run: none", "run: page 07")
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "transcript.jsonl"
            for text, code in ((VALID, 0), (invalid, 2)):
                entry = {"type": "assistant", "message": {"content": [{"type": "text", "text": text}]}}
                path.write_text(json.dumps(entry) + "\n")
                self.assertEqual(self.run_hook({"transcript_path": str(path)}).returncode, code)
                self.assertEqual(self.run_hook({"last_assistant_message": text}).returncode, code)
        self.assertIn("Run the cheapest one", self.run_hook({"last_assistant_message": invalid}).stderr)


if __name__ == "__main__":
    unittest.main()
