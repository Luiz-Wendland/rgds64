#!/usr/bin/env python3
"""Summarize a PRIVATE RGDS64 diagnostic corpus on the PC, no dependencies
unless paired reference PNGs are requested (then Pillow is required).
Never treats experimental images or wall-time replay samples as gameplay.
"""
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
import re
import statistics
import sys


SIZE = (320, 240)
HEADER = b"P6\n320 240\n255\n"
EXPERIMENTS = ("decal-no-depth", "decal-no-alpha", "skip-blended-fill", "decal-tolerance")
REQUIRED = {"normal", "timing", "repeat", "profile", "resident", "resident-profile", "inspect",
            *("experiment-" + name for name in EXPERIMENTS)}
KEY_VALUE = re.compile(r"([A-Za-z_][A-Za-z_0-9]*)=([^\s]+)")


def read_ppm(path):
    data = path.read_bytes()
    if not data.startswith(HEADER) or len(data) != len(HEADER) + SIZE[0] * SIZE[1] * 3:
        raise ValueError(f"invalid 320x240 RGB PPM: {path.name}")
    return data[len(HEADER):]


def capture_hash(case):
    value = (case / "capture.sha256").read_text().split()[0]
    if not re.fullmatch(r"[0-9a-f]{64}", value):
        raise ValueError("invalid capture hash")
    return value


def paired(case, root):
    other = root / case.name
    if capture_hash(other) != capture_hash(case):
        raise ValueError("paired capture SHA-256 differs")
    return other


def read_png(path):
    from PIL import Image
    with Image.open(path) as image:
        if image.format != "PNG" or image.size != SIZE:
            raise ValueError("paired PNG must be 320x240")
        return image.convert("RGB").tobytes()


def metrics(a, b):
    if len(a) != len(b) or not a:
        raise ValueError("different image dimensions")
    errors = [abs(x - y) for x, y in zip(a, b)]
    maxima = [max(errors[i:i+3]) for i in range(0, len(errors), 3)]
    return {"rgb_mae": sum(errors) / len(errors),
            "rgb_rmse": math.sqrt(sum(x*x for x in errors) / len(errors)),
            "max_channel_error": max(maxima),
            "changed_pixel_fraction": sum(x != 0 for x in maxima) / len(maxima),
            "pixel_fraction_max_error_gt_8": sum(x > 8 for x in maxima) / len(maxima),
            "pixel_fraction_max_error_gt_32": sum(x > 32 for x in maxima) / len(maxima)}


def fields(log, prefix):
    return [dict(KEY_VALUE.findall(line)) for line in log.splitlines()
            if line.startswith(prefix)]


def numeric(value):
    try:
        if re.fullmatch(r"[0-9]+", value):
            return int(value)
        number = float(value)
        if math.isfinite(number):
            return number
    except ValueError:
        pass
    return value


def converted(row):
    return {k: numeric(v) for k, v in row.items()}


def warm_summary(rows):
    if len(rows) < 2:
        raise ValueError("expected cold sample and warm samples")
    if any(r.get("iteration") != str(i+1) or
           r.get("phase") != ("warm" if i else "cold") or
           r.get("rgba_match") != "1" for i, r in enumerate(rows)):
        raise ValueError("invalid repeat sample sequence")
    keys = ("reset", "interpret_submit", "flush_target", "gpu_wait", "readback",
            "shader_hits", "shader_misses", "draws", "upload_bytes", "readbacks",
            "cpu_texture_decodes", "cpu_texture_decode_ms",
            "program_binds", "texture_binds", "uniform_updates", "vertex_orphans")
    cold = {k: float(rows[0][k]) for k in keys}
    warm = {k: [float(row[k]) for row in rows[1:]] for k in keys}
    if any(not math.isfinite(v) or v < 0 for v in cold.values()) or any(
            not math.isfinite(v) or v < 0 for values in warm.values() for v in values):
        raise ValueError("invalid repeat sample")
    return {"cold": cold, "warm_count": len(rows)-1,
            "warm_median": {k: statistics.median(v) for k, v in warm.items()},
            "warm_min": {k: min(v) for k, v in warm.items()},
            "warm_max": {k: max(v) for k, v in warm.items()},
            "samples": [converted(r) for r in rows]}


