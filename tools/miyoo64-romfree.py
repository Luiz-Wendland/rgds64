#!/usr/bin/env python3
"""Cross-compile a port's available C code and link its platform, without a ROM."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import re
import runpy
import shlex
import subprocess
import sys
import tempfile

BASE = runpy.run_path(str(Path(__file__).with_name("miyoo64-port.py")))
MAKE_NAMES = re.compile(r"^[A-Z_][A-Z_0-9]*$")
MAKE_TARGET = re.compile(r"^[a-z][a-z0-9-]*$")
MISSING = re.compile(r"fatal error: ([^:\n]+): No such file or directory")


def make_inventory(cwd, args, names):
    if any(not MAKE_NAMES.fullmatch(name) for name in names):
        raise ValueError("invalid Make variable in recipe")
    out = BASE["output"]("make", *args, *("print-" + name for name in names), cwd=cwd)
    values = {}
    for name in names:
        match = re.search(r"^" + name + r" is a .* variable set to \[(.*?)\]$", out, re.M)
        if not match:
            raise ValueError(f"could not read Make variable {name}")
        values[name] = shlex.split(match[1])
    return values


def inside(root, name):
    result = (root / name).resolve()
    if result == root or not result.is_relative_to(root):
        raise ValueError("unsafe path in ROM-free recipe")
    return result


def generate_headers(cwd, build_dir, spec, cc, cppflags):
    if spec.get("text_headers"):
        BASE["run"]("make", "-s", "-C", "tools", "textconv", cwd=cwd)
        for charmap, src, dst in spec["text_headers"]:
            output = inside(build_dir, dst)
            output.parent.mkdir(parents=True, exist_ok=True)
            BASE["run"](cwd / "tools/textconv", inside(cwd, charmap),
                        inside(cwd, src), output, cwd=cwd)
    if spec.get("level_header"):
        src, dst = spec["level_header"]
        lines = BASE["output"](cc, "-E", "-x", "c", *cppflags, "-I.",
                               inside(cwd, src), cwd=cwd).splitlines()
        if any(not re.fullmatch(r"[A-Za-z0-9_./-]+", line.strip())
               for line in lines if line.strip()):
            raise ValueError("unexpected token generating level headers")
        output = inside(build_dir, dst)
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_text("".join(f'#include "{line.strip()}"\n'
                                  for line in lines if line.strip()))


def execute(game, work, sdk, jobs, report_path):
    recipe, cfg, identity = BASE["manifest"](game)
    probe = json.loads((recipe / "romfree.json").read_text())
    if probe["schema"] != 1:
        raise ValueError("unsupported ROM-free recipe")
    root = BASE["checked_work"](cfg, identity, work)
    cwd = inside(root, cfg["build"]["directory"])
    sdk_vars = BASE["sdk_arguments"](sdk)
    makefile = cfg["build"].get("makefile")
    args = (["-f", str(inside(cwd, makefile))] if makefile else [])
    args += [f"{k}={v}" for k, v in (sdk_vars | cfg["build"]["make_variables"]).items()]
    names = probe["make_source_lists"]
    make_names = ["CFLAGS", "BUILD_DIR", *names]
    if probe.get("level_header"):
        make_names += ["CPPFLAGS"]
    inv = make_inventory(cwd, args, make_names)
    if len(inv["BUILD_DIR"]) != 1:
        raise ValueError("invalid Make build directory")
    cc = sdk_vars["BANANA_CC"]
    flags = inv["CFLAGS"]
    targets = probe.get("make_header_targets", [])
    if any(not MAKE_TARGET.fullmatch(target) for target in targets):
        raise ValueError("invalid generated header target in ROM-free recipe")
    if targets:
        BASE["run"]("make", "-s", *args, *targets, cwd=cwd)
    generate_headers(cwd, inside(cwd, inv["BUILD_DIR"][0]), probe, cc, inv.get("CPPFLAGS", []))
    sources = sorted({src for name in names for src in inv[name]})
    if not sources or any(inside(cwd, src).suffix != ".c" for src in sources):
        raise ValueError("unexpected C source list")
    assets = re.compile(probe["generated_asset_include"])
    with tempfile.TemporaryDirectory(prefix="rgds-romfree-") as temporary:
        tmp = Path(temporary)
        objects = {src: tmp / f"{i}.o" for i, src in enumerate(sources)}

        def compile_one(src):
            r = subprocess.run([cc, *flags, "-fdiagnostics-color=never", "-c", src,
                                "-o", str(objects[src])], cwd=cwd, text=True,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            missing = MISSING.search(r.stdout)
            if r.returncode == 0:
                status = "compiled"
            elif missing and assets.fullmatch(missing[1]):
                status = "needs-generated-asset"
            else:
                status = "error"
            return {"source": src, "status": status, "compiler_output": r.stdout}

        with ThreadPoolExecutor(max_workers=jobs) as workers:
            units = list(workers.map(compile_one, sources))
        link = probe["link"]
        platform = next((x for x in units if x["source"] == link["unit"]), None)
        if platform is None or platform["status"] != "compiled":
            raise ValueError("platform translation unit did not compile")
        private_units = link.get("extra_units", [])
        status_by_source = {u["source"]: u["status"] for u in units}
        if any(status_by_source.get(unit) != "compiled" for unit in private_units):
            raise ValueError("a requested platform dependency did not compile")
        binary = tmp / "platform-link-probe"
        BASE["run"](cc, *flags, "-I" + str(inside(cwd, link["include"])),
                    inside(recipe, link["probe"]), objects[link["unit"]], *(objects[unit] for unit in private_units),
                    *shlex.split(sdk_vars["BANANA_LINK_PATHS"]),
                    *(sdk_vars[key] for key in link.get("sdk_libraries", ["BANANA_SDL", "BANANA_GLES"])),
                    *("-l" + name for name in link.get("system_libraries", [])),
                    "-o", binary, cwd=cwd)
        elf = BASE["output"]("readelf", "-h", binary)
        dyn = BASE["output"]("readelf", "-d", binary)
        needed = re.findall(r"Shared library: \[([^\]]+)\]", dyn)
        if ("ELF64" not in elf or "AArch64" not in elf or "(RPATH)" in dyn or "(RUNPATH)" in dyn
                or not set(link["needed"]).issubset(needed)):
            raise ValueError("unexpected ROM-free platform probe ELF dependencies")

    counts = {kind: sum(u["status"] == kind for u in units)
              for kind in ("compiled", "needs-generated-asset", "error")}
    report = {"game": game, "recipe_sha256": identity, "counts": counts,
              "platform_probe": {"linked": True, "executed": False, "needed": needed},
              "full_game_linked": False, "units": units}
    with report_path.open("x", encoding="utf-8") as f:
        json.dump(report, f, indent=2)
        f.write("\n")
    print(f'{game}: {counts["compiled"]} C objects; '
          f'{counts["needs-generated-asset"]} need generated assets; '
          f'{counts["error"]} other compiler failures.')
    print("Platform probe linked; not executed. Full game not linked.")
    return int(counts["error"] != 0)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("game")
    ap.add_argument("work", type=Path)
    ap.add_argument("sdk", type=Path)
    ap.add_argument("report", type=Path)
    ap.add_argument("--jobs", type=int, default=4)
    args = ap.parse_args()
    try:
        if not 1 <= args.jobs <= 32:
            raise ValueError("--jobs must be between 1 and 32")
        report = args.report.resolve()
        if report.exists() or report.is_relative_to(BASE["ROOT"]):
            raise ValueError("use a new local report path outside this repository")
        return execute(args.game, args.work.resolve(), args.sdk.resolve(), args.jobs, report)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as exc:
        print(f"miyoo64-romfree: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
