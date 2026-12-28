# RobotLock

**Catch mismatches between a LeRobot recording, a policy and a robot setup before rollout.**

Six joints can line up perfectly while the policy waits for two cameras your recording never had. RobotLock reads the actual Parquet rows, compares model inputs and outputs, and checks a hardware profile against your saved motor calibration. Save the reviewed setup and detect changes on the next run.

[Install](#install) · [Reproduce a real mismatch](#reproduce-a-real-mismatch) · [Check a robot setup](#check-a-robot-setup) · [Motion playground ↗](https://robotlock-playground.vercel.app/)

## Install

Python 3.10 or later. Local checks need PyArrow. The optional Hub extra adds Hugging Face downloads. No GPU, ROS, PyTorch or connected arm required.

```bash
git clone https://github.com/priiyanshuraj/robotlock-motion.git
cd robotlock-motion
python -m venv .venv
source .venv/bin/activate
python -m pip install '.[hub]'
robotlock --version
```

For local files only, use `python -m pip install .` instead. Free for personal noncommercial projects. Company and institutional use, including evaluation, requires a [paid license](LICENSE).

## Reproduce a real mismatch

```bash
DATA=hf://ud-smart-city/lerobot-so-101-manipulations
robotlock scan "$DATA"
robotlock model "$DATA" --model hf://haymanmk/so101_act_policy
```

These are **independent** public artifacts paired deliberately for a negative test. With local copies of the [SO-101 recording](https://huggingface.co/datasets/ud-smart-city/lerobot-so-101-manipulations) and the [ACT config](https://huggingface.co/haymanmk/so101_act_policy/blob/main/config.json), the scan passed and the second command exited 1.

| Evidence | Result |
| --- | --- |
| Numeric data | 5,370 frames, 5 episodes, 30 fps |
| Frames per episode | 1,039 · 989 · 1,143 · 1,085 · 1,114 |
| State and action | 6 values each, both widths match |
| Recorded views | gripper, top, right_side |
| Required views missing | **front**, **wrist** |

This is a mismatch between the two selected files. It says nothing about how that policy performs on its own training data. Use explicit adapters and verify view semantics before remapping cameras.

Hub inputs accept `hf://owner/name@revision`. They fetch metadata, all data Parquet shards and the model config as applicable. Shards can be large. Video files and model weights are excluded. For offline use, replace either ID with a local path. Data stays local during analysis.

## Check a robot setup

Start with the synthetic fixture to see the file formats. It writes two small Parquet shards, a policy config, a profile and a calibration file into a **new** directory. These example values must never be used to drive hardware.

```bash
python make_demo.py demo
robotlock verify demo --model demo/config.json --rig demo/rig.json --calibration demo/calibration.json
```

For your own setup, use a complete local recording with `meta/info.json` and `data/**/*.parquet`. Supply the exported policy directory or its `config.json`. Replace the example calibration with your follower's existing LeRobot calibration JSON. Use the actual values from your deployment for each field in the [example profile generator](make_demo.py).

| Profile field | What to enter |
| --- | --- |
| `robot_type`, `robot_id` | Exact recording type and stable identifier for this arm |
| `fps`, `use_degrees` | Intended policy rate and configured angle mode. This version assumes direct replay at recording rate. |
| `joints` | Ordered list of motor names without `.pos` and numeric IDs. Optional `action_range` is [min, max] in the dataset's action units. |
| `cameras` | Full observation key mapped to a unique device ID string and `shape` in height, width, channels order |

**Lock a reviewed setup once.** Keep the lock private as it contains the hardware profile. RobotLock refuses to overwrite a baseline. Review any proposed replacement separately.

```bash
inputs=(./recording --model ./pretrained_model --rig ./rig.json --calibration ./follower.json)
robotlock lock "${inputs[@]}" --baseline robot.lock.json
robotlock check "${inputs[@]}" --baseline robot.lock.json --json > report.json
```

For a local ACT checkpoint, add `--weights ./pretrained_model/model.safetensors` to both commands. This checks the action head's weight and bias and the decoder position embedding against the config, checks tensor offsets, and pins the file digest. Supported head formats are F16, BF16, F32 and F64. Omit this flag for config-only comparisons.

In a test pipeline, run `check` after exporting a policy or changing a rig. Preserve the JSON report and require exit 0 for this step. **0** means requested checks passed, **1** means mismatch or drift, **2** means incomplete, unsupported or unreadable input. A scan alone only covers dataset checks.

## Coverage and limits

- **Dataset** reads numeric columns in batches. Checks total counts, global and per-episode indices, missing or repeated frames, non-finite values, vector widths and data types. Intervals deviating by more than half a frame from the declared cadence are flagged. Reports per-joint extrema and episode lengths. Expects complete, zero-based LeRobot v2/v3 position recordings in shard order.
- **Policy** compares exported LeRobot state and action signatures and required visual keys, converting recorded image axes to model CHW. Optional feature names are checked when present. No inference, preprocessing, full weight validation or video decoding. Config dimensions alone cannot establish training joint order or units.
- **Hardware** targets single-arm position rigs such as SO-101 with the same named state and action order. Compares motor IDs, validates calibration ranges and drive modes, and checks declared camera shapes. Calibration ticks are separate from recorded action units. The profile is operator-supplied. Device IDs and angle mode are pinned for drift, even when absent from dataset metadata.
- **Baseline** tracks metadata, Parquet bytes, policy config, optional checkpoint, rig fields and per-motor calibration fingerprints. Re-encoding a shard can trigger drift. Protect the baseline independently. A match cannot prove that a device is connected, calibrated correctly or safe to operate.

No robot commands are sent. Use independent physical checks before any deployment.

## Development

```bash
python -m unittest -v
node --test motion.test.cjs
```

The Python suite generates its own Parquet data and small tensor fixtures. Node.js 20+ is only for the separate playground tests.

## Playground

[Open the motion playground on Vercel ↗](https://robotlock-playground.vercel.app/)

Explore how an angular offset changes a two-link arm's tip position. Try the included [paired trace](offset.csv) or import a time-aligned CSV using the same header. The simulation is separate from all RobotLock checks.

## License

[RobotLock Personal Use License](LICENSE) · Source available. Free for private noncommercial personal projects. All organizational and commercial use requires a separate paid license in advance. [Contact the maintainer](https://github.com/priiyanshuraj) for licensing. Third-party datasets and models retain their own terms.
