import io
import json
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from contextlib import redirect_stdout
from pathlib import Path

import guard


class GuardTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.job = Path(directory.name)

    def launch(self, program, lifetime=5):
        supervisor = subprocess.Popen(
            [sys.executable, "-B", "-c",
             "import guard, sys; guard.supervise(guard.Path(sys.argv[1]), sys.argv[3:], float(sys.argv[2]), .15)",
             str(self.job), str(lifetime), sys.executable, "-u", "-c", program],
            cwd=guard.ROOT / "tools", stdout=subprocess.PIPE, text=True)
        self.addCleanup(supervisor.wait, 8)
        self.addCleanup(supervisor.terminate)
        self.addCleanup(supervisor.stdout.close)
        self.assertEqual(supervisor.stdout.readline().strip(), self.job.name)
        return supervisor

    def state(self):
        return json.loads((self.job / "state").read_text())

    def report(self, action):
        with redirect_stdout(io.StringIO()) as output:
            guard.report(self.job, action)
        return output.getvalue()

    def test_expiry_kills_group_even_after_leader_exits(self):
        supervisor = self.launch("""
import os, signal, time
if not os.fork():
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
    print("ready")
time.sleep(10)
""", 1)
        self.assertEqual(supervisor.wait(4), 0)
        self.assertEqual((self.job / "output").read_text(), "ready\n")
        self.assertEqual(self.state()["status"], "expired")
        self.assertEqual(self.state()["exit"], -signal.SIGTERM)
        end = time.monotonic() + 2
        while guard.send(self.state()["pid"], 0) and time.monotonic() < end:
            time.sleep(.02)
        self.assertFalse(guard.send(self.state()["pid"], 0))
        with self.assertRaises(SystemExit):
            self.report("ping")

    def test_manual_renewal_and_stop(self):
        supervisor = self.launch("import time; print('ok'); time.sleep(10)")
        deadline = self.state()["deadline"]
        while not (self.job / "output").stat().st_size and time.monotonic() < deadline:
            time.sleep(.02)
        self.assertIn("change=+3B", self.report("status"))
        self.assertEqual(self.state()["deadline"], deadline)
        before = time.monotonic()
        self.assertIn("Check whether the process has stalled", self.report("ping"))
        self.assertGreaterEqual(self.state()["deadline"], before + 60)
        self.assertIn("change=+0B", self.report("ping"))
        self.assertLessEqual(self.state()["deadline"], time.monotonic() + 60)
        self.report("stop")
        self.assertEqual(supervisor.wait(3), 0)
        self.assertEqual(self.state()["status"], "stopped")

    def test_completion(self):
        self.assertEqual(self.launch("raise SystemExit(17)").wait(3), 0)
        self.assertIn("exit=17", self.report("status"))


if __name__ == "__main__":
    unittest.main()
