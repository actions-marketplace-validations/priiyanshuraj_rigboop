![Rigboop · Preflight checks for LeRobot](rigboop.svg)

<p align="center">
  <a href="https://github.com/priiyanshuraj/rigboop/actions/workflows/ci.yml"><img alt="Rigboop CI" src="https://github.com/priiyanshuraj/rigboop/actions/workflows/ci.yml/badge.svg?branch=main"></a>
  &nbsp; <a href="https://github.com/priiyanshuraj/rigboop/releases/latest">Latest release</a>
  &nbsp; · &nbsp; <a href="#quickstart">Quickstart</a>
  &nbsp; · &nbsp; <a href="#github-actions">GitHub Actions</a>
  &nbsp; · &nbsp; <a href="https://rigboop.vercel.app/">Playground ↗</a>
  &nbsp; · &nbsp; <a href="LICENSE">License</a>
</p>

**Will this policy work with the files and robot setup I have?** Six joint dimensions can match perfectly while the policy expects a wrist camera your recording never had. Rigboop catches that mismatch before you start a rollout.

Run it locally or in a pull request. It reads LeRobot Parquet rows, exported policy files and saved calibration. No GPU, ROS or connected arm is needed for the offline checks.

## Quickstart

### Try a broken robot without owning one

With [uv](https://docs.astral.sh/uv/) and Git on Linux, macOS or WSL, run one command.

```bash
uvx --from git+https://github.com/priiyanshuraj/rigboop.git@v0.4.2 rigboop demo --fault offset
```

A virtual SO-101 follower replies to the real serial client. We changed the elbow offset by seven ticks. Look for these lines in the report.

```text
serial.homing_offset (1)
  elbow_flex expected 0, found 7
virtual | 6/6 STS3215 motors read
```

**Exit 1 is intentional.** Remove `--fault offset` and the same test should pass. Both runs use a temporary recording and virtual ports.

### Check your own project

Run these two commands from your project directory in a Python 3.10+ environment with Git installed.

```bash
python -m pip install 'git+https://github.com/priiyanshuraj/rigboop.git@v0.4.2'
rigboop analyze
```

Start with a single dataset. Rigboop discovers additional files as you add them. **Read the first output line** to see exactly which checks ran. A dataset-only pass tells you nothing about a missing policy or a disconnected arm.

| What you have | What Rigboop checks | Command |
| --- | --- | --- |
| A recording | Frame counts, indices, timestamps, invalid values and joint ranges | `rigboop scan ./recording` |
| A recording and a policy | State and action dimensions, camera names and shapes | `rigboop model ./recording --model ./policy` |
| A complete project | All discovered inputs, including a rig, calibration and any baseline | `rigboop analyze` |
| A reviewed setup | Changes to files, motor calibration and device IDs | [Create a baseline](#catch-drift) |
| A dedicated SO-101 follower | Saved offsets and position limits versus servo registers | [Read the live checks guide](#live-so-101-checks) |
| A pull request | The checks you require on every revision | `rigboop analyze --ci` |

## A real mismatch

We paired two independent public artifacts as a negative test. The [SO-101 dataset](https://huggingface.co/datasets/ud-smart-city/lerobot-so-101-manipulations) passed its numeric scan. The [ACT policy config](https://huggingface.co/haymanmk/so101_act_policy/blob/main/config.json) then failed the camera check.

| Check | Recording | Policy | Result |
| --- | --- | --- | --- |
| Numeric frames | 5,370 across 5 episodes at 30 fps | — | Pass |
| State / action width | 6 / 6 | 6 / 6 | Pass |
| Camera inputs | `gripper`, `top`, `right_side` | `front`, `wrist` | **2 missing** |

**Next step** · Check which physical views the policy was trained on. Renaming a camera key cannot change its viewpoint. This result applies only to the selected pairing.

<details>
<summary><strong>Reproduce the comparison from Hugging Face</strong></summary>

Install the optional Hub extra and run the two checks. The second command should exit 1 with `model.camera_missing` for these revisions.

```bash
python -m pip install 'rigboop[hub] @ git+https://github.com/priiyanshuraj/rigboop.git@v0.4.2'
DATA=hf://ud-smart-city/lerobot-so-101-manipulations
rigboop scan "$DATA"
rigboop model "$DATA" --model hf://haymanmk/so101_act_policy
```

Use `hf://owner/name@revision` to pin inputs. The Hub adapter requests dataset metadata, data Parquet shards and model config as applicable. Shards can be large. It skips separate videos and model weights. Use local paths for offline runs.

</details>

## Connect your files

`analyze` searches the current directory or the project root you supply. No central service or project manifest is required.

| Input | Discovery rule | When to supply it |
| --- | --- | --- |
| Dataset | `meta/info.json` and `data/**/*.parquet` | Required for offline analysis |
| Policy | `config.json` with LeRobot input and output features | Compare state, actions and required views |
| ACT weights | `model.safetensors` beside the config | Check selected tensor dimensions and byte ranges |
| Hardware profile | `rig.json` | Compare device IDs, joint order and camera shapes |
| Calibration | `calibration.json` | Required with a rig. Without a rig, validates the standard SO-101 file structure |
| Baseline | `robot.lock.json` | Detect drift against a reviewed setup |

If multiple candidates exist, choose paths explicitly. The example assumes one recording and one exported model.

```bash
rigboop analyze --dataset ./recording --model ./policy
```

<details>
<summary><strong>Build a sample project and inspect the hardware profile</strong></summary>

From a repository checkout after installation, generate a new directory with two synthetic Parquet shards, a policy config, a rig and a calibration file.

```bash
python make_demo.py example
rigboop analyze example
```

Open `example/rig.json` as a template. Replace every example value before comparing with a real setup. Keep actual calibration and baselines private. Never use synthetic values to configure hardware.

| Profile field | Expected value |
| --- | --- |
| `robot_type`, `robot_id` | Recording type and stable arm identifier |
| `fps`, `use_degrees` | Policy rate for direct replay and configured angle mode |
| `joints` | Ordered motor names without `.pos` and numeric IDs. Optional `action_range` uses the recording's action units |
| `cameras` | Full observation keys with unique ID strings and shapes in height, width, channels order |

The rig check requires a model config, a dataset and saved calibration. The rig describes your deployment. Identical array widths alone cannot prove matching joint order or units.

</details>

<details>
<summary><strong>Supported data and model formats</strong></summary>

- **LeRobot v2/v3** · Complete, zero-based recordings in shard order with `index`, `episode_index`, `frame_index`, `timestamp`, `observation.state` and `action`. Intervals more than half a frame away from the declared cadence are flagged.
- **Policy config** · LeRobot state and visual inputs with one action output. Recorded image axes are converted to channels-first order. Extra required inputs that Rigboop cannot check are reported. No video decoding, preprocessing or inference runs.
- **ACT checkpoints** · The optional `--weights` check reads Safetensors offsets, action head weight and bias, and decoder position embedding. Supported head formats are F16, BF16, F32 and F64. The remaining model tensors are outside this shape check. For a config-only check, use `rigboop model` without `--weights`.
- **Hardware profiles** · Single-arm position control with matching named state and action order. Hardware tick values are separate from recorded action units.

</details>

## Catch drift

After reviewing the files, capture the setup once. Run `check` again after exporting a new policy, changing a camera or recalibrating an arm.

```bash
inputs=(./recording --model ./policy --rig ./rig.json --calibration ./calibration.json)
rigboop lock "${inputs[@]}" --baseline robot.lock.json
rigboop check "${inputs[@]}" --baseline robot.lock.json --json > report.json
```

This Bash example pins the metadata, Parquet bytes, policy config, rig fields and per-motor calibration fingerprints. If your policy directory has a checkpoint, add `--weights ./policy/model.safetensors` to the array to track it too. Re-encoding a shard can change the fingerprint. Rigboop refuses to overwrite a lock. Review changes before replacing it.

## GitHub Actions

Run `rigboop analyze --ci` at the root of an unambiguous project. After a passing check, review and commit the generated `.github/workflows/rigboop.yml`. It records the required checks so a missing file cannot silently reduce coverage.

Already have an Ubuntu job? After checkout and Python setup, add the [composite action](action.yml).

```yaml
- uses: priiyanshuraj/rigboop@v0.4.2
  with:
    root: ./training-run
    require: dataset,model_config,hardware_files
```

The runner needs the required files. Use fixtures or a controlled download step for private data. For multiple models or datasets, run explicit CLI commands in your job. The generated workflow uses read-only repository permissions. Live serial checks are disabled on GitHub Actions.

| Exit | Meaning | What to do |
| --- | --- | --- |
| `0` | Requested checks passed | Confirm the list of checks covers your use case |
| `1` | Mismatch, missing required check or drift | Inspect the issue code and examples |
| `2` | Invalid input, unsupported format or communication failure | Check paths, schema and connection before retrying |

Add `--json` to a check for structured output. Each issue includes a count and up to three examples. Use `rigboop analyze --help` for path overrides and `--require`.

## Live SO-101 checks

> [!WARNING]
> The serial client has been tested with virtual ports only. Matching registers cannot establish mechanical alignment or safe motion. Use a secured, stationary follower with known wiring, a dedicated adapter and no active controller. Opening a port can affect control lines.

`rigboop discover` lists possible USB adapters and saved calibrations without opening a port. A USB bridge alone cannot identify a robot.

<details>
<summary><strong>Read registers on a dedicated follower</strong></summary>

After identifying the correct adapter and calibration, select them explicitly.

```bash
rigboop analyze --live --port /dev/ttyACM0 --calibration ./follower.json
```

For a bus-only check, run in an empty directory with the calibration path outside it. Without `--port`, live mode requires exactly one matching adapter. Calibration discovery checks the project first and then the LeRobot cache under `robots/so_follower` or `robots/so101_follower`. It honors `HF_LEROBOT_CALIBRATION` and `HF_LEROBOT_HOME`.

The client sends three addressed reads to each Feetech STS3215 motor at 1 Mbps, using IDs 1–6. It checks model 777, position limits and signed homing offset. It rejects incorrect IDs, truncated packets, checksum errors and servo error replies. It sends no register writes, torque changes or motion commands. It does not verify live cameras, drive mode or physical joint angles.

See the [LeRobot SO-101 guide](https://huggingface.co/docs/lerobot/main/en/so101) for hardware setup.

</details>

## Under the hood

The [C++17 scanner](scan.cpp) reads dense Arrow buffers directly. The [Python CLI](rigboop.py) handles project discovery, file loading and reporting. Unsupported layouts, nulls and suspect batches go through the reference scanner for detailed diagnostics. Installations without a working compiler can use the Python fallback. Run `rigboop --engine` to check your build.

<details>
<summary><strong>Benchmark, tests and development with GitNexus</strong></summary>

On one local run of the 5,370-frame recording above, the median warm scan took **2.54 ms with C++ enabled** and **47.30 ms with Python alone**. These are 11 in-process runs per path including Parquet reads and hashing, excluding installation, downloads and CLI startup. Results depend on the machine and data layout. The benchmark compares reports and fingerprints on every run.

```bash
git clone https://github.com/priiyanshuraj/rigboop.git
cd rigboop
python -m pip install -e .
rigboop --engine
python -m unittest -v
node --test motion.test.cjs
python benchmark.py /path/to/local/recording
```

Use a C++17 compiler for the benchmark and native parity tests. Set `RIGBOOP_PURE_PYTHON=1` during installation to skip native compilation. Node.js 20+ is used for the playground tests. The virtual arm also supports `limit`, `model`, `timeout`, `checksum`, `status`, `wrong-id` and `short` faults.

To inspect callers before changing the scanner, run [GitNexus](https://github.com/abhigyanpatwari/GitNexus) from the repository root. Its index stays local and is excluded from version control.

```bash
npx gitnexus@1.6.12 analyze --index-only
npx gitnexus@1.6.12 impact scan --file rigboop.py --include-tests
```

</details>

---

[Open the motion playground](https://rigboop.vercel.app/) to explore how joint offsets affect a two-link arm. This separate visualization uses synthetic or imported angles. · [License](LICENSE)