def profile_summary(rows):
    if len(rows) < 2:
        raise ValueError("missing per-iteration host profiles")
    keys = ("shader_build", "draw_driver", "texture_create", "target_alloc",
            "color_upload", "target_bind", "clear", "tex_resolve", "shader_builds",
            "shader_evictions", "texture_creates", "texture_bytes",
            "color_upload_bytes", "target_allocs", "texture_hits", "texture_evictions",
            "tex_resolve_calls")
    values = [{k: float(r[k]) for k in keys} for r in rows]
    if any(not math.isfinite(v) or v < 0 for r in values for v in r.values()):
        raise ValueError("invalid host profile")
    return {"cold": values[0], "warm_median": {
        k: statistics.median(r[k] for r in values[1:]) for k in keys},
        "samples": values}


def sample(rgb, x, y):
    offset = (y * SIZE[0] + x) * 3
    return list(rgb[offset:offset+3])


def inspect_case(case, references, previous):
    record = {"case": case.name, "errors": [], "modes": {}, "probes": {}}
    errors = record["errors"]
    normal = reference = None
    try:
        record["capture_sha256"] = capture_hash(case)
        with (case / "status.tsv").open(newline="") as stream:
            rows = list(csv.DictReader(stream, delimiter="\t"))
        modes = [row["mode"] for row in rows]
        if len(set(modes)) != len(modes) or not REQUIRED.issubset(modes):
            raise ValueError("missing or duplicate diagnostic modes")
        if any(mode not in REQUIRED and not re.fullmatch(r"probe-[0-9]+,[0-9]+", mode)
               for mode in modes):
            raise ValueError("invalid mode name")
        normal = read_ppm(case / "normal.ppm") if next(
            row for row in rows if row["mode"] == "normal")["exit"] == "0" else None
    except (OSError, ValueError, KeyError, IndexError) as exc:
        errors.append(str(exc))
        return record
    if normal is None:
        errors.append("normal replay failed")
    if references:
        try:
            reference = read_png(paired(case, references) / "software.png")
            if normal is not None:
                record["normal_vs_software"] = metrics(reference, normal)
        except (OSError, ValueError, ImportError, IndexError) as exc:
            errors.append(f"software reference: {exc}")
    if previous:
        try:
            old = read_ppm(paired(case, previous) / "gpu.ppm")
            if normal is not None:
                record["normal_vs_previous"] = metrics(old, normal)
                record["previous_byte_identical"] = old == normal
                if old != normal:
                    errors.append("normal differs from previous GPU baseline")
        except (OSError, ValueError, IndexError) as exc:
            errors.append(f"previous baseline: {exc}")
    for row in rows:
        mode = row["mode"]
        result = {"exit": int(row["exit"]), "reported_image_vs_normal": row["image_vs_normal"]}
        record["modes"][mode] = result
        try:
            log = (case / (mode + ".log")).read_text(errors="replace")
            result["renderer"] = next((line.removeprefix("renderer: ") for line in log.splitlines()
                                       if line.startswith("renderer: ")), None)
            if result["exit"] != 0:
                raise ValueError(f"exit {result['exit']}")
            if not result["renderer"]:
                raise ValueError("missing GL renderer")
            rgb = read_ppm(case / (mode + ".ppm"))
            result["rgb_sha256"] = hashlib.sha256(rgb).hexdigest()
            if normal is not None:
                result["byte_identical_rgb"] = rgb == normal
                if mode != "normal" and not mode.startswith("experiment-") and rgb != normal:
                    raise ValueError("diagnostic mode changed baseline pixels")
            if mode == "timing":
                values = fields(log, "Cold replay wall ms:")
                if len(values) != 1:
                    raise ValueError("missing cold timing")
                result["cold_wall_ms"] = converted(values[0])
            elif mode in ("repeat", "profile", "resident", "resident-profile"):
                repeated = fields(log, "Repeat wall ms:")
                result["repeat_wall"] = warm_summary(repeated)
                expected_resident = "1" if mode.startswith("resident") else "0"
                if any(row.get("resident") != expected_resident for row in repeated):
                    raise ValueError("wrong resource lifetime mode")
                if mode in ("profile", "resident-profile"):
                    profiled = fields(log, "Profile host ms:")
                    if len(profiled) != len(repeated):
                        raise ValueError("profile and repeat count differ")
                    result["host_profile"] = profile_summary(profiled)
            elif mode == "inspect":
                values = fields(log, "Inspect summary:")
                if len(values) != 1:
                    raise ValueError("missing inspect summary")
                result["inspect"] = converted(values[0])
                result["states"] = len(fields(log, "Inspect state:"))
                result["opcodes"] = len(fields(log, "Inspect opcode:"))
            elif mode.startswith("experiment-"):
                values = fields(log, "Experiment:")
                if len(values) != 1 or values[0].get("non_reference") != "1":
                    raise ValueError("missing experimental-mode marker")
                result["experiment"] = converted(values[0])
                if normal is not None:
                    result["vs_normal"] = metrics(normal, rgb)
                if reference is not None:
                    result["vs_software"] = metrics(reference, rgb)
            elif mode.startswith("probe-"):
                x, y = map(int, mode.removeprefix("probe-").split(","))
                if not (0 <= x < SIZE[0] and 0 <= y < SIZE[1]):
                    raise ValueError("probe outside frame")
                values = fields(log, "Probe summary:")
                if len(values) != 1:
                    raise ValueError("missing probe summary")
                probe = {k: numeric(v) for k, v in values[0].items() if k != "output_target"}
                probe["xy"] = [x, y]
                if normal is not None:
                    probe["normal_rgb"] = sample(normal, x, y)
                if reference is not None:
                    probe["software_rgb"] = sample(reference, x, y)
                for name in EXPERIMENTS:
                    variant = record["modes"].get("experiment-" + name, {})
                    if variant.get("exit") == 0 and "error" not in variant:
                        probe[name + "_rgb"] = sample(read_ppm(case / ("experiment-" + name + ".ppm")), x, y)
                record["probes"][mode] = probe
        except (OSError, ValueError, KeyError, IndexError) as exc:
            result["error"] = str(exc)
            errors.append(f"{mode}: {exc}")
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("corpus", type=Path)
    parser.add_argument("--references", type=Path, help="paired case-NNNN/capture.sha256 and software.png")
    parser.add_argument("--previous", type=Path, help="paired case-NNNN/capture.sha256 and gpu.ppm")
    parser.add_argument("--out", type=Path, help="JSON output path (default corpus/diagnostics-summary.json)")
    args = parser.parse_args()
    cases = sorted(p for p in args.corpus.iterdir() if p.is_dir() and re.fullmatch(r"case-[0-9]{4}", p.name))
    if not cases:
        parser.error("no case directories")
    report = {"resolution": list(SIZE), "replay_not_gameplay": True,
              "host_timings_not_gpu_queries": True, "experiments_not_reference": True,
              "cases": [inspect_case(p, args.references, args.previous) for p in cases]}
    output = args.out or args.corpus / "diagnostics-summary.json"
    output.write_text(json.dumps(report, indent=2) + "\n")
    print("Case | cold submit ms | warm (programs only) ms | warm (resident) ms | errors")
    for record in report["cases"]:
        data = record["modes"].get("repeat", {}).get("repeat_wall", {})
        cold = data.get("cold", {}).get("interpret_submit")
        warm = data.get("warm_median", {}).get("interpret_submit")
        resident = record["modes"].get("resident", {}).get("repeat_wall", {}).get("warm_median", {}).get("interpret_submit")
        values = ["-" if value is None else f"{value:.2f}" for value in (cold, warm, resident)]
        print(f"{record['case']} | {' | '.join(values)} | {len(record['errors'])}")
    print(f"Private report: {output}")
    return int(any(record["errors"] for record in report["cases"]))


if __name__ == "__main__":
    sys.exit(main())
