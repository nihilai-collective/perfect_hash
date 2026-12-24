import argparse
import collections
import pathlib
import re
import statistics
import subprocess
import sys

THEIRS = "main"
OURS = "perfect_hash_pr"
METHOD = "make_perfect_map"
EXPECTED_TESTS = 30


def measure(binary, core):
    output = subprocess.run(["taskset", "-c", core, binary, "--filter", METHOD], capture_output=True, text=True, check=True).stdout
    keySet = ""
    for line in output.splitlines():
        if line.startswith("==="):
            keySet = line[4:].split(" (N")[0]
        match = re.match(r"\s+(hits|misses|mixed)\s.*? : +([\d.]+) ns", line)
        if match:
            yield (keySet, match[1]), float(match[2])


def verdict(theirs, ours):
    if max(ours) < min(theirs):
        return "WIN"
    if max(theirs) < min(ours):
        return "LOSS"
    return "tie"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--baseline", required=True)
    parser.add_argument("--binary", required=True)
    parser.add_argument("--title", required=True)
    parser.add_argument("--output", required=True)
    parser.add_argument("--core", default="1")
    parser.add_argument("--repetitions", type=int, default=7)
    options = parser.parse_args()
    binaries = {THEIRS: options.baseline, OURS: options.binary}
    samples = {THEIRS: collections.defaultdict(list), OURS: collections.defaultdict(list)}
    for repetition in range(options.repetitions):
        for method in (THEIRS, OURS) if repetition % 2 == 0 else (OURS, THEIRS):
            for test, time in measure(binaries[method], options.core):
                samples[method][test].append(time)
    counts = collections.Counter()
    rows = []
    for test, theirs in samples[THEIRS].items():
        ours = samples[OURS][test]
        result = verdict(theirs, ours)
        counts[result] += 1
        theirMedian, ourMedian = statistics.median(theirs), statistics.median(ours)
        rows.append(f"| {test[0]} | {test[1]} | {theirMedian:.3f} [{min(theirs):.3f}-{max(theirs):.3f}] | {ourMedian:.3f} [{min(ours):.3f}-{max(ours):.3f}] | {theirMedian / ourMedian:.2f}x | {result} |")
    header = [
        f"## {options.title}",
        "",
        f"{counts['WIN']} wins, {counts['tie']} ties, {counts['LOSS']} losses. Median ns per lookup [fastest-slowest] over {options.repetitions} runs.",
        "",
        f"| Key set | Test | {THEIRS} | {OURS} | Speedup | Result |",
        "|---|---|---:|---:|---:|---|",
    ]
    text = "\n".join(header + rows) + "\n"
    pathlib.Path(options.output).write_text(text)
    print(text)
    if len(rows) != EXPECTED_TESTS:
        sys.exit(f"expected {EXPECTED_TESTS} tests, measured {len(rows)}")


main()
