"""Offline device protocol and evidence policy regressions. No real USB access."""
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
import make_demo
import rigboop_virtual

BIN = Path(__file__).resolve().parent / "build/native/rigboop"


@unittest.skipUnless(BIN.is_file(), "make native first")
class GateTests(unittest.TestCase):
    def setUp(self):
        w = tempfile.TemporaryDirectory()
        self.addCleanup(w.cleanup)
        self.root = Path(w.name)
        self.cell = self.root / "cell"
        self.pin = self.call("example-cell", self.cell)["example_pin"]
        self.pack = self.cell / "rigboop-evidence.json"
        self.original = json.loads(self.pack.read_text())
        self.path = self.root / "station" / "calibration.json"
        make_demo.create(self.path.parent)
        self.cal = json.loads(self.path.read_text())

    def call(self, *args, code=0, ci=False):
        env = {"PATH": "/nonexistent"}
        if ci:
            env["GITHUB_ACTIONS"] = "true"
        p = subprocess.run([BIN, *args, "--json"], env=env, capture_output=True, cwd=self.root, timeout=12)
        self.assertEqual(p.returncode, code, p.stdout[:1500])
        return json.loads(p.stdout)

    def gate(self, *opts, code=0, pin=None):
        return self.call("gate", self.cell, "--pin", pin or self.pin, *opts, code=code, ci=True)

    def refresh_pin(self):
        self.pack.write_text(json.dumps(self.original))
        return hashlib.sha256(self.pack.read_bytes()).hexdigest()

    def probe(self, fault=None, args=(), code=0):
        with rigboop_virtual.virtual_arm(self.cal, fault) as (port, packets):
            result = self.call("probe", "--asset", "bench", "--port", port, "--calibration",
                               self.path, "--test-pty", *args, code=code)
            self.assertEqual(result["bus"]["source"], "virtual")
            self.assertTrue(all(p[4] == 2 and 1 <= p[2] <= 6 for p in packets))
            if code == 0:
                self.assertEqual(len(packets), 36)
                self.assertEqual([(p[5], p[6]) for p in packets[:6]],
                                 [(3, 2), (9, 7), (31, 3), (40, 1), (56, 8), (66, 1)])
            return result

    def test_device_read_and_compare(self):
        good = self.probe()
        ref = self.root / "before.json"
        ref.write_text(json.dumps(good))
        self.assertEqual(good["bus"]["motors"]["elbow_flex"]["position_ticks"], 2048)
        for delta, code in [(16, 1), (17, 0)]:
            report = self.probe("fixture", ("--reference", ref, "--max-ticks", str(delta)), code)
            self.assertEqual(report["probe"]["fixture_delta_ticks"]["elbow_flex"], 17)
        for fault in ["mode", "moving", "position", "temperature", "torque", "voltage"]:
            self.assertIn("serial."+fault, self.probe(fault, code=1)["issues"])
        for fault in ["checksum", "status", "short", "timeout"]:
            self.probe(fault, code=2)

    def test_device_boundaries(self):
        with rigboop_virtual.virtual_arm(self.cal) as (port, packets):
            cmd = ("probe", "--port", port, "--asset", "bench", "--calibration", self.path)
            self.call(*cmd, code=2)
            self.call(*cmd, "--test-pty", "--max-ticks", "5", code=2)
            self.call(*cmd, "--test-pty", ci=True, code=2)
            self.assertFalse(packets)

    def test_gate_policy(self):
        self.assertIn("recorded_scan", self.gate("--require", "adjacent,collision-only")["checks"])
        for check in ["probe", "serial", "tracking", "records"]:
            self.gate("--require", check, code=1)
        self.gate("--require", "bogus", code=2)
        self.gate("--max-mm", "-1", code=2)
        self.call("gate", self.cell, code=2)
        self.gate(code=1, pin="0"*64)
        self.original["open_actions"] = "review pending"
        self.assertIn("gate.records", self.gate(pin=self.refresh_pin(), code=1)["issues"])

    def test_motion_and_geometry(self):
        p = self.cell/"motion.csv"
        p.write_text(p.read_text().replace("-0.1", "-0.2"))
        self.assertIn("gate.motion", self.gate(code=1)["issues"])
        p.write_text(p.read_text().replace("-0.2", "-0.1"))
        s = self.original["review"]["collision"]["scan"]
        s["samples_with_contacts"] = 1
        self.assertIn("gate.contact", self.gate(pin=self.refresh_pin(), code=1)["issues"])
        s.update(samples_with_contacts=0, complete=False)
        self.assertIn("gate.scan", self.gate(pin=self.refresh_pin(), code=1)["issues"])
        s["complete"] = True
        (self.cell/"robot.urdf").write_text("<robot/>")
        self.assertIn("gate.artifact", self.gate(pin=self.refresh_pin(), code=1)["issues"])

    def test_traversal_and_symlinks(self):
        self.original["review"]["stl_files"] = [{"file":"../secret","sha256":"a"*64}]
        self.gate(pin=self.refresh_pin(), code=2)
        self.original["review"]["stl_files"] = []
        model = self.cell/"robot.urdf"
        model.rename(self.root/"model")
        model.symlink_to(self.root/"model")
        self.gate(pin=self.refresh_pin(), code=2)

    def test_studio_exclusive(self):
        self.call("studio")
        html = (self.root/"rigboop-studio.html").read_text()
        self.assertIn("rigboop/contacts.js", html)
        self.assertNotIn('src="/robot.js"', html)
        self.call("studio", code=2)


    def test_vendor_independent_stream(self):
        profile = {"schema":"rigboop.feedback.1","asset":"gantry","min_samples":2,"max_gap_ms":50,
                   "joints":[{"name":"yaw","unit":"rad","continuous":True,"max_speed":5},
                             {"name":"rail","unit":"m","min":0,"max":1,"max_speed":1}]}
        p = self.root/"profile.json"
        p.write_text(json.dumps(profile))
        line1 = {"time_s":1,"name":["yaw","rail"],"position":[0,0.2],"unit":["rad","m"]}
        line2 = {"time_s":1.04,"name":["rail","yaw"],"position":[0.21,0.1]}
        def stream(second, code):
            data = json.dumps(line1)+"\n"+json.dumps({**line2,**second})+"\n"
            x = subprocess.run([BIN,"monitor",p,"--json"],input=data,capture_output=True,text=True,timeout=5)
            self.assertEqual(x.returncode,code,x.stdout)
            return json.loads(x.stdout)
        self.assertAlmostEqual(stream({},0)["feedback"]["joints"]["yaw"]["peak_speed"],2.5)
        for field, msg in [("gap",{"time_s":2}),("fault",{"fault":True}),("speed",{"position":[.4,0]}),
                           ("position",{"position":[2,0]})]:
            self.assertIn("feedback."+field,stream(msg,1)["issues"])
        for msg in [{"unit":["rad","m"]},{"time_s":1},{"name":["yaw","yaw"]},{"asset":"other"},{"position":[0]}]:
            stream(msg,2)
        csv = self.root/"measurements.csv"
        csv.write_text("time_s,rail,yaw\n0,.2,1\n.04,.21,1.1\n")
        self.assertEqual(self.call("monitor",p,"--input",csv)["feedback"]["samples"],2)

    def test_bound_encoder_trace(self):
        data = b"time_s,X\n0,-0.1\n.5,.012\n1,.1\n"
        p = self.cell/"measured.csv"
        p.write_bytes(data)
        prof = self.root/"profile.json"
        prof.write_text(json.dumps({"schema":"rigboop.feedback.1","asset":"Synthetic slide","min_samples":3,
            "max_gap_ms":501,"joints":[{"name":"X","unit":"m","min":-0.15,"max":0.15,"max_speed":0.3}]}))
        self.original["review"]["tracking"] = {"samples":3,"sha256":hashlib.sha256(data).hexdigest(),
            "independent_joints":[{"joint":"X","unit":"mm","max_abs":12,"rmse":6.928}]}
        pin = self.refresh_pin()
        opts = ["--profile",prof,"--require","feedback,tracking","--max-mm"]
        self.gate(*opts,"12",pin=pin)
        self.assertIn("gate.tracking",self.gate(*opts,"11",pin=pin,code=1)["issues"])
        p.write_bytes(data.replace(b".012",b".014"))
        self.assertIn("gate.artifact",self.gate(*opts,"12",pin=pin,code=1)["issues"])
