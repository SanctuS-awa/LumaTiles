"""Summarize one LumaLab --bench output directory using the Python standard library."""
import argparse
import csv
import json
import math
from collections import defaultdict
from pathlib import Path


def load(path):
    with path.open(encoding="utf-8-sig", newline="") as file:
        rows = list(csv.DictReader(file))
    for row in rows:
        row["index"] = int(row["index"])
    if len(rows) != len({row["index"] for row in rows}):
        raise ValueError(f"Duplicate frame index in {path}")
    return sorted(rows, key=lambda r: r["index"])


def stats(values):
    data = sorted(map(float, values))
    if not all(math.isfinite(v) and v >= 0 for v in data):
        raise ValueError("Invalid timing sample")
    n = len(data)

    def percentile(p):
        if not n:
            return None
        at = p * (n - 1) / 100
        lo, hi = math.floor(at), math.ceil(at)
        return round(data[lo] + (data[hi] - data[lo]) * (at - lo), 7)

    report = {"n": n, "p50": percentile(50), "p95": percentile(95),
              "p99": percentile(99), "max": data[-1] if n else None}
    for threshold in (6.25, 16.667):
        over = sum(v > threshold for v in data)
        report[f"gt_{threshold}_count"] = over
        report[f"gt_{threshold}_ratio"] = round(over / n, 9) if n else None
    return report


def counters(rows):
    samples = []
    for row in rows:
        try:
            d, r = int(row["displayCount"]), int(row["refreshCount"])
            q = int(row.get("syncQpc") or 0)
        except (KeyError, ValueError, TypeError):
            continue
        if d > 0 and r > 0:
            samples.append((row["index"], d, r, q))
    if len(samples) < 2:
        return None
    if any(b[1] < a[1] or b[2] < a[2] for a, b in zip(samples, samples[1:])):
        return {"n": len(samples), "error": "Counter reset or wrap. No ratio computed."}
    i0, d0, r0, q0 = samples[0]
    i1, d1, r1, q1 = samples[-1]
    return {
        "n": len(samples), "first_index": i0, "last_index": i1,
        "displayCount_delta": d1 - d0, "refreshCount_delta": r1 - r0,
        "syncQpc_delta": q1 - q0 if q1 >= q0 > 0 else None,
        "display_per_refresh": round((d1 - d0) / (r1 - r0), 9) if r1 > r0 else None,
        "display_per_submission": round((d1 - d0) / (i1 - i0), 9),
    }


def summarize(rows, gpu):
    result = {key: stats(row[key] for row in rows)
              for key in ("interval_ms", "submit_ms", "present_ms")}
    result["gpu_ms"] = stats(gpu[row["index"]] for row in rows if row["index"] in gpu)
    result["missing_gpu_samples"] = len(rows) - result["gpu_ms"]["n"]
    result["counters"] = counters(rows)
    return result


def analyze(folder):
    present = load(folder / "present.csv")
    gpu = {row["index"]: row["gpu_ms"] for row in load(folder / "gpu.csv")}
    measured = [row for row in present if row["case"] != "warmup"]
    if not measured:
        raise ValueError("No samples after excluding warmup")
    groups = defaultdict(list)
    for row in measured:
        groups[row["case"]].append(row)
    first = {}
    for name in ("drag", "press"):
        if name in groups:
            row = groups[name][0]
            first[name] = {"index": row["index"], "interval_ms": float(row["interval_ms"]),
                           "submit_ms": float(row["submit_ms"])}
    return {
        "warmup_excluded": len(present) - len(measured),
        "method": "Linear percentiles at p*(n-1). Strict thresholds. Ratios are fractions. GPU joined by frame index.",
        "scope": "Submission intervals and counter deltas do not establish actual on-screen FPS.",
        "first": first, "all": summarize(measured, gpu),
        "cases": {name: summarize(rows, gpu) for name, rows in groups.items()},
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    arg = parser.add_mutually_exclusive_group(required=True)
    arg.add_argument("directory", type=Path, nargs="?")
    arg.add_argument("--bench", type=Path, metavar="DIRECTORY")
    args = parser.parse_args()
    folder = args.bench or args.directory
    report = analyze(folder)
    output = folder / "summary.json"
    output.write_text(json.dumps(report, ensure_ascii=False, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    print(output)
    for name, data in report["cases"].items():
        print(name, data["interval_ms"], "GPU n =", data["gpu_ms"]["n"])
    print("First entries", report["first"])


if __name__ == "__main__":
    main()
