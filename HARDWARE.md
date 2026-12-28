# From the controller to a pull request

Rigboop 1.1.0 has three independent entry points. Run the native monitor on your controller output, use an optional direct device adapter, or verify a reviewed deployment folder in CI. None of these paths sends motion or calibration commands.

## 1. Monitor a real controller

Describe the joints you expect once. Export a draft with **Export hardware profile** in [Studio](https://rigboop.vercel.app/robot), or create `profile.json` by hand. This small example is synthetic. Use the actual units, timings and reviewed limits for your station. A URDF alone does not describe a complete operating envelope.

```json
{
  "schema": "rigboop.feedback.1",
  "asset": "assembly-04",
  "min_samples": 3,
  "max_gap_ms": 60,
  "joints": [
    {"name":"turn","unit":"rad","continuous":true,"max_speed":2},
    {"name":"lift","unit":"m","min":0,"max":0.5,"max_speed":0.4}
  ]
}
```

Read a controller export. The first column is seconds. Use plain decimal CSV with no quoting. Supply all axes once, in any order. Positions use the profile units and speed is expressed per second. Each axis supports rad, deg, m, mm or ticks. For continuous joints, supply unwrapped readings. Studio expects radians and metres.

```csv
time_s,lift,turn
0,0.100,0.02
0.05,0.105,0.05
0.10,0.110,0.07
```

```sh
rigboop monitor profile.json --input measured.csv --json > feedback.json
```

For a controller SDK, emit JSON Lines on standard output and pipe into `rigboop monitor profile.json`. The optional asset and unit fields must match when present. Set `fault` to true to report controller errors. Use acquisition timestamps in seconds. Avoid logging diagnostic text to stdout.

```json
{"asset":"assembly-04","time_s":0,"name":["turn","lift"],"position":[0.02,0.10],"unit":["rad","m"],"fault":false}
{"time_s":0.05,"name":["lift","turn"],"position":[0.105,0.05]}
{"time_s":0.10,"name":["lift","turn"],"position":[0.11,0.07]}
```

The CLI evaluates a bounded observation window and reports at EOF. An incomplete window or stalled stdin returns exit 2. The default input timeout is 5000 ms, adjustable with `--timeout-ms`. Files are limited to 64 MB, streams to 1 million samples and each record to 1 MiB. The monitor checks inter-sample timing and finite differences. It cannot infer sensor accuracy, absolute clock freshness or peaks between samples. It is unsuitable as a real-time safety controller.

### ROS 2

On the existing ROS 2 machine, source the workspace that provides rclcpp, sensor_msgs and ament_cmake. Build the optional [C++ subscriber](ros2_feedback.cpp) from this checkout. It subscribes to one JointState topic, uses header timestamps, preserves the initial name order, and stops after the requested sample count. It needs a complete joint set in every message, with radians for rotary joints and metres for linear joints. Remap the topic for your controller.

```bash
set -o pipefail
cmake -S . -B build/ros2 && cmake --build build/ros2
build/ros2/rigboop-ros2 /joint_states 300 \
  | tee measured.csv | rigboop monitor profile.json
```

The core binary has no Python or ROS dependency. The C++ subscriber requires a ROS 2 installation. It does not publish control messages. Only the position conversion layer has been tested here, using simulated messages. Test clock semantics and topic compatibility on your system. Generic SDKs can write the same CSV or JSONL without ROS.

### Optional direct adapter for Feetech STS3215

Only for a secured, stationary SO-101 follower with the correct dedicated adapter, reviewed calibration and no active controller. Have the responsible operator verify the setup and isolation first. Opening a serial port can affect control lines. The adapter is tested on pseudo-terminals only. Never rely on a successful read as permission to energize or operate equipment.

```sh
rigboop discover
rigboop probe --asset bench-01 --port /dev/ttyACM0 --calibration calibration.json --json > readback.json
```

Use the correct USB/ACM port, preferably its stable /dev/serial/by-id path. The operator supplies the asset ID. Rigboop does not authenticate it. The probe reads model, range, configured voltage and temperature limits, homing offset, operating mode, torque state, current position, raw voltage and temperature, and motion flag at IDs 1–6. The [register reference](https://github.com/huggingface/lerobot/blob/v0.4.4/src/lerobot/motors/feetech/tables.py) is model specific. A nonzero torque, movement or operating mode register is a mismatch for this stationary check. Device limits are a diagnostic reference only.

To compare repeat readings at the same independently secured fixture, add `--reference previous.json --max-ticks N`. Select N using your own acceptance procedure. Use the same asset label and reviewed calibration. The difference is in raw ticks, with no wrap correction. This does not measure physical alignment. The six reads per motor happen sequentially. The adapter does not broadcast, command motion or change any registers. Use offline reports in CI.

## 2. Review the motion

Run `rigboop studio` in an empty directory. Open the generated `rigboop-studio.html` in a modern browser. No server, CDN or GPU is required. Review the exact expanded URDF, local STL files, fixture and motion. The viewer also runs at [My robot](https://rigboop.vercel.app/robot). All file processing stays in the browser.

1. Choose **Open URDF** with the model and STL assets together. Check every omitted link in **Geometry coverage**. The simplified collision checker handles supported triangle meshes, boxes, spheres and cylinders. It excludes directly connected links by default. Select **Include adjacent links** when needed.
2. Load the intended positions from CSV, or teach poses. Set the optional workcell box. Click **Scan motion**. The viewer samples at intervals of at most 2 degrees or 2 mm of joint travel, capped at 25,000 samples. Open meshes, approximations, unmodelled objects and contacts between samples can invalidate a result.
3. Compare measured encoder positions against the plan using **Compare measured motion**. Synchronize both captures first. Times are relative to each first sample. The comparison requires equal durations. For hardware-specific checks, add the optional serial JSON and calibration file.
4. Enter asset, revision and reviewer. Reference the supporting records and resolve open issues. Download **Motion CSV** and **Download evidence**. The equipment ID in your profile must match the asset field.
5. Keep the real inputs and exports in a restricted release directory. Treat hardware reports, motion and documents as confidential. Never commit them to a public repository.

## 3. Catch a deployment that differs from the review

The problem is a reviewed path paired with the wrong geometry, measurements or hardware records. The gate compares the files about to be deployed with an independently pinned review. Run the check on the exact immutable job inputs used by the deployment. Protect the workflow and profiles separately from the candidate change.

| Flat directory entry | Required when |
| --- | --- |
| robot.urdf, rigboop-evidence.json, motion.csv | Always. Use the exported Motion CSV in reviewed joint order |
| Each referenced STL and evidence attachment under its original basename | The export references those bytes |
| measured.csv | Measured tracking is recorded or required |
| calibration.json and readback.json | Serial evidence is recorded or required |

The reviewer checks the actual artifacts and stores the lowercase SHA-256 of the reviewed evidence JSON in a protected variable. Never calculate the trusted pin from a pull request in the verification job. A digest binds bytes, it does not authenticate the reviewer, controller, documents or measurements.

```sh
rigboop gate ./cell --pin "$REVIEW_SHA256" --profile /trusted/profile.json \
  --require feedback,tracking,adjacent --max-mm 2 --max-deg 1 --max-age-hours 24
```

Thresholds above illustrate syntax only. Set them independently for the task. A profile requests a fresh native check of the measured CSV. Specify both relevant tracking thresholds. The scan, tracking peaks and review statuses are taken from the pinned export. The CLI verifies the planned positions against the exported frames, but does not repeat 3D geometry calculations. It rejects samples, missing coverage, incomplete scans, reported contacts, missing velocity limits, motion changes, open actions and file mismatches.

| Requirement | Additional check |
| --- | --- |
| feedback | Run the native measured CSV checks using the trusted profile |
| tracking | Require measured CSV, joint errors and corresponding thresholds |
| adjacent | Require that the scan included adjacent links |
| collision-only | Disallow fallback to visual geometry |
| serial | Compare the readback and reviewed SO-101 settings, rejecting virtual reports |
| probe | Also require stationary telemetry and matching asset and calibration |
| records | Require six reviewed categories with hashed local documents |

The optional age check covers the evidence export and the probe timestamp if present. It cannot date an unauthenticated recording. The records register is a review aid. A qualified assessor must evaluate the installation and requirements. No pass authorizes robot operation.

### Exercise CI without a robot

```sh
rigboop example-cell /tmp/slide-review
rigboop gate /tmp/slide-review --pin 470cfdbc1e5e1a80ed49d80584c91bec1839e91580322b56ab0d3b20fb7a8d1d --require adjacent,collision-only
```

The example is synthetic. Changing the last position in motion.csv produces `gate.motion` and exit 1. Requiring feedback or probe evidence also blocks the example. Use only the recorded pin for this exact fixture.

### GitHub Actions

Use a trusted action revision and trusted workflow. Supply restricted inputs through an appropriate job, outside untrusted code execution. The action expects a Linux x86-64 runner. It never opens a serial port.

```yaml
- uses: priiyanshuraj/rigboop@v1.1.0
  with:
    mode: gate
    root: ./cell
    pin: ${{ vars.REVIEW_SHA256 }}
    profile: /trusted/profile.json
    gate-require: feedback,tracking,adjacent
    max-mm: '2'
    max-deg: '1'
    max-age-hours: '24'
```

For feedback checks alone, set `mode: monitor`, `root: ./measured.csv` and `profile: /trusted/profile.json`. The default mode retains LeRobot preflight. Exit 0 means the listed checks passed, 1 means a mismatch, 2 means the inputs or operation were invalid. Use `--json` for diagnostics or `--markdown` for redacted summaries.

### Build notes

The offline viewer packages its modules using make-studio.sh. The distribution includes Three.js 0.170.0 and a bundled MeshBVH export from three-mesh-bvh 0.8.3 under their respective licenses. See [Three.js](THREE-LICENSE.txt) and [MeshBVH](BVH-LICENSE.txt). The CLI and review tools follow the repository [license](LICENSE).
