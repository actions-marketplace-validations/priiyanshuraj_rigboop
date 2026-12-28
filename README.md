![Rigboop · Robot hardware preflight](rigboop.svg)

<p align="center">
  <a href="https://github.com/priiyanshuraj/rigboop/actions/workflows/ci.yml"><img alt="Rigboop CI" src="https://github.com/priiyanshuraj/rigboop/actions/workflows/ci.yml/badge.svg?branch=main"></a>
  &nbsp; <a href="https://github.com/priiyanshuraj/rigboop/releases/tag/v1.1.0"><strong>Download v1.1</strong></a>
  &nbsp; · &nbsp; <a href="#quickstart">Quickstart</a>
  &nbsp; · &nbsp; <a href="#github-actions">GitHub Actions</a>
  &nbsp; · &nbsp; <a href="https://rigboop.vercel.app/">Website ↗</a>
  &nbsp; · &nbsp; <a href="https://rigboop.vercel.app/playground">Playground ↗</a>
  &nbsp; · &nbsp; <a href="CHANGELOG.md">Changelog</a>
</p>

**Check the feedback from a physical robot and catch changes between review and deployment.**

Rigboop reads joint positions from your controller. It flags missing axes, timing gaps, controller faults, limit violations and unexpected speed. Run it on the robot PC or check a captured log in CI. One native Linux x86-64 binary. No cloud account, Python or ROS needed for the core CLI. The optional ROS 2 subscriber is C++17 too.

