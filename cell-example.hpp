#pragma once
#include "native.hpp"
namespace rb {
// Synthetic slide exported by the offline viewer. No device or certification evidence.
inline void example_cell(const fs::path &root,Report &r) {
    need(fs::create_directory(root),"Specify a new cell directory");
    create_new(root/"motion.csv",R"fixture(time_s,X
0,-0.1
1,0.1
)fixture");
    create_new(root/"robot.urdf",R"fixture(<robot name="Slide">
<link name="base"><visual><geometry><box size="1 1 1"/></geometry></visual><collision><origin xyz="0 .4 0"/><geometry><box size=".1 .1 .1"/></geometry></collision></link>
<link name="slide"><collision><geometry><sphere radius=".02"/></geometry></collision></link>
<link name="block"><collision><origin xyz="0 .25 0"/><geometry><box size=".04 .04 .04"/></geometry></collision></link>
<joint name="X" type="prismatic"><parent link="base"/><child link="slide"/><axis xyz="1 0 0"/><limit lower="-.15" upper=".15" velocity=".3"/></joint>
<joint name="mount" type="fixed"><parent link="base"/><child link="block"/></joint>
</robot>
)fixture");
    create_new(root/"rigboop-evidence.json",R"fixture({
  "schema": "rigboop.evidence.1",
  "created_utc": "2026-12-28T08:19:42.327Z",
  "status": "UNVERIFIED REVIEW RECORD · NO CERTIFICATION OR OPERATING APPROVAL",
  "asset": "Synthetic slide",
  "configuration": "fixture-1",
  "owner": "Demo team",
  "open_actions": "",
  "self_reported": [
    {
      "title": "Application risk assessment",
      "status": "Unreviewed",
      "attachment": null
    },
    {
      "title": "Cell layout and safeguarding",
      "status": "Unreviewed",
      "attachment": null
    },
    {
      "title": "Safety functions and stop tests",
      "status": "Unreviewed",
      "attachment": null
    },
    {
      "title": "Operating modes and isolation",
      "status": "Unreviewed",
      "attachment": null
    },
    {
      "title": "Training and operating procedures",
      "status": "Unreviewed",
      "attachment": null
    },
    {
      "title": "Independent assessment or certificate",
      "status": "Unreviewed",
      "attachment": null
    }
  ],
  "review": {
    "schema": "rigboop.review.1",
    "robot": "Slide",
    "urdf_sha256": "64c7d7c3f8a694b6a5e211e0a0a63c78997369f6a574b6f1dfac3b564fa5c3b4",
    "joints": [
      "X"
    ],
    "units": "seconds, radians, metres",
    "frames": [
      {
        "t": 0,
        "q": [
          -0.1
        ]
      },
      {
        "t": 1,
        "q": [
          0.1
        ]
      }
    ],
    "pose": [
      -0.1
    ],
    "checks": {
      "positions": "within declared limits",
      "segments": 1,
      "over_speed": 0,
      "first": "",
      "missing_velocity": []
    },
    "model_notes": [
      "Using collision shapes for some links."
    ],
    "rig_comparison": null,
    "tracking": null,
    "model_source": "local",
    "stl_files": [],
    "collision": {
      "geometry": {
        "box_m": null,
        "geometry_pairs": 3,
        "excluded_adjacent_pairs": 0,
        "include_adjacent": true,
        "coverage": {
          "collision": [
            "base",
            "slide",
            "block"
          ],
          "visual": [],
          "unmodelled": [],
          "partial": []
        }
      },
      "reason_unavailable": null,
      "box_pending": false,
      "current_contacts": [],
      "scan": {
        "complete": true,
        "samples": 101,
        "samples_with_contacts": 0,
        "first": null,
        "max_step_degrees": 2,
        "max_step_mm": 2
      },
      "limitations": "Sampled triangle geometry only. Gaps and false detections possible."
    },
    "readback": {
      "serial": null,
      "calibration": null,
      "differences": null,
      "notice": "",
      "source_verified": false
    },
    "scope": "Kinematic review only. Evidence is unverified. No safety or hardware approval."
  },
  "missing_files": [
    "Application risk assessment",
    "Cell layout and safeguarding",
    "Safety functions and stop tests",
    "Operating modes and isolation",
    "Training and operating procedures",
    "Independent assessment or certificate"
  ],
  "limitations": "No assessment of safety functions, physical installation or regulatory compliance. Attach original records separately."
})fixture");
    r.data["example_pin"]="470cfdbc1e5e1a80ed49d80584c91bec1839e91580322b56ab0d3b20fb7a8d1d";
    r.checked("synthetic_cell");
}
}
