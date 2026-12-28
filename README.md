# Rigboop

**Check a LeRobot project before your next rollout.** One command finds the dataset, policy, weights and robot files in your working directory. Run the same checks on pull requests. On a dedicated SO-101 follower, compare saved calibration with servo registers.

[Try without hardware](#try-without-hardware) · [Connect a project](#connect-a-project) · [Live checks](#live-so-101-checks) · [GitHub Actions](#github-actions) · [Playground ↗](https://rigboop.vercel.app/)

## Connect a project

From your project directory, run this with [uv](https://docs.astral.sh/uv/) and Git installed.

```bash
uvx --from git+https://github.com/priiyanshuraj/rigboop.git@v0.4.1 rigboop analyze --ci
```

This analyzes local files and writes `.github/workflows/rigboop.yml` after a passing run. Review and commit that file to enable CI. Omit `--ci` for a read-only project scan. For repeated use, install once in a Python 3.10+ environment.

```bash
python -m pip install 'git+https://github.com/priiyanshuraj/rigboop.git@v0.4.1'
rigboop analyze
```

- Discovery looks for a LeRobot root with `meta/info.json`, policy `config.json`, adjacent `model.safetensors`, `rig.json`, `calibration.json` and `robot.lock.json`. A dataset alone runs the dataset scan. The first output line names the checks performed.
- Multiple candidates require explicit paths, e.g. `rigboop analyze --dataset ./recording --model ./checkpoint`. For these projects, use an explicit command in CI. Discovery skips hidden directories, virtual environments, videos and common build folders.
- A policy and a rig are optional. A rig check needs a model and calibration. An unpaired calibration file receives a structural SO-101 check. Missing inputs to a requested check fail the run.
- Use `--json` for automation. Exit 0 means the listed checks passed, 1 means a mismatch and 2 means incomplete input or communication failure. Do not treat partial coverage as approval to operate.

**Source available under the [personal-use license](LICENSE).** Organizational and commercial use, including internal evaluation and CI, requires a paid license in advance.

## Try without hardware

```bash
uvx --from git+https://github.com/priiyanshuraj/rigboop.git@v0.4.1 rigboop demo
```

On Linux, macOS or WSL this generates a tiny synthetic Parquet recording and opens a pair of virtual serial terminals. The actual serial client requests three register blocks from each of six emulated motors. The peer returns binary status packets. The demo never opens physical adapters.

After installation, try `rigboop demo --fault offset`. The elbow should fail with an expected offset of 0 and an observed offset of 7. Try `limit`, `model`, `checksum`, `status`, `wrong-id`, `short` or `timeout` for other failures. The separate [visual playground](https://rigboop.vercel.app/) illustrates geometry only.

## Live SO-101 checks

```bash
rigboop discover
rigboop analyze --live
```

`discover` lists common USB serial bridges and saved follower calibrations without opening ports. A bridge does not identify an arm. Only use live mode on a stationary, secured SO-101 follower with a dedicated adapter, no active controller and known wiring. Disconnect unrelated serial devices or select the known port explicitly. Opening a serial port can affect control lines on some adapters.

Live mode selects exactly one matching adapter or stops. Use `rigboop analyze --live --port /dev/ttyACM0 --calibration ./follower.json` to resolve ambiguity. It looks for project calibration first, then the LeRobot calibration cache under `robots/so_follower` or `robots/so101_follower`. It honors `HF_LEROBOT_CALIBRATION` and `HF_LEROBOT_HOME`. An empty directory with a known calibration works for a bus-only check.

| Live coverage | Details |
| --- | --- |
| Bus | Feetech STS3215, model 777, standard SO-101 motor IDs 1–6, 1 Mbps |
| Read requests | Model number at 3, min/max position limits at 9 and 11, signed homing offset at 31 |
| Differences | Reports joint names and expected vs observed register values |
| Errors | Rejects wrong IDs, incomplete packets, invalid checksums and servo error status |
| Boundaries | No torque, motion or register-write instructions. No physical angle measurement, drive-mode readback, mechanical alignment or live camera validation. |

This release has been exercised against virtual serial ports. Physical adapter timing, servo firmware variants and a real arm remain unverified. A matching register dump cannot prove that a joint is mechanically aligned or safe to move. Compare with the [LeRobot SO-101 instructions](https://huggingface.co/docs/lerobot/main/en/so101) before using hardware.

## GitHub Actions

Upgrading from v0.4.0? Replace the previous action reference with `priiyanshuraj/rigboop@v0.4.1` and change CLI calls to `rigboop`. Keep only one preflight workflow to avoid running checks twice.

`rigboop analyze --ci` creates a hosted Ubuntu workflow with read-only repository permissions. It records the names of successful offline checks so dropping a model or calibration cannot silently reduce required coverage. It never writes calibration data, local paths or secrets to the workflow, and refuses to replace customized workflows. The runner must have the same required artifacts after checkout. Keep private data out of Git and supply fixtures or a controlled artifact retrieval step when needed.

To reuse the [composite action](action.yml) in an existing Ubuntu job after checkout and Python setup, add this step.

```yaml
- uses: priiyanshuraj/rigboop@v0.4.1
  with:
    root: ./training-run
    require: dataset,model_config,hardware_files
```

The action installs Rigboop in the job's Python environment. Live mode is disabled in GitHub Actions. The [repository workflow](.github/workflows/ci.yml) tests the action and serial emulator with synthetic data.

## Install

For development or Hugging Face imports, clone this repository and install the Hub extra. No GPU or ROS required.

```bash
git clone https://github.com/priiyanshuraj/rigboop.git
cd rigboop
python -m venv .venv
source .venv/bin/activate
python -m pip install '.[hub]'
rigboop --version
```

## Reproduce a real mismatch

```bash
DATA=hf://ud-smart-city/lerobot-so-101-manipulations
rigboop scan "$DATA"
rigboop model "$DATA" --model hf://haymanmk/so101_act_policy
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
rigboop verify demo --model demo/config.json --rig demo/rig.json --calibration demo/calibration.json
```

For your own setup, use a complete local recording with `meta/info.json` and `data/**/*.parquet`. Supply the exported policy directory or its `config.json`. Replace the example calibration with your follower's existing LeRobot calibration JSON. Use the actual values from your deployment for each field in the [example profile generator](make_demo.py).

| Profile field | What to enter |
| --- | --- |
| `robot_type`, `robot_id` | Exact recording type and stable identifier for this arm |
| `fps`, `use_degrees` | Intended policy rate and configured angle mode. This version assumes direct replay at recording rate. |
| `joints` | Ordered list of motor names without `.pos` and numeric IDs. Optional `action_range` is [min, max] in the dataset's action units. |
| `cameras` | Full observation key mapped to a unique device ID string and `shape` in height, width, channels order |

**Lock a reviewed setup once.** Keep the lock private as it contains the hardware profile. Rigboop refuses to overwrite a baseline. Review any proposed replacement separately.

```bash
inputs=(./recording --model ./pretrained_model --rig ./rig.json --calibration ./follower.json)
rigboop lock "${inputs[@]}" --baseline robot.lock.json
rigboop check "${inputs[@]}" --baseline robot.lock.json --json > report.json
```

For a local ACT checkpoint, add `--weights ./pretrained_model/model.safetensors` to both commands. This checks the action head's weight and bias and the decoder position embedding against the config, checks tensor offsets, and pins the file digest. Supported head formats are F16, BF16, F32 and F64. Omit this flag for config-only comparisons.

In a test pipeline, run `check` after exporting a policy or changing a rig. Preserve the JSON report and require exit 0 for this step. **0** means requested checks passed, **1** means mismatch or drift, **2** means incomplete, unsupported or unreadable input. A scan alone only covers dataset checks.

## Coverage and limits

- **Dataset** reads numeric columns in batches. Checks total counts, global and per-episode indices, missing or repeated frames, non-finite values, vector widths and data types. Intervals deviating by more than half a frame from the declared cadence are flagged. Reports per-joint extrema and episode lengths. Expects complete, zero-based LeRobot v2/v3 position recordings in shard order.
- **Policy** compares exported LeRobot state and action signatures and required visual keys, converting recorded image axes to model CHW. Optional feature names are checked when present. No inference, preprocessing, full weight validation or video decoding. Config dimensions alone cannot establish training joint order or units.
- **Hardware** targets single-arm position rigs such as SO-101 with the same named state and action order. Compares motor IDs, validates calibration ranges and drive modes, and checks declared camera shapes. Calibration ticks are separate from recorded action units. The profile is operator-supplied. Device IDs and angle mode are pinned for drift, even when absent from dataset metadata.
- **Baseline** tracks metadata, Parquet bytes, policy config, optional checkpoint, rig fields and per-motor calibration fingerprints. Re-encoding a shard can trigger drift. Protect the baseline independently. A baseline match alone cannot establish physical calibration or safety.

Only explicit local live mode sends register reads to a physical device. Use independent physical checks before deployment.

## Development

```bash
python -m unittest -v
node --test motion.test.cjs
```

The Python suite generates its own Parquet data and small tensor fixtures. Node.js 20+ is only for the separate playground tests.

## Playground

[Open the motion playground on Vercel ↗](https://rigboop.vercel.app/)

Explore how an angular offset changes a two-link arm's tip position. Try the included [paired trace](offset.csv) or import a time-aligned CSV using the same header. The simulation is separate from all Rigboop checks.

## License

[Rigboop Personal Use License](LICENSE) · Source available. Free for private noncommercial personal projects. All organizational and commercial use requires a separate paid license in advance. [Contact the maintainer](https://github.com/priiyanshuraj) for licensing. Third-party datasets and models retain their own terms.
