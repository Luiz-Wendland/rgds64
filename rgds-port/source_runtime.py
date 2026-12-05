"""P2.1 shared native runtime registration, provenance and incremental compilation.

Registers rgds-port/runtime/src/*.c and rgds-port/runtime/include as an explicit,
provenance-verified unit set for prepare-objects and link-objects, and reports
provider accounting for CRT main, donor Main, and PortRgds_* dispatchers.
"""
import json
from pathlib import Path
import tempfile

from rgds_sdk import sdk_paths
import source_link
import source_object_inputs
import source_platform

DEFAULT_RUNTIME_ROOT = Path(__file__).resolve().parent / "runtime"
REQUIRED_HEADERS = (
    "include/rgds_runtime_abi.h",
    "include/rgds_runtime.h",
    "include/rgds_port_hooks.h",
    "include/rgds_ostask.h",
    "include/rgds_memory.h",
    "include/rgds_dma_vrom.h",
    "include/rgds_events.h",
    "include/rgds_scheduler.h",
    "include/rgds_core_subsystem.h",
    "include/rgds_recon_gfx.h",
    "include/rgds_recon_game.h",
    "include/rgds_firstboot.h",
    "include/rgds_rom_wire.h",
)
REQUIRED_SOURCES = (
    "src/rgds_runtime.c",
    "src/rgds_crt.c",
    "src/rgds_hooks_dispatch.c",
    "src/rgds_memory.c",
    "src/rgds_dma_vrom.c",
    "src/rgds_events.c",
    "src/rgds_scheduler.c",
    "src/rgds_core_subsystem.c",
    "src/rgds_recon_gfx.c",
    "src/rgds_recon_game.c",
    "src/rgds_firstboot.c",
    "src/rgds_firstboot_cache.c",
    "src/rgds_firstboot_sha256.c",
    "src/rgds_rom_wire.c",
)
CORE_BOUND_HOOKS = (
    "PortRgds_CurrentThread",
    "PortRgds_ThreadTransition",
)
RUNTIME_UNIT_PREFIX = "runtime/"
RUNTIME_FLAGS = (
    "-mcpu=cortex-a55",
    "-std=gnu11",
    "-O2",
    "-fno-common",
    "-fno-strict-aliasing",
    "-Wall",
    "-Wextra",
    "-Werror",
)
SUBSYSTEM_STATUS = {
    "P2.1": {
        "name": "core-runtime",
        "state": "IMPLEMENTED",
        "providers": ["src/rgds_runtime.c", "src/rgds_crt.c", "src/rgds_hooks_dispatch.c"],
    },
    "P2.2": {
        "name": "memory-dma-vrom-threads-timers",
        "state": "IMPLEMENTED",
        "providers": [
            "src/rgds_memory.c",
            "src/rgds_dma_vrom.c",
            "src/rgds_events.c",
            "src/rgds_scheduler.c",
            "src/rgds_core_subsystem.c",
        ],
    },
    "P2.3": {
        "name": "asset-recon",
        "state": "IMPLEMENTED",
        "providers": [
            "src/rgds_recon_gfx.c",
            "src/rgds_recon_game.c",
            "src/rgds_firstboot.c",
            "src/rgds_firstboot_cache.c",
            "src/rgds_firstboot_sha256.c",
            "src/rgds_rom_wire.c",
        ],
    },
    "P2.4": {"name": "video-rgds64", "state": "UNIMPLEMENTED", "status_code": "RGDS_ERR_UNIMPLEMENTED"},
    "P2.5": {"name": "audio", "state": "UNIMPLEMENTED", "status_code": "RGDS_ERR_UNIMPLEMENTED"},
    "P2.6": {"name": "input-dual-screen-touch", "state": "UNIMPLEMENTED", "status_code": "RGDS_ERR_UNIMPLEMENTED"},
    "P2.7": {"name": "save-sram-flashram", "state": "UNIMPLEMENTED", "status_code": "RGDS_ERR_UNIMPLEMENTED"},
}


def need(ok, message):
    if not ok:
        raise ValueError(message)


def resolve_runtime_root(runtime_root=None):
    """Validate and return the resolved shared runtime directory."""
    root = (DEFAULT_RUNTIME_ROOT if runtime_root is None else Path(runtime_root)).resolve(strict=True)
    need(root.is_dir() and not root.is_symlink(), "invalid runtime root directory")
    for sub in ("include", "src"):
        d = root / sub
        need(d.is_dir() and not d.is_symlink(), "missing runtime directory: " + sub)
    for rel in (*REQUIRED_HEADERS, *REQUIRED_SOURCES):
        p = root / rel
        need(p.is_file() and not p.is_symlink() and p.resolve() == p, "missing or symlinked runtime file: " + rel)
    return root


def discover_units(runtime_root=None):
    """Return {rel_path: git_blob_sha1} for all C translation units in runtime/src."""
    root = resolve_runtime_root(runtime_root)
    src_dir = root / "src"
    units = {}
    for path in sorted(src_dir.glob("*.c")):
        need(path.is_file() and not path.is_symlink() and path.resolve() == path,
             "invalid runtime source file: " + path.name)
        rel = path.relative_to(root).as_posix()
        units[rel] = source_link.blob(path.read_bytes())
    for req in REQUIRED_SOURCES:
        need(req in units, "missing required runtime unit: " + req)
    return units


