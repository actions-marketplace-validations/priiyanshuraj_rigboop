# Rigboop release history

## v1.1.0 · Robot hardware preflight

- Monitor named position feedback from controller streams, CSV or JSON Lines. An optional ROS 2 subscriber captures JointState.
- Probe a stationary SO-101 over a dedicated serial adapter and compare readings with a reviewed fixture.
- Open the offline URDF viewer, check sampled contacts, compare measured motion and export a review.
- Verify independently pinned review files, tracking thresholds, telemetry and document references from CI. Existing LeRobot checks remain available.
- The direct adapter has been tested on pseudo-terminals. No physical robot tests or industrial certification are claimed.

See the [hardware guide](HARDWARE.md).

## v1.0.0 · Repeatable preflight

A complete project previously needed separate arguments to create and check its baseline. Run `rigboop snapshot` once after review, then `rigboop analyze` on every change. Snapshot includes a colocated ACT checkpoint and refuses to replace a lock. JSON reports carry `schema_version: 1` and an explicit exit code for integrations. Live mode rejects marked sample projects.

The 1.0 scope is the Linux x86-64 CLI, local files and report format. The SO-101 serial client has only been tested on virtual ports.

## v0.9.0 · Reviewable CI reports

Raw logs buried the scope of each check and could reveal local names. Use `--markdown` for a compact summary without raw file values or device IDs. The GitHub Action writes a job summary on pass and failure. Each issue now has a suggested next step.

## v0.8.0 · Action continuity

Minima and maxima can hide one abrupt jump. Scans now locate the peak step per joint. Set `--max-step` on scan or analyze to enforce a maximum, including across shard boundaries. The generated workflow retains that limit.

## v0.7.0 · Calibration diffs

A changed fingerprint tells you a motor changed but hides the exact amount. Compare two saved SO-101 calibrations with `rigboop diff before.json after.json`. It reports every changed setting, the old and new values and the signed delta.

## v0.6.0 · Inspectable projects

The demo disappeared on exit, leaving no files to experiment with. Use `rigboop init sample` to keep a tiny synthetic recording and matching configs. Use `rigboop doctor sample` to see exactly which paths discovery considers. It flags ambiguous candidates before analysis.

## v0.5.0 · Standalone Linux CLI

The C++17 executable brought local Parquet, policy, calibration and read-only serial checks into a single install. The virtual SO-101 uses the same serial client as live mode.
