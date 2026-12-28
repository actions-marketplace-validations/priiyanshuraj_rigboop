"""Black-box integration tests for the native CLI, with no tools on its PATH."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from test_binary import BINARY


@unittest.skipUnless(BINARY.is_file(), "run make native first")
class ProjectTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.work = Path(tmp.name)
        self.root = self.work / "example's project"
        self.cli("init", self.root)

    def cli(self, *args, code=0):
        p = subprocess.run([BINARY, *args, "--json"], env={"PATH": "/nonexistent"},
                           capture_output=True, text=True, timeout=12)
        self.assertEqual(code, p.returncode, p.stdout + p.stderr)
        return json.loads(p.stdout)

    def test_sample(self):
        self.cli("init", self.root, code=2)
        self.assertEqual(self.cli("analyze", self.root)["dataset"]["frames"], 8)
        info = self.cli("doctor", self.root)
        self.assertEqual(info["checks"], ["project_inventory"])
        self.assertEqual(info["candidates"]["model"], [str(self.root / "config.json")])

    def test_disambiguation(self):
        self.cli("init", self.work / "second")
        d = self.cli("doctor", self.work, code=1)
        self.assertEqual(len(d["candidates"]["dataset"]), 2)
        self.cli("analyze", self.work, code=2)
        self.cli("doctor", self.root / "data", code=1)
