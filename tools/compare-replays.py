#!/usr/bin/env python3
"""Compare local corpus output; never treats pixel metrics as acceptance."""
import argparse
import json
import math
from pathlib import Path
import re
import sys

from PIL import Image

SIZE = (320, 240)


def rgb(path, fmt):
    with Image.open(path) as image:
        if image.size != SIZE or image.format != fmt or image.mode != "RGB":
            raise ValueError(f"expected {fmt} RGB {SIZE}, got {image.format} {image.mode} {image.size}")
        return image.tobytes()


def compare(reference, gpu):
    n = SIZE[0] * SIZE[1]
    if len(reference) != n * 3 or len(gpu) != n * 3:
        raise ValueError("incorrect RGB length")
    delta = bytes(abs(a-b) for a, b in zip(reference, gpu))
    peaks = [max(delta[i:i+3]) for i in range(0, len(delta), 3)]
    # The software framebuffer is RGBA5551 expanded to RGB8. Compare high
    # five bits as a separate metric; do not hide the original differences.
    equal5 = sum(all((reference[i+j] >> 3) == (gpu[i+j] >> 3) for j in range(3))
                 for i in range(0, len(delta), 3))
    return {
        "rgb_mae": sum(delta) / len(delta),
        "rgb_rmse": math.sqrt(sum(x*x for x in delta) / len(delta)),
        "max_channel_error": max(delta),
        "exact_pixel_fraction": peaks.count(0) / n,
        "rgb5_equal_pixel_fraction": equal5 / n,
        "pixel_fraction_max_error_gt_8": sum(x > 8 for x in peaks) / n,
        "pixel_fraction_max_error_gt_32": sum(x > 32 for x in peaks) / n,
    }, delta


def inspect(case, gpu_case):
    record = {"case": case.name, "status": "incomplete"}
    try:
        ref_hash = (case / "capture.sha256").read_text().split()[0]
        gpu_hash = (gpu_case / "capture.sha256").read_text().split()[0]
        if not re.fullmatch(r"[0-9a-f]{64}", ref_hash) or ref_hash != gpu_hash:
            raise ValueError("capture SHA-256 mismatch")
        record["capture_sha256"] = ref_hash
        sw_status = (case / "status.txt").read_text().splitlines()
        gpu_status = (gpu_case / "status.txt").read_text().splitlines()
        if "software=0" not in sw_status or "gpu=0" not in gpu_status:
            raise ValueError(f"software: {sw_status}; GPU: {gpu_status}")
        software_log = (case / "software.log").read_text(errors="replace")
        gpu_log = (gpu_case / "gpu.log").read_text(errors="replace")
        if not re.search(r"\bruins=0(?:\s|$)", software_log):
            raise ValueError("software reference did not report zero bad commands")
        for key, prefix in (("renderer", "renderer:"), ("gpu_counters", "GPU preview:"),
                            ("approximations", "Approximations:")):
            line = next((line for line in gpu_log.splitlines() if line.startswith(prefix)), None)
            if line is None:
                raise ValueError(f"missing {prefix} in GPU log")
            record[key] = line[len(prefix):].strip()
        reference = rgb(case / "software.png", "PNG")
        gpu = rgb(gpu_case / "gpu.ppm", "PPM")
        metrics, delta = compare(reference, gpu)
        panel = Image.new("RGB", (SIZE[0]*3, SIZE[1]))
        for i, pixels in enumerate((reference, gpu, bytes(min(x*4, 255) for x in delta))):
            panel.paste(Image.frombytes("RGB", SIZE, pixels), (i*SIZE[0], 0))
        panel.save(case / "comparison.png")
        record.update(status="compared", **metrics)
    except (OSError, ValueError, IndexError) as exc:
        record["reason"] = str(exc)
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("corpus", type=Path)
    parser.add_argument("--gpu-corpus", type=Path, help="separate GPU run, same captures/order")
    args = parser.parse_args()
    cases = sorted(p for p in args.corpus.glob("case-*") if p.is_dir())
    if not cases:
        parser.error("no case directories found")
    gpu_root = args.gpu_corpus or args.corpus
    if {p.name for p in gpu_root.glob("case-*") if p.is_dir()} != {p.name for p in cases}:
        parser.error("corpus case sets differ")
    records = [inspect(case, gpu_root / case.name) for case in cases]
    report = {"resolution": list(SIZE), "comparison_is_not_acceptance": True, "cases": records}
    (args.corpus / "comparison.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))
    return int(any(r["status"] != "compared" for r in records))


if __name__ == "__main__":
    sys.exit(main())
