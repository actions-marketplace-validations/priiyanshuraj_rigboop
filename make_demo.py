"""Create a tiny synthetic LeRobot-style fixture. Never use it to control a robot."""
import json
from pathlib import Path
import sys

import pyarrow as pa
import pyarrow.parquet as pq


def save(path, data):
    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf8")


def create(root):
    root.mkdir(parents=True, exist_ok=False)
    (root / "meta").mkdir()
    folder = root / "data/chunk-000"
    folder.mkdir(parents=True)
    names = "shoulder_pan shoulder_lift elbow_flex wrist_flex wrist_roll gripper".split()
    vector = dict(dtype="float32", shape=[6], names=[n + ".pos" for n in names])
    cam = "observation.images.front"
    features = {"action": vector, "observation.state": vector,
                cam: dict(dtype="video", shape=[480, 640, 3], names=["height", "width", "channels"])}
    for col in ("index", "episode_index", "frame_index", "task_index", "timestamp"):
        features[col] = dict(shape=[1], dtype="float32" if col == "timestamp" else "int64")
    save(root / "meta/info.json", dict(codebase_version="v3.0", robot_type="so101_follower",
                                      total_episodes=2, total_frames=8, fps=30, features=features))
    rows = [dict(index=i, episode_index=i // 4, frame_index=i % 4, timestamp=(i % 4) / 30,
                 task_index=0, action=[float(i + j) for j in range(6)],
                 **{"observation.state": [float(i + j) - 0.1 for j in range(6)]})
            for i in range(8)]
    arrow = pa.schema([(k, pa.list_(pa.float32(), 6) if f is vector
                        else pa.type_for_alias(f["dtype"])) for k, f in features.items() if k != cam])
    for i, part in enumerate([rows[:3], rows[3:]]):
        pq.write_table(pa.Table.from_pylist(part, schema=arrow), folder / f"file-{i:03d}.parquet")
    save(root / "config.json", dict(type="act", dim_model=8, chunk_size=4, input_features={
        "observation.state": dict(type="STATE", shape=[6]),
        cam: dict(type="VISUAL", shape=[3, 480, 640])},
        output_features={"action": dict(type="ACTION", shape=[6])}))
    joints = [dict(name=n, id=i, action_range=[-100, 100]) for i, n in enumerate(names, 1)]
    save(root / "rig.json", dict(robot_type="so101_follower", robot_id="example-only",
                                 use_degrees=False, fps=30, joints=joints,
                                 cameras={cam: dict(id="example-camera", shape=[480, 640, 3])}))
    save(root / "calibration.json", {j["name"]: dict(id=j["id"], drive_mode=0, homing_offset=0,
                                                      range_min=250, range_max=3750) for j in joints})


if __name__ == "__main__":
    create(Path(sys.argv[1] if len(sys.argv) > 1 else "demo"))
