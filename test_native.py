"""Compare the accelerator with the reference path on the same on-disk bytes."""
import math
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import pyarrow as pa
import pyarrow.parquet as pq

import make_demo
import rigboop as rb


@unittest.skipIf(rb.native is None, "build the C++ scanner to run parity tests")
class NativeTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name) / "sample"
        make_demo.create(self.root)
        self.shard = self.root / "data/chunk-000/file-001.parquet"
        self.table = pq.read_table(self.shard)

    def compare(self):
        def run():
            report = rb.Report()
            _, _, signature = rb.scan(self.root, report)
            return report.data, signature

        with patch.object(rb, "native", None):
            reference = run()
        observed = run()
        self.assertEqual(observed, reference)
        return observed[0]

    def test_dense_shards_use_native(self):
        used = []
        original = rb.native.scan_batch

        def trace(*args):
            result = original(*args)
            used.append(result is not None)
            return result

        with patch.object(rb.native, "scan_batch", trace):
            report = self.compare()
        self.assertEqual(used, [True, True])
        self.assertEqual(report["dataset"]["episode_lengths"], {"0": 4, "1": 4})

    def test_bad_rows_have_reference_diagnostics(self):
        for field, value, issue in [
            ("timestamp", 0.0, "time.order"), ("timestamp", 1.0, "time.cadence"),
            ("timestamp", None, "time.invalid"), ("episode_index", 6, "index.episode"),
            ("frame_index", 99, "index.frame"), ("index", 20, "index.global"),
            ("observation.state", [math.inf] * 6, "vector.invalid"),
            ("action", [math.nan] * 6, "vector.invalid"),
            ("action", [None] * 6, "vector.invalid"),
        ]:
            with self.subTest(field=field, issue=issue):
                rows = self.table.to_pylist()
                rows[0][field] = value
                pq.write_table(pa.Table.from_pylist(rows, schema=self.table.schema), self.shard)
                self.assertIn(issue, self.compare()["issues"])

    def test_fragmentation_after_valid_batch(self):
        rows = self.table.to_pylist()
        rows[-1]["episode_index"] = 0
        pq.write_table(pa.Table.from_pylist(rows, schema=self.table.schema), self.shard)
        self.assertIn("episode.fragmented", self.compare()["issues"])

    def test_variable_vectors_fall_back(self):
        idx = self.table.schema.get_field_index("action")
        new = self.table.set_column(idx, "action", self.table.column(idx).cast(pa.list_(pa.float32())))
        pq.write_table(new, self.shard)
        self.assertEqual(self.compare()["issues"], {})

    def test_sliced_columns(self):
        batch = self.table.combine_chunks().to_batches()[0].slice(1, 3)
        info = rb.read_json(self.root / "meta/info.json")
        episodes = {0: (4, 0.1)}
        ranges = {key: [[None, None] for _ in range(6)] for key in rb.VECTORS}
        self.assertEqual(rb.dense_batch(batch, info, 4, 0, episodes, ranges), 1)
        self.assertEqual(ranges["action"][0], [4.0, 6.0])
        self.assertEqual(episodes[1][0], 3)

    def test_rejects_wrong_buffer_lengths(self):
        with self.assertRaises(ValueError):
            rb.native.scan_batch(*([b"x"] * 6), 3, 6, 6, 30, 2, 0, -1, 0, 0.0)
