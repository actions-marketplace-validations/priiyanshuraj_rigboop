"""Black-box integration tests for the native CLI, with no tools on its PATH."""
import json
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

    def test_calibration_diff(self):
        before = self.root / "calibration.json"
        data = json.loads(before.read_text())
        after = self.work / "new.json"
        self.assertEqual(self.cli("diff", before, before)["changes"], [])
        for motor in data.values():
            motor["homing_offset"] -= 7
        data["elbow_flex"]["drive_mode"] = 1
        after.write_text(json.dumps(data))
        changes = self.cli("diff", before, after, code=1)["changes"]
        self.assertEqual(len(changes), 7)
        self.assertEqual(changes[1], dict(joint="shoulder_lift", field="homing_offset",
                                         before=-120, after=-127, delta=-7))
        self.assertEqual(self.cli("diff", after, before, code=1)["changes"][1]["delta"], 7)

    def test_diff_rejects_incomplete_or_invalid_inputs(self):
        path = self.root / "calibration.json"
        self.cli("diff", path, code=2)
        self.cli("diff", path, path, path, code=2)
        self.cli("diff", path, path, "--live", code=2)
        self.cli("diff", path, self.root / "rig.json", code=2)

    def test_steps_across_shards_and_episode_reset(self):
        import make_demo
        import pyarrow as pa
        import pyarrow.parquet as pq
        root = self.work / "shards"
        make_demo.create(root)
        shard = root / "data/chunk-000/file-001.parquet"
        table = pq.read_table(shard)
        rows = table.to_pylist()
        rows[0]["action"][0] = 10.0
        for row in rows[1:]:
            row["action"][0] += 50.0
        pq.write_table(pa.Table.from_pylist(rows, schema=table.schema), shard)
        data = self.cli("scan", root, "--max-step", "8")
        self.assertEqual(data["dataset"]["peak_action_steps"][0], dict(step=8, episode=0, frame=3))
        bad = self.cli("analyze", root, "--max-step", "7.99", code=1)
        self.assertEqual(bad["issues"]["action.step"]["count"], 1)

    def test_step_workflow(self):
        for limit in ("-1", "NaN", "1.0x", "true"):
            self.cli("scan", self.root, "--max-step", limit, code=2)
        self.cli("analyze", self.root, "--max-step", "0", "--ci", code=1)
        path = self.root / ".github/workflows/rigboop.yml"
        self.assertFalse(path.exists())
        self.cli("analyze", self.root, "--max-step", "1", "--ci")
        self.assertIn("max-step: '1.0'", path.read_text())
        self.assertIn("action_step", path.read_text())

    def test_markdown(self):
        def report(*args):
            return subprocess.run([BINARY, *args, "--markdown"], capture_output=True,
                                  text=True, timeout=10, env={"PATH": "/nonexistent"})
        ok = report("analyze", self.root)
        self.assertEqual(ok.returncode, 0)
        self.assertIn("## Rigboop PASS", ok.stdout)
        fail = report("analyze", self.root, "--require", "secret-organization")
        self.assertEqual(fail.returncode, 1)
        self.assertIn("| `required` | 1 |", fail.stdout)
        self.assertNotIn("secret-organization", fail.stdout)
        bad = report("scan", self.work / "private-path")
        self.assertEqual(bad.returncode, 2)
        self.assertIn("## Rigboop ERROR", bad.stdout)
        self.assertNotIn("private-path", bad.stdout)
        self.cli("analyze", self.root, "--markdown", code=2)

    def test_camera_guidance(self):
        path = self.root / "config.json"
        config = json.loads(path.read_text())
        config["input_features"]["observation.images.private"] = dict(type="VISUAL", shape=[3, 2, 2])
        path.write_text(json.dumps(config))
        issue = self.cli("analyze", self.root, code=1)["issues"]["model.camera_missing"]
        self.assertIn("camera views", issue["hint"])

    def test_snapshot_is_create_only_and_detects_drift(self):
        result = self.cli("snapshot", self.root)
        lock = self.root / "robot.lock.json"
        self.assertEqual(result["baseline_path"], str(lock))
        original = lock.read_bytes()
        self.cli("snapshot", self.root, code=2)
        self.assertIn("baseline_compared", self.cli("analyze", self.root)["checks"])
        path = self.root / "calibration.json"
        cal = json.loads(path.read_text())
        cal["elbow_flex"]["homing_offset"] = 7
        path.write_text(json.dumps(cal))
        report = self.cli("analyze", self.root, code=1)
        self.assertIn("lock.calibration.elbow_flex changed", report["issues"]["drift"]["examples"])
        self.assertEqual(original, lock.read_bytes())

    def test_snapshot_requires_a_passing_complete_project(self):
        path = self.root / "config.json"
        config = json.loads(path.read_text())
        config["output_features"]["action"]["shape"] = [5]
        path.write_text(json.dumps(config))
        self.cli("snapshot", self.root, code=1)
        path.unlink()
        self.cli("snapshot", self.root, code=2)
        self.assertFalse((self.root / "robot.lock.json").exists())

    def test_sample_cannot_be_used_live(self):
        for cmd, arg in [("calibration", self.root / "calibration.json"), ("analyze", self.root)]:
            result = self.cli(cmd, arg, "--live", "--port", "/missing", code=2)
            self.assertIn("Synthetic sample", result["issues"]["input"]["examples"][0])

    def test_report_contract(self):
        for status, code, args in [("PASS", 0, ("analyze", self.root)),
                                   ("FAIL", 1, ("demo", "--fault", "model")),
                                   ("ERROR", 2, ("scan", self.work))]:
            report = self.cli(*args, code=code)
            self.assertEqual((report["status"], report["exit_code"]), (status, code))
            self.assertEqual(report["schema_version"], 1)
            self.assertIsInstance(report["checks"], list)
            for issue in report["issues"].values():
                self.assertTrue(issue["hint"])
                self.assertLessEqual(len(issue["examples"]), 3)

    def test_quickstart_and_ci(self):
        project = self.work / "sample"
        self.cli("init", project)
        self.cli("doctor", project)
        self.cli("snapshot", project)
        report = self.cli("analyze", project, "--ci")
        self.assertEqual(report["checks"], ["dataset", "model_config", "hardware_files", "baseline_compared"])
        version = subprocess.check_output([BINARY, "--version"], text=True).strip()
        readme = (Path(__file__).parent / "README.md").read_text()
        self.assertIn(f"rigboop/v{version}/install.sh", readme)
        self.assertIn(f"priiyanshuraj/rigboop@v{version}", readme)
        self.assertIn("baseline_compared", Path(report["workflow"]).read_text())
