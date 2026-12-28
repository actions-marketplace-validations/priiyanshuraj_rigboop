"""Rigboop checks LeRobot recordings and deployment files."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import sys

import rigboop_project

import pyarrow as pa
import pyarrow.parquet as pq

try:
    import _rigboop_native as native
except ImportError:
    native = None

VERSION = "0.4.2"
STATE, ACTION = "observation.state", "action"
VECTORS = (STATE, ACTION)
COLUMNS = ("index", "episode_index", "frame_index", "timestamp", *VECTORS)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def finite(x):
    return type(x) in (float, int) and math.isfinite(x)


def positive_int(x):
    return type(x) is int and x > 0


def label(x):
    return isinstance(x, str) and bool(x.strip())


def read_json(path):
    def unique(pairs):
        result = dict(pairs)
        require(len(result) == len(pairs), f"Duplicate JSON key in {path}")
        return result

    value = json.loads(Path(path).read_text(encoding="utf8"), object_pairs_hook=unique)
    require(isinstance(value, dict), f"Expected a JSON object in {path}")
    return value


def digest(value):
    raw = json.dumps(value, sort_keys=True, separators=(",", ":"), allow_nan=False)
    return hashlib.sha256(raw.encode()).hexdigest()


def source(ref, model=False):
    if not ref.startswith("hf://"):
        path = Path(ref).expanduser()
        return path / "config.json" if model and path.is_dir() else path
    try:
        from huggingface_hub import hf_hub_download, snapshot_download
    except ImportError as exc:
        raise ValueError("Install the hub extra for hf:// inputs") from exc
    repo, _, revision = ref[5:].partition("@")
    try:
        if model:
            return Path(hf_hub_download(repo, "config.json", revision=revision or None))
        return Path(snapshot_download(repo, repo_type="dataset", revision=revision or None,
                                      allow_patterns=["meta/info.json", "data/*.parquet",
                                                      "data/**/*.parquet"]))
    except Exception as exc:
        raise ValueError(f"Hub download failed for {repo} ({type(exc).__name__}). "
                         "Check access, revision and connection, or use a local copy.") from exc


class Report:
    """Keep counts for every defect and bound the number of examples."""

    def __init__(self):
        self.data = {"version": VERSION, "issues": {}, "checks": []}

    def fail(self, code, detail):
        issue = self.data["issues"].setdefault(code, {"count": 0, "examples": []})
        issue["count"] += 1
        if len(issue["examples"]) < 3:
            issue["examples"].append(detail)

    def compare(self, code, name, expected, actual):
        if expected != actual:
            self.fail(code, f"{name} expected {expected!r}, found {actual!r}")


def schema(info):
    require(info["codebase_version"].lstrip("v").split(".")[0] in ("2", "3"),
            "Expected LeRobot v2 or v3")
    for key in ("total_frames", "total_episodes"):
        require(positive_int(info[key]), f"Invalid {key}")
    require(finite(info["fps"]) and info["fps"] > 0, "Invalid fps")
    features = info["features"]
    for key in VECTORS:
        f = features[key]
        require(len(f["shape"]) == 1 and positive_int(f["shape"][0]),
                f"Expected 1D {key}")
        names = f.get("names")
        if names is not None:
            require(isinstance(names, list) and len(names) == f["shape"][0]
                    and all(map(label, names)) and len(set(names)) == len(names),
                    f"Invalid {key} names")
    cameras = {}
    for name, feature in features.items():
        if feature.get("dtype") in ("image", "video"):
            dims = feature["shape"]
            require(len(dims) == 3 and all(map(positive_int, dims)), f"Bad image shape {name}")
            axes = feature.get("names") or ["height", "width", "channels"]
            require(sorted(axes) == ["channels", "height", "width"], f"Unknown axes {name}")
            cameras[name] = [dims[axes.index(k)] for k in ("height", "width", "channels")]
    return cameras


def dense_batch(batch, info, count, previous, episodes, ranges):
    """Try the dense C++ path. Commit results only after the entire batch passes."""
    if native is None or not batch.num_rows or sys.byteorder != "little":
        return None
    # Unusual schemas, nulls and nonstandard dimensions stay on the reference path.
    columns = [batch.column(batch.schema.get_field_index(key)) for key in COLUMNS]
    if any(c.null_count for c in columns):
        return None
    if any(c.type != pa.int64() for c in columns[:3]) or columns[3].type != pa.float32():
        return None
    widths = [len(ranges[k]) for k in VECTORS]
    for i, width in enumerate(widths, 4):
        c = columns[i]
        if width > 4096 or c.type != pa.list_(pa.float32(), width):
            return None
        values = c.values.slice(c.offset * width, len(c) * width)
        if values.null_count:
            return None
        columns[i] = values

    def storage(array):
        size = array.type.bit_width // 8
        start = array.offset * size
        return memoryview(array.buffers()[1])[start:start + size * len(array)]

    length, last = episodes.get(previous, (0, 0.0))
    if last is None or info["total_episodes"] > sys.maxsize:
        return None
    result = native.scan_batch(*map(storage, columns), batch.num_rows, *widths, info["fps"],
                               info["total_episodes"], count, -1 if previous is None else previous,
                               length, last)
    if result is None:
        return None
    updates, state, action = result
    if any(ep != previous and ep in episodes for ep, _, _ in updates):
        return None
    for ep, n, t in updates:
        episodes[ep] = n, t
    for key, bounds in zip(VECTORS, (state, action)):
        for pair, (lo, hi) in zip(ranges[key], bounds):
            pair[0] = lo if pair[0] is None else min(pair[0], lo)
            pair[1] = hi if pair[1] is None else max(pair[1], hi)
    return updates[-1][0]


def scan(root, report):
    info = read_json(root / "meta/info.json")
    cameras = schema(info)
    files = sorted((root / "data").rglob("*.parquet"))
    require(files, f"No Parquet shards under {root / 'data'}")
    features = info["features"]
    ranges = {k: [[None, None] for _ in range(features[k]["shape"][0])] for k in VECTORS}
    episodes = {}
    count = 0
    previous_episode = None
    fingerprint = hashlib.sha256()
    for path in files:
        with path.open("rb") as stream:
            for block in iter(lambda: stream.read(1024 * 1024), b""):
                fingerprint.update(block)
        with pq.ParquetFile(path) as parquet:
            fields = parquet.schema_arrow
            missing = set(COLUMNS) - set(fields.names)
            require(not missing, f"{path.name} missing {sorted(missing)}")
            for key in VECTORS:
                dtype = fields.field(key).type
                require(pa.types.is_list(dtype) or pa.types.is_fixed_size_list(dtype)
                        or pa.types.is_large_list(dtype), f"{key} must be a list")
                expected = pa.type_for_alias(features[key]["dtype"])
                report.compare("vector.dtype", key, str(expected), str(dtype.value_type))
            for batch in parquet.iter_batches(batch_size=4096, columns=list(COLUMNS)):
                completed = dense_batch(batch, info, count, previous_episode, episodes, ranges)
                if completed is not None:
                    previous_episode = completed
                    count += batch.num_rows
                    continue
                for row in batch.to_pylist():
                    ep, frame, t = (row[k] for k in ("episode_index", "frame_index", "timestamp"))
                    where = f"{path.name} row {count} episode {ep} frame {frame}"
                    if type(row["index"]) is not int or row["index"] != count:
                        report.fail("index.global", f"{where} index={row['index']}")
                    count += 1
                    if type(ep) is not int or ep < 0 or ep >= info["total_episodes"]:
                        report.fail("index.episode", where)
                        continue
                    if previous_episode != ep and ep in episodes:
                        report.fail("episode.fragmented", where)
                    previous_episode = ep
                    n, last = episodes.get(ep, (0, None))
                    if type(frame) is not int or frame != n:
                        report.fail("index.frame", f"{where} expected frame {n}")
                    if not finite(t) or t < 0:
                        report.fail("time.invalid", where)
                        t = None
                    elif last is not None:
                        dt = t - last
                        if dt <= 0:
                            report.fail("time.order", where)
                        elif abs(dt * info["fps"] - 1) > 0.5:
                            report.fail("time.cadence", f"{where} interval={dt:.6f}s")
                    episodes[ep] = n + 1, t
                    for key in VECTORS:
                        values = row[key]
                        if not isinstance(values, list) or len(values) != len(ranges[key]):
                            report.fail("vector.width", f"{where} {key}")
                            continue
                        for i, x in enumerate(values):
                            if not finite(x):
                                report.fail("vector.invalid", f"{where} {key}[{i}]")
                                continue
                            lo, hi = ranges[key][i]
                            ranges[key][i] = [x if lo is None else min(lo, x),
                                              x if hi is None else max(hi, x)]
    report.compare("count.frames", "frames", info["total_frames"], count)
    report.compare("count.episodes", "episodes", info["total_episodes"], len(episodes))
    report.data["dataset"] = dict(robot_type=info.get("robot_type"), fps=info["fps"],
                                  frames=count, episodes=len(episodes), shards=len(files),
                                  cameras_hwc=cameras, ranges=ranges,
                                  names={k: features[k].get("names") for k in VECTORS},
                                  episode_lengths={str(k): v[0] for k, v in episodes.items()})
    report.data["checks"].append("dataset")
    return info, cameras, {"info": digest(info), "parquet": fingerprint.hexdigest()}


def policy(config, info, cameras, report):
    """Compare raw, untransformed feature signatures. Never load executable models."""
    inputs, outputs = config["input_features"], config["output_features"]
    require(label(config["type"]) and isinstance(inputs, dict) and isinstance(outputs, dict),
            "Invalid policy feature definitions")
    require(STATE in inputs and set(outputs) == {ACTION}, "Expected state input and action output")
    require(ACTION not in inputs, "Action cannot be an observation input")
    for key, feature in [*inputs.items(), *outputs.items()]:
        shape = feature["shape"]
        require(isinstance(shape, list) and shape and all(map(positive_int, shape)),
                f"Invalid policy shape for {key}")
        if key in VECTORS:
            report.compare("model.type", key, "STATE" if key == STATE else "ACTION", feature["type"])
            report.compare("model.shape", key, shape, info["features"][key]["shape"])
            if feature.get("names") is not None:
                report.compare("model.order", key, feature["names"], info["features"][key].get("names"))
        elif feature["type"] == "VISUAL":
            if key not in cameras:
                report.fail("model.camera_missing", f"Missing {key}, available {sorted(cameras)}")
            else:
                h, w, c = cameras[key]
                report.compare("model.camera_shape", key, shape, [c, h, w])
        else:
            report.fail("model.unsupported", f"Cannot check input {key}")
    if "fps" in config:
        report.compare("model.fps", "fps", config["fps"], info["fps"])
    if "robot_type" in config:
        report.compare("model.robot", "robot_type", config["robot_type"], info.get("robot_type"))
    report.data["policy"] = {"type": config["type"], "inputs": list(inputs)}
    report.data["checks"].append("model_config")


def weights(path, config, report):
    """Inspect selected ACT tensor headers without importing Torch or executing code."""
    require(config["type"].lower() == "act", "Weight checks currently require ACT")
    width, steps = config["dim_model"], config["chunk_size"]
    require(positive_int(width) and positive_int(steps), "Invalid ACT dimensions")
    actions = config["output_features"][ACTION]["shape"][0]
    expected = {"action_head.weight": [actions, width], "action_head.bias": [actions],
                "decoder_pos_embed.weight": [steps, width]}
    fingerprint = hashlib.sha256()
    with Path(path).open("rb") as f:
        prefix = f.read(8)
        length = int.from_bytes(prefix, "little")
        require(0 < length <= 100_000_000, "Invalid Safetensors header length")
        header = f.read(length)
        require(len(header) == length and header.startswith(b"{"), "Invalid Safetensors header")
        table = json.loads(header)
        require(isinstance(table, dict), "Invalid tensor map")
        fingerprint.update(prefix)
        fingerprint.update(header)
        payload = 0
        for part in iter(lambda: f.read(1024 * 1024), b""):
            fingerprint.update(part)
            payload += len(part)
    segments = []
    for key, entry in table.items():
        if key == "__metadata__":
            continue
        a, b = entry["data_offsets"]
        require(type(a) is int and type(b) is int and 0 <= a <= b <= payload,
                f"Invalid tensor offsets for {key}")
        segments.append((a, b))
    end = 0
    for a, b in sorted(segments):
        require(a == end, "Gap or overlap in Safetensors payload")
        end = b
    require(end == payload, "Unexpected Safetensors payload size")
    for name, shape in expected.items():
        matches = [k for k in table if k == name or k.endswith("." + name)]
        if len(matches) != 1:
            report.fail("weights.key", f"Expected one {name}, found {len(matches)}")
            continue
        entry = table[matches[0]]
        report.compare("weights.shape", name, shape, entry["shape"])
        size = {"F64": 8, "F32": 4, "BF16": 2, "F16": 2}.get(entry["dtype"])
        a, b = entry["data_offsets"]
        if size is None or b - a != math.prod(shape) * size:
            report.fail("weights.storage", f"Unexpected dtype or byte count for {name}")
    report.data["checks"].append("act_tensor_headers")
    return fingerprint.hexdigest()


def hardware(rig, calibration, info, cameras, report):
    """Validate a declared position-control rig and LeRobot motor calibration."""
    for key in ("robot_type", "robot_id"):
        require(label(rig[key]), f"Missing hardware {key}")
    require(finite(rig["fps"]) and rig["fps"] > 0, "Invalid rig fps")
    require(type(rig["use_degrees"]) is bool, "use_degrees must be true or false")
    for key in ("robot_type", "fps", "use_degrees"):
        if key in info or key != "use_degrees":
            report.compare("rig." + key, key, info.get(key), rig[key])
    joints = rig["joints"]
    require(isinstance(joints, list) and joints, "Expected an ordered joint list")
    names = [j["name"] for j in joints]
    ids = [j["id"] for j in joints]
    require(all(label(n) and not n.endswith(".pos") for n in names)
            and len(names) == len(set(names)), "Use distinct motor names without .pos")
    require(all(positive_int(i) and i <= 253 for i in ids) and len(ids) == len(set(ids)),
            "Expected distinct motor IDs in 1..253")
    for key in VECTORS:
        report.compare("rig.order", key, info["features"][key].get("names"),
                       [name + ".pos" for name in names])
    report.compare("rig.motors", "calibration names", sorted(names), sorted(calibration))
    for joint in joints:
        name = joint["name"]
        if name not in calibration:
            continue
        motor = calibration[name]
        for key in ("id", "drive_mode", "range_min", "range_max", "homing_offset"):
            require(type(motor[key]) is int, f"Expected integer {name}.{key}")
        report.compare("rig.motor_id", name, joint["id"], motor["id"])
        if motor["range_min"] >= motor["range_max"] or motor["drive_mode"] not in (0, 1):
            report.fail("rig.calibration", f"Invalid range or drive mode on {name}")
        if "action_range" in joint:
            lo, hi = joint["action_range"]
            require(finite(lo) and finite(hi) and lo < hi, f"Invalid action_range for {name}")
            order = info["features"][ACTION].get("names") or []
            if name + ".pos" in order:
                index = order.index(name + ".pos")
                low, high = report.data["dataset"]["ranges"][ACTION][index]
                if low is not None and (low < lo or high > hi):
                    report.fail("rig.action_range", f"{name} recorded [{low}, {high}] "
                                f"outside declared [{lo}, {hi}]")
    devices = set()
    require(isinstance(rig["cameras"], dict), "Expected camera mapping")
    for key, camera in rig["cameras"].items():
        require(label(camera["id"]), f"Missing camera ID for {key}")
        if camera["id"] in devices:
            report.fail("rig.camera_id", f"Repeated camera ID for {key}")
        devices.add(camera["id"])
        require(len(camera["shape"]) == 3 and all(map(positive_int, camera["shape"])),
                f"Invalid camera shape for {key}")
    for key, shape in cameras.items():
        if key not in rig["cameras"]:
            report.fail("rig.camera_missing", key)
        else:
            report.compare("rig.camera_shape", key, shape, rig["cameras"][key]["shape"])
    report.data["hardware"] = {"robot_type": rig["robot_type"], "motors": len(names),
                               "cameras": len(devices), "use_degrees": rig["use_degrees"]}
    report.data["checks"].append("hardware_files")


def differences(old, new, report, path="lock"):
    if isinstance(old, dict) and isinstance(new, dict):
        for key in sorted(old.keys() | new.keys()):
            name = f"{path}.{key}"
            if key not in old or key not in new:
                report.fail("drift", f"{name} added or removed")
            else:
                differences(old[key], new[key], report, name)
    elif old != new or type(old) is not type(new):
        report.fail("drift", f"{path} changed")


def run(args, report):
    info, cameras, dataset = scan(source(args.dataset), report)
    if args.command == "scan":
        return
    model = read_json(source(args.model, model=True))
    policy(model, info, cameras, report)
    checkpoint = weights(args.weights, model, report) if args.weights else None
    if args.command == "model":
        return
    rig = read_json(args.rig)
    calibration = read_json(args.calibration)
    hardware(rig, calibration, info, cameras, report)
    current = {"format": 1, "dataset": dataset, "policy_config": digest(model),
               "checkpoint": checkpoint,
               "rig": rig, "calibration": {k: digest(v) for k, v in calibration.items()}}
    if args.command == "lock" and not report.data["issues"]:
        body = json.dumps(current, sort_keys=True, indent=2, allow_nan=False)
        with Path(args.baseline).open("x", encoding="utf8") as dest:
            dest.write(body + "\n")
        report.data["checks"].append("baseline_created")
    elif args.command == "check":
        differences(read_json(args.baseline), current, report)
        report.data["checks"].append("baseline_compared")


def render(data):
    print(data["status"], "|", ", ".join(data["checks"]) or "input")
    if "dataset" in data:
        d = data["dataset"]
        print(f"{d['robot_type']} | {d['frames']} frames | {d['episodes']} episodes | "
              f"{d['fps']} fps | {len(d['cameras_hwc'])} cameras")
        for i, bounds in enumerate(d["ranges"][ACTION]):
            name = d["names"][ACTION][i] if d["names"][ACTION] else i
            if bounds[0] is not None:
                print(f"  {name}  {bounds[0]:.3f} .. {bounds[1]:.3f}")
    for code, issue in data["issues"].items():
        print(f"{code} ({issue['count']})")
        for example in issue["examples"]:
            print("  " + example)
    rigboop_project.render(data)
    if "hardware" in data and "bus" not in data:
        print("File checks only. No live robot, physical units or safety validation.")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", action="version", version=VERSION)
    parser.add_argument("--engine", action="version", version="C++17 + Python fallback" if native else "Python")
    commands = parser.add_subparsers(dest="command", required=True)
    for name, help_text in [
        ("scan", "Read all numeric frames in a LeRobot dataset"),
        ("model", "Also compare policy inputs and outputs"),
        ("verify", "Also compare hardware profile and calibration"),
        ("lock", "Create a baseline after successful verification"),
        ("check", "Verify and compare against an existing baseline"),
    ]:
        cmd = commands.add_parser(name, help=help_text)
        cmd.add_argument("dataset", help="Local dataset root or hf://owner/dataset[@revision]")
        cmd.add_argument("--json", action="store_true", help="Print machine-readable report")
        if name != "scan":
            cmd.add_argument("--weights", help="Local ACT model.safetensors to inspect and pin")
            cmd.add_argument("--model", required=True, help="config.json, model folder or hf:// ID")
        if name in ("verify", "lock", "check"):
            cmd.add_argument("--rig", required=True, help="Rigboop hardware profile JSON")
            cmd.add_argument("--calibration", required=True, help="LeRobot motor calibration JSON")
        if name in ("lock", "check"):
            cmd.add_argument("--baseline", required=True, help="Baseline lock file")
    rigboop_project.add_commands(commands)
    args = parser.parse_args(argv)
    report = Report()
    try:
        if args.command in {"analyze", "demo", "discover"}:
            rigboop_project.execute(args, report, run, read_json, VERSION)
        else:
            run(args, report)
        code = int(bool(report.data["issues"]))
    except (OSError, ValueError, KeyError, TypeError, IndexError, AttributeError,
            OverflowError, pa.ArrowException) as exc:
        report.fail("input", f"{type(exc).__name__} {exc}")
        code = 2
    report.data["status"] = ("PASS", "FAIL", "ERROR")[code]
    if args.json:
        print(json.dumps(report.data, indent=2, allow_nan=False))
    else:
        render(report.data)
    return code


if __name__ == "__main__":
    sys.exit(main())