[Hardware setup](HARDWARE.md) · [Review my robot](https://rigboop.vercel.app/robot) · [Deployment checks](HARDWARE.md#3-catch-a-deployment-that-differs-from-the-review)

**40-second demo** · See why a simulated arm still fails preflight after the collision is fixed.

https://github.com/user-attachments/assets/fbebc04e-193f-4524-b4fd-d82705486de6

## Quickstart

Install the checksum-verified release into `~/.local/bin`.

```sh
curl -fsSL https://raw.githubusercontent.com/priiyanshuraj/rigboop/v1.1.0/install.sh | sh
~/.local/bin/rigboop monitor profile.json --input measured.csv
```

Use a [hardware profile](HARDWARE.md#1-monitor-a-real-controller) with your controller's joint names, units, bounds, speed limits and sample timing. Adapt the [example profile](example-profile.json) or export a draft from [your URDF](https://rigboop.vercel.app/robot). Review it before use. The CSV starts with `time_s` and a column for each named joint. To read a bounded live stream, omit `--input` and pipe CSV or JSON Lines to stdin.

| Your hardware workflow | Start here |
| --- | --- |
| Any controller with named position feedback | `rigboop monitor profile.json --input measured.csv` |
| ROS 2 with JointState | [Read-only topic subscriber](HARDWARE.md#ros-2) |
| Dedicated SO-101 follower | [Read servo telemetry and compare a fixture](HARDWARE.md#optional-direct-adapter-for-feetech-sts3215) |
| Compare measured motion with a plan and inspect collisions | `rigboop studio` writes a local browser app |
| Check artifacts against an independently reviewed deployment | `rigboop gate ./cell --pin "$REVIEW_SHA256"` |
| LeRobot recording and policy | `rigboop analyze ./project` |

The monitor is vendor-independent at the feedback interface. Direct USB support is limited to the listed adapter. Measurements and exported review records cannot establish safe motion or certify an installation. No physical robot was used during release testing.

<details>
<summary><strong>Try a hardware-free example</strong></summary>

```sh
export PATH="$HOME/.local/bin:$PATH"
rigboop demo --fault offset
```

```text
FAIL | dataset model_config hardware_files virtual_calibration
…
serial.homing_offset (1)
  elbow_flex expected 0, found 7
  Next: Compare the saved settings to a reviewed calibration for the same follower.
virtual | 6/6 STS3215 motors read
```

**Exit 1 is the expected result.** The virtual elbow is seven ticks off. Run `rigboop demo` for the passing case. Both use the live serial client on a temporary virtual port. Neither opens a physical adapter.

**Offline installation and virtual faults**

Set `RIGBOOP_BIN_DIR` in the environment of the installer to change the destination. For offline installation, download the [release archive](https://github.com/priiyanshuraj/rigboop/releases/tag/v1.1.0) and the matching installer, then run the following in the same directory.

```sh
RIGBOOP_ARCHIVE="$PWD/rigboop-linux-x86_64.tar.gz" sh install.sh
~/.local/bin/rigboop --engine
```

The virtual arm supports `offset`, `limit` and `model` for mismatches, plus `timeout`, `wrong-id`, `status`, `short` and `checksum` for communication errors. For a visual explanation, the separate [motion playground](https://rigboop.vercel.app/playground) shows a pick-and-place example.

</details>

## Try a complete project

```sh
rigboop init sample
rigboop doctor sample
rigboop snapshot sample
rigboop analyze sample
```

1. **Init** writes an eight-frame, two-episode recording and matching robot and policy files in a new directory. The sample is synthetic. Never use its values to configure hardware.
2. **Doctor** lists candidate paths and flags missing recordings or ambiguous inputs. It only checks discovery.
3. **Snapshot** checks the complete project and saves a baseline in `sample/robot.lock.json`. It refuses to overwrite an existing baseline.
4. **Analyze** repeats the checks and compares the current files against that baseline.

Try changing `elbow_flex.homing_offset` from `0` to `7` in `sample/calibration.json`, then rerun `rigboop analyze sample`. Look for `lock.calibration.elbow_flex changed`. Restore the original value to pass again.

## Choose a check

| Question | Command |
| --- | --- |
| What does this folder contain? | `rigboop doctor .` |
| Are the recorded rows consistent? | `rigboop scan ./recording` |
| Do the policy inputs match the recording? | `rigboop model ./recording --model ./policy` |
| Did the project change since review? | `rigboop analyze` after [taking a snapshot](#catch-drift) |
| Which motor settings changed? | `rigboop diff before.json after.json` |
| Which USB adapters and calibrations are visible? | `rigboop discover` |
| Can I make these checks required on pull requests? | [`rigboop analyze --ci`](#github-actions) |

> [!IMPORTANT]
> Read the checks on the first line. A dataset-only pass says nothing about a policy or arm. Use `rigboop analyze --require dataset,model_config,hardware_files` to fail if any of those checks is missing. For physical devices, first read [Live SO-101 checks](#live-so-101-checks).

## A real mismatch

We paired this [SO-101 recording](https://huggingface.co/datasets/ud-smart-city/lerobot-so-101-manipulations) with an independently published [ACT configuration](https://huggingface.co/haymanmk/so101_act_policy/blob/main/config.json). Both use six action values. The policy still expects two camera views that the recording lacks.

| Check | Recording | Policy | Result |
| --- | --- | --- | --- |
| Numeric rows | 5,370 frames across 5 episodes at 30 fps | | Pass |
| State and action width | 6 and 6 | 6 and 6 | Pass |
| Camera views | `gripper`, `top`, `right_side` | `front`, `wrist` | **2 missing** |

With local copies, run `rigboop model ./recording --model ./policy/config.json`. Look for `model.camera_missing`. Confirm which physical views the policy needs before collecting new data. Renaming camera keys cannot change the viewpoints.

## Connect your files

Run `rigboop analyze` in a project or pass a directory. The CLI uses local files. Download Hub artifacts separately. The [Python reference CLI](https://github.com/priiyanshuraj/rigboop/tree/v0.4.2) retains direct Hub support.

| Input | What discovery looks for | What it checks |
| --- | --- | --- |
| Recording | `meta/info.json` and `data/**/*.parquet` | Row counts, ordering, timestamps, joint values and peak action changes |
| Policy | `config.json` | State, action and required camera names and shapes |
| ACT checkpoint | `model.safetensors` beside the config | Selected tensor dimensions and byte ranges |
| Rig | `rig.json` | Robot type, rate, joint order, IDs, camera shapes and optional action ranges |
| Calibration | `calibration.json` | Motor settings and stored limits |
| Reviewed baseline | `robot.lock.json` | Changes to tracked inputs |

If multiple candidates exist, inspect them with `rigboop doctor`. Use explicit paths, relative to the working directory, for each ambiguous input.

```sh
rigboop analyze --dataset ./recording --model ./policy \
  --rig ./rig.json --calibration ./calibration.json
```

<details>
<summary><strong>What goes in rig.json?</strong></summary>

Run `rigboop init example` and open `example/rig.json` as a template. Create a separate profile with your own identifiers, joint order and camera mapping. Keep actual calibration files and baselines private.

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

- **LeRobot v2/v3** · Complete, zero-based recordings with int64 indices, float32 or float64 timestamps and floating-point vectors in shard order with `index`, `episode_index`, `frame_index`, `timestamp`, `observation.state` and `action`. Intervals more than half a frame away from the declared cadence are flagged.
- **Policy config** · LeRobot state and visual inputs with one action output. Recorded image axes are converted to channels-first order. Extra required inputs that Rigboop cannot check are reported. No video decoding, preprocessing or inference runs.
- **ACT checkpoints** · The optional `--weights` check reads Safetensors offsets, action head weight and bias, and decoder position embedding. Supported head formats are F16, BF16, F32 and F64. The remaining model tensors are outside this shape check. For a config-only check, use `rigboop model` without `--weights`.
- **Hardware profiles** · Single-arm position control with matching named state and action order. Hardware tick values are separate from recorded action units.

</details>

## Find abrupt action changes

`rigboop scan ./recording` reports the largest absolute change for each action dimension, its episode and the destination frame. It follows consecutive frames across shard boundaries and resets when an episode ends.

Use `rigboop analyze --max-step 5` to flag changes greater than five recording units per frame. Pick a threshold appropriate to your data. This example applies the same number to all action dimensions. It cannot establish a safe motor speed.

## Catch drift

Run `rigboop snapshot` on a reviewed project with one recording, model config, rig and calibration. It captures the metadata, Parquet bytes, policy config, rig fields and per-motor calibration fingerprints, plus a colocated ACT checkpoint when present. Re-encoding a shard can change its fingerprint. Review drift before creating another baseline.

For a project with multiple exports, use explicit paths instead.

```bash
inputs=(./recording --model ./policy --rig ./rig.json --calibration ./calibration.json)
rigboop lock "${inputs[@]}" --baseline robot.lock.json
rigboop check "${inputs[@]}" --baseline robot.lock.json
```

Add `--weights ./policy/model.safetensors` to the array to include a checkpoint in both commands. To inspect two saved SO-101 calibrations, run `rigboop diff before.json after.json`. It lists changed drive modes, offsets and limits with signed deltas. The JSON `changes` array includes every difference. This command never opens a port.

## GitHub Actions

From the repository root, run `rigboop analyze --ci`. On a passing run it creates `.github/workflows/rigboop.yml` with the checks it found and any `--max-step` setting. Review and commit the file. Rigboop refuses to overwrite a different workflow.

Already have an Ubuntu x86-64 job? Add this step after checkout and after making your data available.

```yaml
- uses: priiyanshuraj/rigboop@v1.1.0
  with:
    root: ./training-run
    require: dataset,model_config,hardware_files
```

The [action](action.yml) installs the verified binary and adds a summary to the job, including failures. Add `max-step: '5'` under `with` to enforce a limit. Use a fixture or controlled download step for private artifacts. Live checks are disabled in GitHub Actions.

### Reports and exit codes

| Exit | Status | Meaning |
| --- | --- | --- |
| `0` | `PASS` | Listed checks passed |
| `1` | `FAIL` | Mismatch, drift or missing required check |
| `2` | `ERROR` | Input, format or communication error |

- `rigboop analyze --markdown > preflight.md` writes a compact report without local paths, raw examples or device IDs.
- `rigboop analyze --json > report.json` provides detailed evidence. Read `schema_version` (currently `1`), `version`, `engine`, `status`, `exit_code`, `checks` and `issues`. Each issue has a `count`, a `hint` and up to three `examples`. Additional sections depend on which checks ran.
- `rigboop --help` lists all commands. Redirecting output preserves the exit code.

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

Marked sample projects are rejected in live mode. Without `--port`, live mode requires exactly one matching adapter. Calibration discovery checks the project first and then the LeRobot cache under `robots/so_follower` or `robots/so101_follower`. It honors `HF_LEROBOT_CALIBRATION` and `HF_LEROBOT_HOME`.

To check a calibration file alone, run `rigboop calibration ./follower.json`. Add `--live --port /dev/ttyACM0` to compare it with an identified follower.

The client sends three addressed reads to each Feetech STS3215 motor at 1 Mbps, using IDs 1–6. It checks model 777, position limits and signed homing offset. It rejects incorrect IDs, truncated packets, checksum errors and servo error replies. It sends no register writes, torque changes or motion commands. It does not verify live cameras, drive mode or physical joint angles.

See the [LeRobot SO-101 guide](https://huggingface.co/docs/lerobot/main/en/so101) for hardware setup.

</details>

## Under the hood

The v1.1.0 Linux executable runs discovery, Parquet scans, model checks, baseline comparisons and the serial protocol in C++17. [The native serial client](serial.hpp) uses Linux terminal settings, exclusive advisory locking and bounded reads. [The emulator](virtual.hpp) runs on a separate pseudo-terminal. The CLI has no Python runtime dependency. The older Python implementation remains available for Hub downloads and as a reference for testing.

<details>
<summary><strong>Build the binary and test it without Python</strong></summary>

On Linux x86-64, install a C++17 toolchain, Make, curl, unzip, OpenSSL development files, zlib and zstd development files. On Ubuntu 26.04, also install `libjitterentropy3-dev` for static OpenSSL linkage. The [Makefile](Makefile) verifies pinned DuckDB static libraries and nlohmann/json headers.

```bash
make test-native
build/native/rigboop --engine
build/native/rigboop demo
```

The shell tests run the binary with an empty tool search path. For the optional cross-implementation regression suite, install the Python reference with `python -m pip install .`, then run `python -m unittest -v` and `node --test motion.test.cjs`. The tests compare the CLI against existing fixtures and check the wire protocol with a separately implemented virtual arm. These tests do not establish physical hardware compatibility.

The Python distribution keeps its v0.4.2 interface and has its own optional C++ extension. Use a separate virtual environment to avoid shadowing the native executable. Existing locks can be checked against the same inputs. Review any reported drift, especially differences in numeric JSON formatting, before creating a new baseline.

</details>

<details>
<summary><strong>Inspect call sites with GitNexus</strong></summary>

Run [GitNexus](https://github.com/abhigyanpatwari/GitNexus) at the repository root before changing the serial client. Its index stays local and is ignored by Git.

```bash
npx gitnexus@1.6.12 analyze --index-only
npx gitnexus@1.6.12 impact inspect --file serial.hpp --include-tests
```

</details>

---

[License](LICENSE) · [Release history](CHANGELOG.md) · [Report a bug](https://github.com/priiyanshuraj/rigboop/issues/new)
