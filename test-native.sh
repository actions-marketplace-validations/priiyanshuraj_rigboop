#!/bin/sh
set -eu
bin=${1:-build/native/rigboop}
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
check() {
  expected=$1
  shift
  code=0
  env -i PATH=/nonexistent "$bin" "$@" --json > "$dir/out" || code=$?
  if [ "$code" != "$expected" ]; then cat "$dir/out"; exit 1; fi
}
check 0 demo
grep -q '"read_requests": 18' "$dir/out"
for fault in offset limit model; do check 1 demo --fault "$fault"; done
for fault in timeout wrong-id status short checksum; do check 2 demo --fault "$fault"; done
check 2 analyze "$dir"
printf '{}\n' > "$dir/calibration.json"
check 2 calibration "$dir/calibration.json"
echo "Native tests passed with empty tool search path"
