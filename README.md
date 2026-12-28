# RobotLock Motion

**How far off is 5°?** On a 200 mm forearm, a five-degree elbow offset moves the tip by 17.4 mm. Change the joint, replay the path and see why the same angle can have very different effects.

![Two overlaid arm paths and a 17.4 mm tip distance](preview.svg)

### Try it in 30 seconds

1. Download [RobotLock-Motion.html](RobotLock-Motion.html) using GitHub’s Download raw file button and open it locally in a modern browser.
2. Press Play, switch from Elbow to Shoulder, then change the offset. The mint line shows the reference and the orange line shows the test.
3. Save the current frame as an SVG or export the sample distances as JSON. Try the example CSV before importing your own logs.

The page is self-contained. It works offline with no server, account, packages, model weights or robot.

### Bring your own paired traces

Export two time-aligned sets of joint angles. Use numeric rows with exactly this header.

```csv
ms,ref_shoulder,ref_elbow,test_shoulder,test_elbow
0,90,-60,90,-55
20,88,-58,88,-53
```

Time is in milliseconds, increasing strictly. Shoulder angles are degrees counterclockwise from the horizontal. Elbow angles are relative to link 1. Use two to 20,000 samples up to 3 MB. Import clears the extra test offset. Enter the same measured link lengths for both arms, in millimeters. The 220 mm and 200 mm defaults are examples. Only the displayed path is downsampled on long inputs. All metrics use every sample.

### Run the same math from a terminal

Node.js 20+ and the two files motion.cjs and RobotLock-Motion.html are sufficient. The CLI loads the bundled math from the local page. Use trusted application files. Each call accepts a CSV, two lengths in mm and a maximum distance in mm.

```sh
node motion.cjs match.csv 220 200 10
node motion.cjs offset.csv 220 200 10
node --test motion.test.cjs
```

The first command returns 0. The second intentionally returns 1 because the peak exceeds 10 mm. Exit 2 signals invalid input. The output contains peak distance, peak time and sample-weighted root mean square distance. Use your own limits. Organization and business use, including CI trials, requires a paid license.

### Scope

This is a standalone two-link planar kinematics experiment. It computes the distance between modeled tips at the same sample time. A timing mismatch alone can produce a gap. It cannot establish the cause, measure the physical robot, verify safety or support general 3D arms. It never sends commands to hardware. This release is separate from the earlier RobotLock metadata checker.

### License

Source available for private, noncommercial personal projects. Read [LICENSE](LICENSE) before use. No redistribution or repackaging beyond the stated permissions. For a paid company or institutional license, contact the repository owner through their GitHub profile or open a licensing inquiry without confidential information. GitHub's public viewing and forking permissions remain in effect.
