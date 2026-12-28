"""Development-only differential checks. The release executable never runs Python."""
import json
from pathlib import Path
import subprocess
import unittest
from unittest.mock import patch

import make_demo
import rigboop
import rigboop_virtual
import test_rigboop

BINARY = Path(__file__).resolve().parent / "build/native/rigboop"


def run_native(args):
    proc = subprocess.run([BINARY, *args], capture_output=True, text=True,
                          env={"PATH": "/nonexistent"}, timeout=12)
    if proc.returncode not in (0, 1, 2):
        raise AssertionError((proc.returncode, proc.stderr))
    print(proc.stdout, end="")
    return proc.returncode


@unittest.skipUnless(BINARY.is_file(), "run make native first")
class BinaryTests(test_rigboop.Tests):
    """Replay all original dataset, policy and baseline tests against the standalone CLI."""
    def cli(self, *args, **kwargs):
        with patch.object(rigboop, "main", run_native):
            return super().cli(*args, **kwargs)

    def test_serial_wire(self):
        cal = rigboop.read_json(self.root / "calibration.json")
        cal["wrist_flex"]["homing_offset"] = -1606
        make_demo.save(self.root / "calibration.json", cal)
        for fault in (None, "offset", "checksum", "timeout"):
            with self.subTest(fault=fault), rigboop_virtual.virtual_arm(cal, fault) as (port, packets):
                result = subprocess.run([BINARY, "analyze", self.root, "--live", "--port", port, "--json"],
                                        env={"PATH": "/nonexistent"}, capture_output=True, timeout=10)
                data = json.loads(result.stdout)
                self.assertEqual(result.returncode, {None: 0, "offset": 1}.get(fault, 2), data)
                self.assertTrue(packets)
                self.assertEqual(packets[0], bytes.fromhex("ff ff 01 04 02 03 02 f3"))
                self.assertTrue(all(p[4] == 2 and 1 <= p[2] <= 6 for p in packets))
                if fault is None:
                    self.assertEqual(len(packets), 18)
                    self.assertEqual(data["bus"]["motors"]["wrist_flex"]["homing_offset"], -1606)

    def test_reference_lock(self):
        super().cli("lock")
        self.cli("check")

    def test_no_port_in_workflow(self):
        p = subprocess.run([BINARY, "calibration", self.root / "calibration.json",
                            "--live", "--port", "/nonexistent", "--json"],
                           capture_output=True, env={"GITHUB_ACTIONS": "true"}, timeout=5)
        self.assertEqual(p.returncode, 2)
        self.assertIn("local only", p.stdout.decode())

    def test_generated_workflow(self):
        args = [BINARY, "analyze", self.root, "--ci"]
        subprocess.run(args, check=True, capture_output=True, timeout=10)
        path = self.root / ".github/workflows/rigboop.yml"
        version = subprocess.check_output([BINARY, "--version"], text=True).strip()
        self.assertIn("rigboop@v" + version, path.read_text())
        self.assertNotIn("python", path.read_text())
        path.write_text("custom")
        self.assertEqual(subprocess.run(args, capture_output=True, timeout=10).returncode, 2)
        self.assertEqual(path.read_text(), "custom")