def runtime_manifest(runtime_root=None):
    """Build SHA-256 manifest and deterministic tree digest over runtime include/ and src/."""
    root = resolve_runtime_root(runtime_root)
    _, files = source_object_inputs.manifest(
        root, include_file=lambda parts: bool(parts) and parts[0] in ("include", "src")
    )
    tree_sha256 = source_link.sha(source_link.canonical_bytes(sorted(files.items())))
    return root, files, tree_sha256


def provider_accounting(included_units=None, rules=None, include_runtime=True):
    """Account for CRT main, donor Main, and PortRgds_* dispatchers vs unimplemented backends."""
    required_hooks = set(source_platform.BASE_HOOKS)
    if rules is None or "platform.flashrom-boundary@1" in rules:
        required_hooks |= set(source_platform.FLASH_HOOKS)
    required_sorted = sorted(required_hooks)

    if included_units is None:
        main_entry = {"symbol": "Main", "status": "NOT_CHECKED", "expected_provider": "src/code/main.c"}
    elif "src/code/main.c" in included_units:
        main_entry = {"symbol": "Main", "status": "SELECTED", "provider": "src/code/main.c"}
    else:
        main_entry = {"symbol": "Main", "status": "NOT_SELECTED", "expected_provider": "src/code/main.c"}

    return {
        "startup_crt_main": {
            "symbol": "main",
            "status": "SATISFIED" if include_runtime else "MISSING",
            "provider": "runtime/src/rgds_crt.c" if include_runtime else None,
        },
        "game_entry_Main": main_entry,
        "port_hooks": {
            "required": required_sorted,
            "dispatchers_present": required_sorted if include_runtime else [],
            "dispatcher_provider": "runtime/src/rgds_hooks_dispatch.c" if include_runtime else None,
            "backends_implemented": sorted(h for h in CORE_BOUND_HOOKS if h in required_hooks) if include_runtime else [],
            "dispatch_mode": "core-bound-plus-fail-closed" if include_runtime else "missing",
            "backends_unimplemented": ["P2.4", "P2.5", "P2.6", "P2.7"],
        },
        "subsystems": SUBSYSTEM_STATUS,
    }


def compile_runtime(cc, destination, sdk, *, runtime_root=None, cache_dir=None,
                    sdk_id=None, jobs=None, extra_flags=()):
    """Compile shared runtime C units into destination using provenance-verified inputs."""
    root, files, tree_sha256 = runtime_manifest(runtime_root)
    units = discover_units(root)
    flags = [*RUNTIME_FLAGS, "-I", "include", *extra_flags]
    approved_inputs = {"source": (root, files)}
    approved_inputs.update(source_object_inputs.sdk_inputs(sdk))
    stats = {}
    rows = source_link.compile_units(
        cc, root, units, destination, flags, approved_inputs,
        cache_dir=cache_dir, sdk_id=sdk_id, rules_id={"runtime_tree": tree_sha256},
        stats=stats, jobs=jobs,
    )
    meta = {
        "included": True,
        "runtime_root": str(root),
        "include_dir": str((root / "include").resolve()),
        "runtime_tree": tree_sha256,
        "flags": flags,
        "units": sorted(RUNTIME_UNIT_PREFIX + u for u in rows),
        "cache": stats,
    }
    return rows, meta


def prepare_runtime(sdk, verify_sdk, destination, *, runtime_root=None,
                    cache_dir=None, downloads=None, jobs=None):
    """Prepare standalone provenance-verified AArch64 ET_REL objects for the shared runtime."""
    sdk = Path(sdk).resolve(strict=True)
    sdk_receipt = verify_sdk(sdk, {"sdk": {"selection": "registered"}}, False, downloads)
    paths = sdk_paths(sdk, ("CMAKE_C_COMPILER",), make_safe=True)
    cc = paths["CMAKE_C_COMPILER"]

    out_root = Path(destination).absolute()
    objects_dir = out_root / "objects"
    receipt_path = out_root / "runtime-preparation.json"
    need(not objects_dir.exists() and not objects_dir.is_symlink(),
         "runtime objects already exist at destination")
    need(not receipt_path.exists() and not receipt_path.is_symlink(),
         "runtime preparation receipt already exists at destination")
    out_root.mkdir(parents=True, exist_ok=True)

    sdk_id = {"release": sdk_receipt["release"], "provenance_sha256": sdk_receipt["provenance_sha256"]}
    with tempfile.TemporaryDirectory(prefix=".rgds-runtime-", dir=out_root) as td:
        stage_obj = Path(td) / "objects"
        rows, meta = compile_runtime(
            [cc], stage_obj, sdk, runtime_root=runtime_root,
            cache_dir=cache_dir, sdk_id=sdk_id, jobs=jobs,
        )
        stage_obj.rename(objects_dir)

    prefixed_rows = {RUNTIME_UNIT_PREFIX + k: v for k, v in sorted(rows.items())}
    meta["providers"] = provider_accounting(include_runtime=True)
    receipt = {
        "schema": 1,
        "kind": "approved-runtime-objects",
        "object_class": "approved",
        "diagnostic_objects_separated": True,
        "sdk": sdk_receipt,
        "runtime": meta,
        "units": prefixed_rows,
        "static_records_total": sum(row["static_records"] for row in prefixed_rows.values()),
        "objects_dir": str(objects_dir),
        "full_game_link": False,
        "rom_free_proven": False,
        "release_allowed": False,
    }
    receipt_path.write_bytes(source_link.canonical_bytes(receipt))
    return receipt
