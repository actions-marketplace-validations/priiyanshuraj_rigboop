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

### Install on Linux x86-64

One statically linked executable. No Python, package manager, compiler, administrator rights or running service required. The installer uses `curl`, `tar` and `sha256sum`.

```bash
curl -fsSL https://raw.githubusercontent.com/priiyanshuraj/rigboop/v0.9.0/install.sh | sh
```

[Inspect the installer](install.sh) · [Download the release archive and checksums](https://github.com/priiyanshuraj/rigboop/releases/tag/v0.9.0)

The installer verifies the pinned SHA-256 digest and installs to `~/.local/bin/rigboop`. If that folder is outside your PATH, use the full path or run `export PATH="$HOME/.local/bin:$PATH"`. Set `RIGBOOP_BIN_DIR` to choose a different directory. Check `rigboop --engine` for **C++17 standalone**. It reads local files only.

### Explore a complete project

```bash
rigboop init sample
rigboop doctor sample
rigboop analyze sample
```

`init` writes a synthetic recording, policy configuration, rig and calibration to a new directory. Never copy these values to a robot. `doctor` lists the paths it finds and flags ambiguous inputs without reading Parquet rows. `analyze` checks the contents.

### Try the virtual arm

```bash
rigboop demo
rigboop demo --fault offset
```

The first run should pass. The second changes one motor's homing offset by seven ticks. Both create a temporary two-episode Parquet recording and use the same native serial client as live mode. A virtual terminal represents the arm. No physical port is opened.

```text
serial.homing_offset (1)
  elbow_flex expected 0, found 7
virtual | 6/6 STS3215 motors read
```

**Exit 1 is intentional.** Other faults include `limit`, `model`, `timeout`, `checksum`, `status`, `wrong-id` and `short`.

### Check your own project

From the directory containing your LeRobot recording, run the following.

```bash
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

## Find jumps in recorded actions

`rigboop scan ./recording` reports the largest absolute change between adjacent action values for each joint, with the episode and destination frame. This continues across Parquet files and resets between episodes. For an explicit limit, use `rigboop analyze --max-step 5`. The number is in raw action units per frame. Choose it for your own dataset. This is a recording check, not a velocity or safety limit. `--ci` preserves the limit.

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

The standalone binary takes local paths. For automatic downloads, install the Python reference in a separate virtual environment with its Hub extra and run the two checks. The second command should exit 1 with `model.camera_missing` for these revisions.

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

With the optional Python test dependencies installed, from a repository checkout, generate a new directory with two synthetic Parquet shards, a policy config, a rig and a calibration file.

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

- **LeRobot v2/v3** · Complete, zero-based recordings with int64 indices, float32 or float64 timestamps and floating-point vectors in shard order with `index`, `episode_index`, `frame_index`, `timestamp`, `observation.state` and `action`. Intervals more than half a frame away from the declared cadence are flagged.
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

## Share a report

`rigboop analyze --markdown > preflight.md` creates a compact summary with coverage, issue counts and suggested next steps. It omits paths, raw examples, joint names and device identifiers. The GitHub Action writes this summary to the job even on failure. Run the same command locally with `--json` for details. All formats use identical exit codes.

## GitHub Actions

Run `rigboop analyze --ci` at the root of an unambiguous project. After a passing check, review and commit the generated `.github/workflows/rigboop.yml`. It records the required checks so a missing file cannot silently reduce coverage.

Already have an Ubuntu job? After checkout on a Linux x86-64 runner, add the [composite action](action.yml).

```yaml
- uses: priiyanshuraj/rigboop@v0.9.0
  with:
    root: ./training-run
    require: dataset,model_config,hardware_files
```

The action installs the pinned native release. No Python setup step is needed. The runner needs the required files. Use fixtures or a controlled download step for private data. For multiple models or datasets, run explicit CLI commands in your job. The generated workflow uses read-only repository permissions. Live serial checks are disabled on GitHub Actions.

| Exit | Meaning | What to do |
| --- | --- | --- |
| `0` | Requested checks passed | Confirm the list of checks covers your use case |
| `1` | Mismatch, missing required check or drift | Inspect the issue code and examples |
| `2` | Invalid input, unsupported format or communication failure | Check paths, schema and connection before retrying |

Add `--json` to a check for structured output. Each issue includes a count and up to three examples. Use `rigboop analyze --help` for path overrides and `--require`.

## Compare saved calibrations

```bash
rigboop diff before.json after.json
```

Pass two SO-101 calibration files in chronological order. The command lists changes in drive mode, homing offset and range limits per motor. A delta is the second value minus the first. Exit 0 means equal, 1 means changed and 2 means invalid input. It never opens a port. With `--json`, the full list is in `changes`.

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

To check a calibration file alone, run `rigboop calibration ./follower.json`. Add `--live --port /dev/ttyACM0` to compare it with an identified follower.

The client sends three addressed reads to each Feetech STS3215 motor at 1 Mbps, using IDs 1–6. It checks model 777, position limits and signed homing offset. It rejects incorrect IDs, truncated packets, checksum errors and servo error replies. It sends no register writes, torque changes or motion commands. It does not verify live cameras, drive mode or physical joint angles.

See the [LeRobot SO-101 guide](https://huggingface.co/docs/lerobot/main/en/so101) for hardware setup.

</details>

## Under the hood

The v0.9.0 Linux executable runs discovery, Parquet scans, model checks, baseline comparisons and the serial protocol in C++17. [The native serial client](serial.hpp) uses Linux terminal settings, exclusive advisory locking and bounded reads. [The emulator](virtual.hpp) runs on a separate pseudo-terminal. The CLI has no Python runtime dependency. The older Python implementation remains available for Hub downloads and as a reference for testing.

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

[Open the motion playground](https://rigboop.vercel.app/) to explore how joint offsets affect a two-link arm. This separate visualization uses synthetic or imported angles. · [License](LICENSE)
