"""Measure warm, in-process scans of a local LeRobot recording, including file hashing."""
import argparse
from pathlib import Path
from statistics import median
from time import perf_counter
from unittest.mock import patch

import rigboop


def measure(root, engine):
    report = rigboop.Report()
    with patch.object(rigboop, "native", engine):
        start = perf_counter()
        _, _, signature = rigboop.scan(root, report)
        elapsed = perf_counter() - start
    return elapsed, (report.data, signature)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dataset", type=Path)
    parser.add_argument("--runs", default=11, type=int)
    args = parser.parse_args()
    if rigboop.native is None or args.runs < 1:
        parser.error("Use a C++ build and a positive run count")
    engines = [None, rigboop.native]
    times = {e: [] for e in engines}
    _, expected = measure(args.dataset, None)
    for i in range(args.runs + 1):
        for engine in engines:
            elapsed, result = measure(args.dataset, engine)
            if result != expected:
                raise RuntimeError("Reports or fingerprints differ")
            if i:
                times[engine].append(elapsed * 1000)
        engines.reverse()
    ref, accelerated = median(times[None]), median(times[rigboop.native])
    print(f"{expected[0]['dataset']['frames']} frames | {args.runs} timed runs per path")
    print(f"Python {ref:.2f} ms | C++ enabled {accelerated:.2f} ms | {ref / accelerated:.2f}x")
    print("Matched reports and fingerprints")


if __name__ == "__main__":
    main()
