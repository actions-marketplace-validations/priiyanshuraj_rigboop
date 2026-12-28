"""Offline integration tests using actual Arrow tables and Parquet shards."""
import contextlib
import io
import math
import json
from pathlib import Path
import tempfile
import unittest

import pyarrow as pa
import pyarrow.parquet as pq

import make_demo
import robotlock


class Tests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name) / "fixture"
        make_demo.create(self.root)
        self.shard = self.root / "data/chunk-000/file-001.parquet"

    def cli(self, op="verify", expected=0, weights=None):
        args = [op, str(self.root), "--json"]
        if op != "scan":
            args += ["--model", str(self.root)]
        if op not in ("scan", "model"):
            args += ["--rig", str(self.root / "rig.json"),
                     "--calibration", str(self.root / "calibration.json")]
        if op in ("lock", "check"):
            args += ["--baseline", str(self.root / "baseline.json")]
        if weights:
            args += ["--weights", str(weights)]
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            status = robotlock.main(args)
        self.assertEqual(status, expected, out.getvalue())
        return json.loads(out.getvalue())

    def edit(self, key, change):
        path = self.root / (key + ".json")
        data = robotlock.read_json(path)
        change(data)
        make_demo.save(path, data)

    def row(self, **fields):
        t = pq.read_table(self.shard)
        rows = t.to_pylist()
        rows[0].update(fields)
        pq.write_table(pa.Table.from_pylist(rows, schema=t.schema), self.shard)

    def test_cross_shard(self):
        d = self.cli("scan")["dataset"]
        self.assertEqual(d["episode_lengths"], {"0": 4, "1": 4})
        self.assertEqual(d["ranges"]["action"][5], [5, 12])

    def test_time_and_indices(self):
        self.row(timestamp=0.0, frame_index=9, index=2)
        self.assertEqual(set(self.cli("scan", 1)["issues"]),
                         {"time.order", "index.frame", "index.global"})

    def test_gap(self):
        self.row(timestamp=0.2)
        self.assertIn("time.cadence", self.cli("scan", 1)["issues"])

    def test_nonfinite(self):
        self.row(action=[float("nan")] * 6, timestamp=None)
        issues = self.cli("scan", 1)["issues"]
        self.assertEqual(issues["vector.invalid"]["count"], 6)
        self.assertIn("time.invalid", issues)

    def test_missing_shard(self):
        self.shard.unlink()
        self.assertIn("count.frames", self.cli("scan", 1)["issues"])

    def test_wrong_width(self):
        self.edit("meta/info", lambda d: d["features"]["action"].update(shape=[5], names=None))
        self.assertIn("vector.width", self.cli("scan", 1)["issues"])

    def test_model_mismatch(self):
        def mismatch(d):
            d["output_features"]["action"]["shape"] = [7]
            d["input_features"]["observation.images.wrist"] = dict(type="VISUAL", shape=[3, 4, 4])
            d["input_features"]["observation.images.front"]["shape"] = [480, 640, 3]
        self.edit("config", mismatch)
        self.assertEqual(set(self.cli("model", 1)["issues"]),
                         {"model.shape", "model.camera_missing", "model.camera_shape"})

    def test_wrong_order(self):
        self.edit("rig", lambda d: d["joints"].reverse())
        self.assertIn("rig.order", self.cli("lock", 1)["issues"])
        self.assertFalse((self.root / "baseline.json").exists())

    def test_motor_id_and_range(self):
        self.edit("calibration", lambda d: d["gripper"].update(id=3, range_min=4000))
        self.assertEqual(set(self.cli("verify", 1)["issues"]), {"rig.motor_id", "rig.calibration"})

    def test_limits(self):
        self.edit("rig", lambda d: d["joints"][0].update(action_range=[-1, 1]))
        self.assertIn("rig.action_range", self.cli("verify", 1)["issues"])

    def test_unknown_order(self):
        self.edit("meta/info", lambda d: d["features"]["action"].update(names=None))
        self.assertIn("rig.order", self.cli("verify", 1)["issues"])

    def test_missing_calibration(self):
        (self.root / "calibration.json").unlink()
        self.cli("verify", 2)

    def test_drift(self):
        self.cli("lock")
        self.cli("lock", 2)
        self.cli("check")
        self.edit("rig", lambda d: d["cameras"]["observation.images.front"].update(id="other"))
        self.edit("calibration", lambda d: d["wrist_roll"].update(homing_offset=7))
        drift = self.cli("check", 1)["issues"]["drift"]
        self.assertEqual(drift["count"], 2)
        self.assertIn("wrist_roll", str(drift))

    def test_changed_data(self):
        self.cli("lock")
        self.row(action=[1.0] * 6)
        self.assertIn("dataset.parquet", str(self.cli("check", 1)["issues"]))

    def test_config_drift(self):
        self.cli("lock")
        self.edit("config", lambda d: d.update(chunk_size=10))
        self.assertIn("policy_config", str(self.cli("check", 1)["issues"]))

    def test_checkpoint(self):
        tensors = {}
        size = 0
        for key, dims in (("action_head.weight", [6, 8]), ("action_head.bias", [6]),
                          ("decoder_pos_embed.weight", [4, 8])):
            stop = size + 4 * math.prod(dims)
            tensors["model." + key] = dict(dtype="F32", shape=dims, data_offsets=[size, stop])
            size = stop
        header = json.dumps(tensors).encode()
        header += b" " * (-len(header) % 8)
        checkpoint = self.root / "model.safetensors"
        checkpoint.write_bytes(len(header).to_bytes(8, "little") + header + bytes(size))
        self.cli("lock", weights=checkpoint)
        self.cli("check", weights=checkpoint)
        self.assertIn("checkpoint", str(self.cli("check", 1)["issues"]))
        self.edit("config", lambda d: d.update(chunk_size=8))
        self.assertIn("weights.shape", self.cli("model", 1, checkpoint)["issues"])
        checkpoint.write_bytes(checkpoint.read_bytes()[:-1])
        self.cli("model", 2, checkpoint)

    def test_bad_camera_and_robot(self):
        self.edit("rig", lambda d: d.update(robot_type="other", fps=25, cameras={}))
        self.assertEqual(set(self.cli("verify", 1)["issues"]),
                         {"rig.robot_type", "rig.fps", "rig.camera_missing"})

    def test_corrupt(self):
        self.shard.write_bytes(b"invalid")
        self.cli("scan", 2)


if __name__ == "__main__":
    unittest.main()
