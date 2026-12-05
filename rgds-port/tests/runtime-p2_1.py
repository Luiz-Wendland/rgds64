"""P2.1 shared runtime integration, strict PT_LOAD [0x10000000, 0x80000000), and qemu-aarch64 execution."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tools"))

from rgds_sdk import sdk_paths
import source_build
import source_flow as flow
import source_link as link
import source_runtime
import source_static

SDK = Path("/home/luiz/.local/state/oot-arm64-59350/sdk")
assert SDK.is_dir(), "Buildroot ARM64 SDK missing: " + str(SDK)
QEMU = shutil.which("qemu-aarch64")
assert QEMU, "qemu-aarch64 missing"


def rejected(fn):
    try:
        fn()
    except ValueError:
        return
    raise AssertionError("expected ValueError rejection")


def sha(data):
    return hashlib.sha256(data).hexdigest()


def verify_sdk(sdk_path, gate_recipe, historical=False, downloads=None):
    return {
        "release": "0.5.3.6",
        "board": "rgds-plus",
        "provenance_sha256": sha((sdk_path / "provenance.txt").read_bytes()),
    }


def verify_elf_non_pie(elf_path, sdk_path, required=()):
    data = elf_path.read_bytes()
    img = source_static.Image(data, 183)
    assert all(source_static.LOW <= va and end <= source_static.HIGH for va, end, _, _, _ in img.loads)
    return {"sha256": sha(data), "pt_load_count": len(img.loads)}


# 1. Runtime discovery, manifest and provider accounting.
rt_root = source_runtime.resolve_runtime_root()
rt_units = source_runtime.discover_units(rt_root)
assert {
    "src/rgds_crt.c",
    "src/rgds_hooks_dispatch.c",
    "src/rgds_runtime.c",
} <= set(rt_units)

acct_mm = source_runtime.provider_accounting(
    included_units={"src/code/main.c"},
    rules=["platform.flashrom-boundary@1"],
    include_runtime=True,
)
assert acct_mm["startup_crt_main"]["status"] == "SATISFIED"
assert acct_mm["startup_crt_main"]["provider"] == "runtime/src/rgds_crt.c"
assert acct_mm["game_entry_Main"]["status"] == "SELECTED"
assert len(acct_mm["port_hooks"]["dispatchers_present"]) == 12
assert acct_mm["port_hooks"]["backends_implemented"] == [
    "PortRgds_CurrentThread",
    "PortRgds_ThreadTransition",
]
assert "P2.4" in acct_mm["port_hooks"]["backends_unimplemented"]

acct_oot = source_runtime.provider_accounting(
    included_units={"src/code/other.c"},
    rules=["platform.typed-scheduler@1"],
    include_runtime=True,
)
assert acct_oot["game_entry_Main"]["status"] == "NOT_SELECTED"
assert len(acct_oot["port_hooks"]["dispatchers_present"]) == 8

with tempfile.TemporaryDirectory(prefix="rgds-p2_1-") as td:
    tmp = Path(td).resolve()
    cache_dir = tmp / "obj-cache"

    # 2. Standalone CLI prepare-runtime with Buildroot GCC 14.3.0 SDK.
    rt_out = tmp / "rt-cli"
    cli = subprocess.run(
        [
            sys.executable,
            str(ROOT / "rgds-port.py"),
            "prepare-runtime",
            "--sdk", str(SDK),
            "--output", str(rt_out),
            "--cache-dir", str(cache_dir),
            "--jobs", "2",
        ],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        check=True,
    )
    rt_cli_receipt = json.loads(cli.stdout)
    assert rt_cli_receipt["kind"] == "approved-runtime-objects"
    assert rt_cli_receipt["runtime"]["cache"]["misses"] == len(rt_units)
    assert (rt_out / "runtime-preparation.json").is_file()

    # 3. Integrated prepare_objects(..., include_runtime=True) + GBI static lowering + link_candidate.
    ws = tmp / "ws"
    tree = ws / "conversion" / "tree"
    (tree / "src" / "code").mkdir(parents=True)
    (tree / "port" / "src" / "gfx").mkdir(parents=True)
    (tree / "port" / "include").mkdir(parents=True)
    (tree / "include").mkdir(parents=True)

    main_c = tree / "src" / "code" / "main.c"
    main_c.write_text(
        '#include "rgds_runtime.h"\n'
        '#include "rgds_port_hooks.h"\n'
        '#include <stdio.h>\n'
        'typedef union { struct { unsigned w0, w1; } words; unsigned long force; } Gfx;\n'
        'unsigned g_target = 0x1234u;\n'
        'Gfx g_dl[] = {{0xDA000000u, rgds_static_word_record(&g_target, 1)}};\n'
        'void Main(void* arg) {\n'
        '    int* code = (int*)arg;\n'
        '    s32 rate = PortRgds_AudioSetRate(32000u);\n'
        '    s32 flash = PortRgds_FlashOpen();\n'
        '    if (rate != -1 || flash != -1 || g_dl[0].words.w1 == 0u) {\n'
        '        *code = 2;\n'
        '        return;\n'
        '    }\n'
        '    printf("P2.1_MAIN_OK w1=0x%08x\\n", g_dl[0].words.w1);\n'
        '    *code = 0;\n'
        '}\n'
        'static int g_exit_code = 1;\n'
        'static const rgds_game_descriptor_t g_desc = {\n'
        '    .magic = RGDS_GAME_DESCRIPTOR_MAGIC,\n'
        '    .struct_size = (uint32_t)sizeof(rgds_game_descriptor_t),\n'
        '    .abi_version = RGDS_RUNTIME_ABI_VERSION,\n'
        '    .flags = RGDS_GAME_FLAG_NONE,\n'
        '    .title_id = "TEST-P21",\n'
        '    .title_name = "P2.1 Integration Test",\n'
        '    .main_entry = Main,\n'
        '    .main_arg = &g_exit_code,\n'
        '};\n'
        'const rgds_game_descriptor_t* rgds_port_get_game_descriptor(void) {\n'
        '    return &g_desc;\n'
        '}\n'
    )

    orig_checked = flow.checked
    orig_convert = flow.convert
    orig_snapshot = flow.snapshot
    orig_tree_oid = flow.tree_oid
    fake_tree = "c" * 40
    fake_lock = {"detected": {"capabilities": ["gbi.f3dex2"]}}
    fake_report = {
        "converted_tree": fake_tree,
        "rule_order": ["gbi.packet-layout@2", "platform.flashrom-boundary@1"],
    }
    flow.checked = lambda game, workspace: ({"source": {"commit": "d" * 40}}, None, fake_lock, None)
    flow.convert = lambda game, workspace: fake_report
    flow.snapshot = lambda t: b"snap-p21"
    flow.tree_oid = lambda s: fake_tree

    try:
        sel_path = tmp / "selection.json"
        sel_path.write_text(json.dumps({
            "schema": 1,
            "converted_tree": fake_tree,
            "units": {
                "src/code/main.c": {"state": "include", "source_blob": link.blob(main_c.read_bytes())},
            },
        }))

        prep1 = source_build.prepare_objects(
            "mm-test", ws, SDK, sel_path, verify_sdk,
            destination=tmp / "out1", cache_dir=cache_dir, jobs=2, include_runtime=True,
        )
        assert prep1["kind"] == "approved-objects"
        assert prep1["runtime"]["included"] is True
        assert prep1["runtime"]["providers"]["startup_crt_main"]["status"] == "SATISFIED"
        assert prep1["runtime"]["providers"]["game_entry_Main"]["status"] == "SELECTED"
        assert prep1["runtime"]["cache"]["hits"] == len(rt_units)  # reused from standalone prepare-runtime
        assert prep1["cache"]["donor"]["misses"] == 1
        assert prep1["static_records_total"] == 1
        assert set(prep1["units"]) == {f"runtime/{u}" for u in rt_units} | {"src/code/main.c"}

        # Second run hits all units from cache.
        prep2 = source_build.prepare_objects(
            "mm-test", ws, SDK, sel_path, verify_sdk,
            destination=tmp / "out2", cache_dir=cache_dir, jobs=2, include_runtime=True,
        )
        assert prep2["cache"]["hits"] == len(prep1["units"]) and prep2["cache"]["misses"] == 0
        assert prep1["units"] == prep2["units"]

        # Link with Buildroot GCC 14.3.0 -> non-PIE ET_EXEC in [0x10000000, 0x80000000).
        elf_out = tmp / "out1" / "candidate.elf"
        link_receipt = source_build.link_candidate(
            "mm-test", ws, SDK, tmp / "out1" / "object-preparation.json",
            verify_elf_non_pie, verify_sdk, destination=elf_out,
        )
        assert link_receipt["link"]["elf_type"] == "ET_EXEC"
        assert link_receipt["link"]["pie"] is False
        assert link_receipt["link"]["pt_load_bounds"] == {"min": 0x10000000, "max": 0x80000000}
        assert link_receipt["link"]["static_records"] == 1
        assert link_receipt["runtime"]["included"] is True

        # 4. Negative controls on PT_LOAD bounds and PIE.
        cc = sdk_paths(SDK, ("CMAKE_C_COMPILER", "CMAKE_SYSROOT"), make_safe=True)
        gcc = cc["CMAKE_C_COMPILER"]
        sysroot = cc["CMAKE_SYSROOT"]
        rpath_flags = [
            "-Wl,-rpath-link," + str((SDK / "rootfs/lib").resolve()),
            "-Wl,-rpath-link," + str((SDK / "rootfs/usr/lib").resolve()),
        ]
        rejected(lambda: link.link_objects(
            [gcc], tmp / "out1" / "objects", prep1["units"], tmp / "high.elf",
            ["-Wl,-Ttext-segment=0x80000000", *rpath_flags],
        ))
        rejected(lambda: link.link_objects(
            [gcc], tmp / "out1" / "objects", prep1["units"], tmp / "low.elf",
            ["-Wl,-Ttext-segment=0x08000000", *rpath_flags],
        ))
        rejected(lambda: link.link_objects(
            [gcc], tmp / "out1" / "objects", prep1["units"], tmp / "pie.elf",
            ["-pie", *rpath_flags],
        ))

        # 5. Execute linked ARM64 ELF under qemu-aarch64.
        run_res = subprocess.run(
            [QEMU, "-L", str(sysroot), str(elf_out)],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            check=True,
        )
        assert "P2.1_MAIN_OK" in run_res.stdout, run_res.stdout
    finally:
        flow.checked = orig_checked
        flow.convert = orig_convert
        flow.snapshot = orig_snapshot
        flow.tree_oid = orig_tree_oid

print("P2.1 shared runtime integration, strict PT_LOAD bounds, and qemu-aarch64 execution PASS")
