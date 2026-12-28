"""Project discovery, local live mode and a portable, offline-only GitHub workflow."""
import os
from pathlib import Path

from robotlock_serial import JOINTS, adapters, inspect, local_calibrations, select_port, validate
from robotlock_virtual import FAULTS, demo


def add_commands(commands):
    for name, description in (
        ("analyze", "Find local LeRobot artifacts and run all applicable checks"),
        ("discover", "List possible USB adapters and calibration files without opening ports"),
        ("demo", "Run a synthetic recording and a six-servo serial emulator"),
    ):
        p = commands.add_parser(name, help=description)
        p.add_argument("--json", action="store_true")
        if name == "demo":
            p.add_argument("--fault", choices=FAULTS)
        if name == "analyze":
            p.add_argument("root", nargs="?", default=".", help="Project directory")
            for option in ("dataset", "model", "weights", "rig", "calibration", "baseline"):
                p.add_argument("--" + option, help=f"Explicit {option} path")
            p.add_argument("--live", action="store_true", help="Read a dedicated SO-101 bus")
            p.add_argument("--port", help="Explicit follower serial device, requires --live")
            p.add_argument("--ci", action="store_true", help="Create a GitHub Actions workflow")
            p.add_argument("--require", default="", help="Required checks, separated by commas")


def candidates(root):
    found = {k: [] for k in ("dataset", "model", "rig", "calibration", "baseline")}
    files = {"config.json": "model", "rig.json": "rig", "calibration.json": "calibration",
             "robot.lock.json": "baseline"}
    for base, dirs, names in os.walk(root):
        folder = Path(base)
        dirs[:] = sorted(d for d in dirs if not d.startswith(".") and
                         d not in {"node_modules", "build", "dist", "venv", "__pycache__",
                                   "videos", "wandb", "site-packages"})
        if folder.name == "meta" and "info.json" in names:
            found["dataset"].append(folder.parent)
        for name in sorted(names):
            if name in files:
                found[files[name]].append(folder / name)
    return found


def choose(key, explicit, found):
    if explicit:
        return Path(explicit).expanduser()
    if len(found) > 1:
        raise ValueError(f"Multiple {key} candidates. Specify --{key} PATH. "
                         + ", ".join(str(p) for p in found[:3]))
    return found[0] if found else None


def workflow(root, checks, version):
    expected = ",".join(checks)
    # Only internal check names are substituted. No local paths or calibration values.
    body = f"""name: RobotLock
on: [push, pull_request, workflow_dispatch]
permissions:
  contents: read
jobs:
  preflight:
    runs-on: ubuntu-latest
    timeout-minutes: 15
    steps:
      - uses: actions/checkout@v6
        with:
          persist-credentials: false
          lfs: true
      - uses: actions/setup-python@v6
        with:
          python-version: '3.12'
      - uses: priiyanshuraj/robotlock-motion@v{version}
        with:
          require: '{expected}'
"""
    path = root / ".github/workflows/robotlock.yml"
    if not path.resolve().is_relative_to(root.resolve()):
        raise ValueError("Workflow destination is outside project")
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.exists() and path.read_text(encoding="utf8") == body:
        return path
    with path.open("x", encoding="utf8") as out:
        out.write(body)
    return path


def execute(args, report, run, read_json, version):
    if args.command == "demo":
        return demo(args, report, run, read_json)
    if args.command == "discover":
        report.data["adapters"] = adapters()
        report.data["calibrations"] = [str(p) for p in local_calibrations()]
        report.data["checks"].append("passive_inventory")
        return
    root = Path(args.root).expanduser()
    if not root.is_dir():
        raise ValueError(f"Project not found: {root}")
    if args.port and not args.live:
        raise ValueError("--port requires --live")
    if args.live and (args.ci or os.environ.get("GITHUB_ACTIONS")):
        raise ValueError("Live mode is local only. Run separately from CI.")
    if args.ci and any([args.dataset, args.model, args.weights, args.rig, args.calibration,
                        args.baseline]):
        raise ValueError("Workflow creation needs an unambiguous project without path overrides")
    paths = candidates(root)
    if args.live and not paths["calibration"] and not args.calibration:
        paths["calibration"] = local_calibrations()
    selected = {k: choose(k, getattr(args, k), values) for k, values in paths.items()}
    for key, value in selected.items():
        setattr(args, key, str(value) if value else None)
    if args.model:
        model = Path(args.model)
        if model.is_dir():
            model = model / "config.json"
        checkpoint = model.with_name("model.safetensors")
        if not args.weights and checkpoint.is_file():
            args.weights = str(checkpoint)
    if args.weights and not args.model:
        raise ValueError("Weights require a model config")
    if args.baseline and not (args.dataset and args.model and args.rig and args.calibration):
        raise ValueError("A baseline needs the dataset, model, rig and calibration")
    if args.rig and not (args.model and args.calibration and args.dataset):
        raise ValueError("Rig verification needs the dataset, model and calibration")
    if args.live and not args.calibration:
        raise ValueError("Missing follower calibration. Specify --calibration PATH")
    if args.dataset:
        args.command = ("check" if args.baseline else "verify" if args.rig else
                        "model" if args.model else "scan")
        run(args, report)
    elif not args.live or args.model:
        raise ValueError("No LeRobot dataset. Specify --dataset PATH or try robotlock demo")
    if args.calibration and not args.rig:
        validate(read_json(args.calibration))
        report.data["checks"].append("calibration_file")
    if args.live:
        recorded = report.data.get("dataset")
        if recorded:
            if recorded["robot_type"] not in ("so_follower", "so101_follower"):
                raise ValueError("Live mode supports SO-101 followers only")
            for key, names in recorded["names"].items():
                report.compare("serial.order", key, [j + ".pos" for j in JOINTS], names)
        if not report.data["issues"]:
            inspect(select_port(args.port), read_json(args.calibration), report)
    if not args.live:
        report.data["mode"] = "offline"
    for check in filter(None, args.require.split(",")):
        if check not in report.data["checks"]:
            report.fail("required", f"Missing required check {check}")
    if args.ci and not report.data["issues"]:
        report.data["workflow"] = str(workflow(root, report.data["checks"], version))


def render(data):
    if "adapters" in data:
        print("Possible USB adapters (unverified):", ", ".join(data["adapters"]) or "none")
        print("Follower calibration files:", ", ".join(data["calibrations"]) or "none")
    if "bus" in data:
        bus = data["bus"]
        print(f"{bus['source']} | {len(bus['motors'])}/6 STS3215 motors read")
    if "workflow" in data:
        print("Workflow ready:", data["workflow"])
    if data.get("mode") == "offline" and "hardware" not in data:
        print("Offline checks only. Use --live locally for an SO-101 calibration read.")
