import fcntl
import os
import signal
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import experiment
from population import PROGRAMS


class Lifecycle(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.slot = self.root / "slot"
        self.inputs = self.root / "inputs"
        self.inputs.mkdir()
        (self.inputs / "flags").write_text("keep")
        for name in PROGRAMS:
            (self.inputs / name).mkdir()
        (self.root / "baseline").mkdir()
        self.check = self.root / "check.py"
        self.check.write_text("import sys\nprint(sys.argv[1])\n")
        self.enterContext(patch.object(experiment, "HERE", self.root))

    def trial(self, **args):
        return experiment.experiment(self.inputs, self.root, slot=self.slot, **args)

    def clean(self):
        self.assertEqual((self.inputs / "flags").read_text(), "keep")
        self.assertFalse((self.slot / "run").exists())

    def test_repeated_gate_failure_and_success(self):
        self.check.write_text(
            "import sys\nsys.exit(9 if sys.argv[1]=='ratios' else 0)\n"
        )
        self.assertEqual(self.trial(), 9)
        self.clean()
        self.check.write_text("pass\n")
        self.assertEqual(self.trial(), 0)
        self.clean()

    def test_bad_recording_cannot_fall_back_to_frozen_inputs(self):
        (self.root / "record.py").write_text("raise SystemExit(7)\n")
        self.assertEqual(self.trial(rom=self.root), 7)
        self.clean()

    def test_aggregate_budget(self):
        self.check.write_text(
            "import os, pathlib, signal\n"
            "root = pathlib.Path(os.environ['TMPDIR'])\n"
            "for i in range(4):\n"
            "    (root / str(i)).write_bytes(b'x' * 240000)\n"
            "signal.signal(signal.SIGALRM, lambda *_: None)\n"
            "signal.alarm(5)\n"
            "signal.pause()\n"
            "for p in root.iterdir(): p.unlink()\n"
        )
        self.assertEqual(self.trial(budget=1 << 20), 3)
        self.clean()

    def test_cancellation(self):
        self.check.write_text(
            f"import os, signal\nos.kill({os.getpid()}, signal.SIGTERM)\n"
        )
        self.assertEqual(self.trial(), 128 + signal.SIGTERM)
        self.clean()

    def test_linked_slot_cannot_delete_inputs(self):
        self.slot.symlink_to(self.inputs)
        with self.assertRaises((ValueError, OSError)):
            self.trial()
        self.clean()

    def test_live_run_is_exclusive(self):
        self.slot.mkdir(mode=0o700)
        lease = os.open(self.slot, os.O_RDONLY)
        self.addCleanup(os.close, lease)
        fcntl.flock(lease, fcntl.LOCK_EX)
        with self.assertRaises(BlockingIOError):
            self.trial()

    def test_unknown_directory_survives(self):
        foreign = self.slot / "run"
        self.slot.mkdir(mode=0o700)
        foreign.mkdir()
        (foreign / "data").write_text("keep")
        with self.assertRaises((ValueError, OSError)):
            self.trial()
        self.assertEqual((foreign / "data").read_text(), "keep")

    def test_interrupted_cleanup_with_finder_metadata(self):
        self.slot.mkdir(mode=0o700)
        finder = self.slot / ".DS_Store"
        finder.write_text("keep")
        with (
            patch("shutil.rmtree", side_effect=PermissionError),
            self.assertRaises(PermissionError),
        ):
            self.trial()
        self.assertTrue((self.slot / "run").is_dir())
        self.assertEqual(self.trial(), 0)
        self.clean()
        self.assertEqual(finder.read_text(), "keep")


if __name__ == "__main__":
    unittest.main()
