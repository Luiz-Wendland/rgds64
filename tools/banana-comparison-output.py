"""Shared JSON/Markdown report output for matched BananaOS benchmark pairs."""
import json
import statistics
from pathlib import Path

def write_report(data, out=None):
    text = json.dumps(data, indent=2, allow_nan=False)
    if out is None:
        print(text)
        return
    out.mkdir(parents=True, exist_ok=False)
    (out/"comparison.json").write_text(text+"\n")
    pairs=data["pairs"]
    lines=["# RGDS64 comparison","",f"Method: {data.get('method','normal-speed efficiency')}",
           f"Matched pairs: {len(pairs)}","",
           "| Metric | Baseline median | Candidate median | Median change |",
           "|---|---:|---:|---:|"]
    for k,v in data["median_relative_change_pct"].items():
        if all(k in p["baseline"] and k in p["candidate"] for p in pairs):
            a=statistics.median(p["baseline"][k] for p in pairs)
            b=statistics.median(p["candidate"][k] for p in pairs)
            lines.append(f"| {k} | {a:.3f} | {b:.3f} | {v:+.2f}% |")
    lines.extend(["","## Interpretation","",
        "Fewer than three pairs: diagnostic only." if len(pairs)<3 else
        "Review paired variation and gameplay fidelity before promoting an optimization.",
        "The comparison does not automatically approve or remove optimizations.",
        data.get("limits",""),""])
    (out/"comparison.md").write_text("\n".join(lines))
