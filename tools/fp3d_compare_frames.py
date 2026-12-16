"""Compare repeated CDDA_FP3D_FRAME_REPORT captures without starting the game."""

import argparse
import csv
import itertools
import json
import math
from pathlib import Path
from statistics import median


def read_rows(prefix, kind):
    with open(f"{prefix}.{kind}.csv", encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream, strict=True)
        for row in reader:
            if None in row or None in row.values():
                raise ValueError(f"malformed {kind} row {reader.line_num}")
            yield row


def number(value):
    result = float(value)
    if not math.isfinite(result) or result < 0:
        raise ValueError(f"invalid measurement {value!r}")
    return result


def constant(rows, key):
    values = {row[key] for row in rows}
    if len(values) != 1:
        raise ValueError(f"{key} changed within capture")
    return values.pop()


def read_run(prefix, moving):
    summary, = read_rows(prefix, "summary")
    if int(summary["resized"]) or int(summary["unfocused_frames"]):
        raise ValueError("window resized or lost focus")
    count = int(summary["frames"])
    conditions = list(read_rows(prefix, "conditions"))
    if (count <= 0 or len(conditions) < 2 or int(conditions[0]["frame"]) != 0
            or int(conditions[-1]["frame"]) != count):
        raise ValueError("missing capture endpoints")
    keys = ("scenario route save_id width height viewport_width viewport_height "
            "cpu_threads ram_mb backend gpu driver driver_version fps_limit vsync_setting "
            "vsync_actual upscale_setting framegen_setting worker_setting shaderpack "
            "iris_active iris_brightness").split()
    settings = {k: constant(conditions, k) for k in keys}
    for k in ("scenario", "route", "save_id", "backend"):
        if not settings[k].strip():
            raise ValueError(f"missing {k} label")
    settings["weather"] = [k for k, _ in itertools.groupby(row["weather"] for row in conditions)]
    positions = [tuple(int(row[k]) for k in "xyz") for row in conditions]
    changes = sum(a != b for a, b in zip(positions, positions[1:]))
    if moving and not changes:
        raise ValueError("no sampled position change on movement route")
    settings["start"] = positions[0]
    settings["movement_observed"] = bool(changes)

    cpu, gpu = [], []
    total_ms = dropped = 0.0
    submissions = complete = uploads = draws = seen = 0
    for row in read_rows(prefix, "frames"):
        if int(row["frame"]) != seen:
            raise ValueError("missing or out-of-order frame")
        for k in ("mode", "view", "turn_duration", "day_minutes"):
            if settings.setdefault(k, row[k]) != row[k]:
                raise ValueError(f"{k} changed within capture")
        seen += 1
        total_ms += number(row["interval_ms"])
        dropped += number(row["dropped_ms"])
        draws += number(row["draw_calls"])
        uploads += number(row["upload_bytes"])
        if row["main_thread_cpu_ms"]:
            cpu.append(number(row["main_thread_cpu_ms"]))
        submitted = int(row["world_submissions"])
        timed = int(row["timed_submissions"])
        if not 0 <= timed <= submitted or bool(row["world_gpu_ms"]) != (0 < timed == submitted):
            raise ValueError("inconsistent GPU timing coverage")
        submissions += submitted
        if row["world_gpu_ms"]:
            gpu.append(number(row["world_gpu_ms"]))
            complete += submitted
    if seen != count or not total_ms or settings["mode"] in ("", "unknown") or not settings["view"]:
        raise ValueError("incomplete frames or unknown mode")
    if not math.isclose(total_ms, number(conditions[-1]["elapsed_ms"]), abs_tol=0.001):
        raise ValueError("frame time and conditions duration disagree")
    fps = number(summary["average_fps"])
    if not math.isclose(fps, 1000 * count / total_ms, rel_tol=1e-6):
        raise ValueError("frame time and summary disagree")

    peaks = {}
    memory_frames = set()
    for row in read_rows(prefix, "memory"):
        memory_frames.add(row["frame"])
        for key in ("working_set_bytes", "private_bytes", "local_bytes", "nonlocal_bytes"):
            if row[key]:
                name = key if "local" not in key else f'{key}@{row["adapter_luid"]}'
                peaks[name] = max(peaks.get(name, 0), int(row[key]))
    if memory_frames != {r["frame"] for r in conditions}:
        raise ValueError("memory and condition samples disagree")
    metrics = {
        "average_fps": fps,
        "low_1_fps": number(summary["low_1_fps"]),
        "p99_ms": number(summary["p99_ms"]),
        "main_thread_cpu_ms_per_sample": sum(cpu) / len(cpu) if cpu else None,
        "cpu_coverage": len(cpu) / count,
        "world_gpu_ms_per_measured_submission": sum(gpu) / complete if complete else None,
        "gpu_coverage": complete / submissions if submissions else None,
        "dropped_ms_per_second": dropped * 1000 / total_ms,
        "draw_calls_per_present": draws / count,
        "upload_bytes_per_present": uploads / count,
        **{f"peak_{k}": v for k, v in peaks.items()},
    }
    return settings, {
        "capture": Path(prefix).name, "frames": count, "duration_ms": total_ms,
        "start_turn": int(conditions[0]["turn"]), "end_turn": int(conditions[-1]["turn"]),
        "end": positions[-1], "position_changes": changes, "metrics": metrics,
    }


def compare(before, after, moving=False):
    paths = before + after
    if min(len(before), len(after)) < 2 or len({Path(p).resolve() for p in paths}) != len(paths):
        raise ValueError("use at least two distinct captures per group without reusing paths")
    baseline = None
    runs = []
    for path in paths:
        try:
            settings, run = read_run(path, moving)
        except (ValueError, KeyError, csv.Error) as exc:
            raise ValueError(f"{path}: {exc}") from exc
        if baseline is None:
            baseline = settings
        mismatch = [k for k, v in settings.items() if v != baseline[k]]
        if mismatch:
            raise ValueError(f"{path}: different {', '.join(mismatch)}")
        if runs and not math.isclose(run["duration_ms"], runs[0]["duration_ms"], rel_tol=0.02):
            raise ValueError(f"{path}: capture duration differs by more than 2%")
        runs.append(run)
    medians = {}
    for key in sorted(set().union(*(r["metrics"] for r in runs))):
        values = [r["metrics"].get(key) for r in runs]
        if None not in values:
            old, new = median(values[:len(before)]), median(values[len(before):])
            medians[key] = {"before": old, "after": new, "change": new - old}
    missing = [k for k in ("gpu", "driver", "driver_version", "vsync_actual") if not baseline[k]]
    return {"conditions": baseline, "unverified_fields": missing,
            "before": runs[:len(before)], "after": runs[len(before):], "median_of_runs": medians}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--before", nargs="+", required=True, help="baseline report prefixes")
    parser.add_argument("--after", nargs="+", required=True, help="candidate report prefixes")
    parser.add_argument("--moving", action="store_true", help="require sampled position changes")
    args = parser.parse_args()
    try:
        print(json.dumps(compare(args.before, args.after, args.moving), indent=2, allow_nan=False))
    except (ValueError, OSError) as error:
        parser.error(str(error))
