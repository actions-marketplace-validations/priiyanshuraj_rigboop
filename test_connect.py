"""Hardware-free end-to-end checks, including actual serial I/O on a PTY."""
import contextlib
import io
import json
import os
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import make_demo
import robotlock
import robotlock_serial as bus
from robotlock_virtual import virtual_arm


class ConnectTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name) / "example"
        make_demo.create(self.root)
        self.cal = robotlock.read_json(self.root / "calibration.json")

    def cli(self, *args, expected=0):
        stdout = io.StringIO()
        with contextlib.redirect_stdout(stdout):
            exit_code = robotlock.main([*map(str, args), "--json"])
        self.assertEqual(exit_code, expected, stdout.getvalue())
        return json.loads(stdout.getvalue())

    def test_analyze_discovers_everything(self):
        d = self.cli("analyze", self.root)
        self.assertEqual(d["checks"], ["dataset", "model_config", "hardware_files"])
        self.assertNotIn("bus", d)

    def test_missing(self):
        with tempfile.TemporaryDirectory() as folder:
            self.cli("analyze", folder, expected=2)

    def test_ci_preserves_coverage(self):
        path = self.root / ".github/workflows/robotlock.yml"
        self.cli("analyze", self.root, "--ci")
        self.cli("analyze", self.root, "--ci")
        text = path.read_text()
        self.assertNotIn(str(self.root), text)
        self.assertNotIn("--live", text)
        self.assertIn("dataset,model_config,hardware_files", text)
        self.assertIn("robotlock-motion@v" + robotlock.VERSION, text)
        for f in ("rig.json", "config.json", "calibration.json"):
            (self.root / f).unlink()
        self.cli("analyze", self.root)
        d = self.cli("analyze", self.root, "--require", "dataset,model_config,hardware_files",
                     expected=1)
        self.assertEqual(d["issues"]["required"]["count"], 2)

    def test_existing_workflow(self):
        path = self.root / ".github/workflows/robotlock.yml"
        path.parent.mkdir(parents=True)
        path.write_text("custom workflow")
        self.cli("analyze", self.root, "--ci", expected=2)
        self.assertEqual(path.read_text(), "custom workflow")

    def test_git_actions_blocks_real_bus(self):
        with patch.dict(os.environ, GITHUB_ACTIONS="true"), patch("serial.Serial") as port:
            self.cli("analyze", self.root, "--live", "--port", "somewhere", expected=2)
            port.assert_not_called()

    def test_ports_passive(self):
        ports = [SimpleNamespace(device=f"USB{i}", vid=v, pid=0x7523)
                 for i, v in enumerate([0x1a86, 0x1a86, None])]
        with patch.object(bus.list_ports, "comports", return_value=ports), patch("serial.Serial") as p:
            self.assertEqual(self.cli("discover")["adapters"], ["USB0", "USB1"])
            with self.assertRaises(ValueError):
                bus.select_port(None)
            self.assertEqual(bus.select_port("USB1"), "USB1")
            ports.pop(0)
            self.assertEqual(bus.select_port(None), "USB1")
            ports.pop(0)
            with self.assertRaises(ValueError):
                bus.select_port(None)
            p.assert_not_called()

    def test_lerobot_cache(self):
        cache = self.root / "robots/so_follower"
        cache.mkdir(parents=True)
        make_demo.save(cache / "follower.json", self.cal)
        with patch.dict(os.environ, HF_LEROBOT_CALIBRATION=str(self.root)):
            self.assertEqual(self.cli("discover")["calibrations"], [str(cache / "follower.json")])

    def test_multiple_models(self):
        (self.root / "other").mkdir()
        (self.root / "other/config.json").write_text("{}")
        self.cli("analyze", self.root, expected=2)
        self.cli("analyze", self.root, "--model", self.root)

    def test_bad_reference_before_port_open(self):
        self.cal["elbow_flex"]["id"] = 254
        with patch("serial.Serial") as p, self.assertRaises(ValueError):
            bus.inspect("COM1", self.cal, robotlock.Report())
        p.assert_not_called()

    def test_packet_golden(self):
        # Fixed reference exchange for ID 1, read 2 bytes at register 3.
        class Peer:
            def write(self, data):
                self.sent = data
                return len(data)

            def read(self, size):
                return bytes.fromhex("ff ff 01 04 00 09 03 ee")
        peer = Peer()
        self.assertEqual(bus.read_register(peer, 1, 3, 2), b"\x09\x03")
        self.assertEqual(peer.sent, bytes.fromhex("ff ff 01 04 02 03 02 f3"))
        for mid, addr in [(254, 3), (1, 40)]:
            with self.assertRaises(ValueError):
                bus.read_register(peer, mid, addr, 2)

    @unittest.skipUnless(hasattr(os, "openpty"), "requires POSIX PTY")
    def test_live_cli_with_virtual_device(self):
        self.cal["elbow_flex"]["homing_offset"] = -1149
        make_demo.save(self.root / "calibration.json", self.cal)
        # Only the local test environment is changed. The selected device is a PTY.
        with virtual_arm(self.cal) as (path, packets), patch.dict(os.environ, GITHUB_ACTIONS=""):
            with patch.object(bus.list_ports, "comports", return_value=[
                    SimpleNamespace(device=path, vid=0x1a86, pid=0x7523)]):
                d = self.cli("analyze", self.root, "--live")
            self.assertIn("live_calibration", d["checks"])
            self.assertEqual(d["bus"]["motors"]["elbow_flex"]["homing_offset"], -1149)
            self.assertEqual(len(packets), 18)
            self.assertTrue(all(f[4] == 2 and 1 <= f[2] <= 6 for f in packets))

    @unittest.skipUnless(hasattr(os, "openpty"), "requires POSIX PTY")
    def test_demo_faults(self):
        self.assertEqual(self.cli("demo")["bus"]["read_requests"], 18)
        for fault, code in [("offset", "serial.homing_offset"), ("limit", "serial.range_max"),
                            ("model", "serial.model")]:
            with self.subTest(fault=fault):
                d = self.cli("demo", "--fault", fault, expected=1)
                self.assertIn(code, d["issues"])
        for fault in ["checksum", "wrong-id", "status", "short", "timeout"]:
            with self.subTest(fault=fault):
                d = self.cli("demo", "--fault", fault, expected=2)
                self.assertNotIn("virtual_calibration", d["checks"])
