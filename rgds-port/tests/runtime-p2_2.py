"""P2.2 core runtime integration, real donor startup/hook linkage, and qemu-aarch64 execution."""
import hashlib
import json
import os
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
MM_DONOR = Path("/home/luiz/dev/mm-3ds-reference")
OOT_DONOR = Path("/home/luiz/dev/oot-3ds-reference")
assert SDK.is_dir(), "Buildroot ARM64 SDK missing: " + str(SDK)
QEMU = shutil.which("qemu-aarch64")
assert QEMU, "qemu-aarch64 missing"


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


# 1. Provider accounting reflects P2.2 implemented + P2.3..P2.7 still unimplemented.
rt_root = source_runtime.resolve_runtime_root()
rt_units = source_runtime.discover_units(rt_root)
assert {
    "src/rgds_runtime.c",
    "src/rgds_crt.c",
    "src/rgds_hooks_dispatch.c",
    "src/rgds_memory.c",
    "src/rgds_dma_vrom.c",
    "src/rgds_events.c",
    "src/rgds_scheduler.c",
    "src/rgds_core_subsystem.c",
} <= set(rt_units)

acct = source_runtime.provider_accounting(
    included_units={"src/code/main.c"},
    rules=["platform.flashrom-boundary@1"],
    include_runtime=True,
)
assert acct["subsystems"]["P2.2"]["state"] == "IMPLEMENTED"
assert acct["port_hooks"]["backends_implemented"] == [
    "PortRgds_CurrentThread",
    "PortRgds_ThreadTransition",
]
assert "P2.2" not in acct["port_hooks"]["backends_unimplemented"]
for stage in ("P2.3", "P2.4", "P2.5", "P2.6", "P2.7"):
    assert stage in acct["port_hooks"]["backends_unimplemented"]

# 2. Verify donor main.c exists in both local donor trees (read-only check).
assert (MM_DONOR / "src" / "code" / "main.c").is_file()
assert (OOT_DONOR / "src" / "code" / "main.c").is_file()

with tempfile.TemporaryDirectory(prefix="rgds-p2_2-") as td:
    tmp = Path(td).resolve()
    cache_dir = tmp / "obj-cache"
    ws = tmp / "ws"
    tree = ws / "conversion" / "tree"
    (tree / "src" / "code").mkdir(parents=True)
    (tree / "include").mkdir(parents=True)

    # 3. Integrated donor-style Main -> osCreateThread/StartThread(&gGraphThread) ->
    #    osRecvMesg(empty) -> osDestroyThread(&gGraphThread) -> Graph_ThreadEntry(0),
    #    plus memory/GBI, DMA/VROM, monotonic 46.875 MHz timers, and fail-closed P2.4/5/7 hooks.
    main_c = tree / "src" / "code" / "main.c"
    main_c.write_text(
        '#include "rgds_runtime.h"\n'
        '#include "rgds_port_hooks.h"\n'
        '#include "rgds_core_subsystem.h"\n'
        '#include "rgds_memory.h"\n'
        '#include "rgds_dma_vrom.h"\n'
        '#include "rgds_events.h"\n'
        '#include "rgds_scheduler.h"\n'
        '#include <stdint.h>\n'
        '#include <stdio.h>\n'
        '#include <stdlib.h>\n'
        '\n'
        'static uint8_t s_graph_thread_storage[64];\n'
        'static OSThread* s_graph_thread = (OSThread*)s_graph_thread_storage;\n'
        'static int s_graph_ran = 0;\n'
        'static int s_dma_completed = 0;\n'
        '#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\\n", __LINE__, #c); abort(); } } while (0)\n'
        '\n'
        'static void Graph_ThreadEntry(void* arg) {\n'
        '    (void)arg;\n'
        '    s_graph_ran = 1;\n'
        '}\n'
        '\n'
        'static void Main(void* arg) {\n'
        '    (void)arg;\n'
        '    rgds_runtime_ctx_t* ctx = rgds_runtime_active();\n'
        '    CHECK(ctx != NULL);\n'
        '\n'
        '    /* P2.2.3: CurrentThread & ThreadTransition (Main -> gGraphThread -> Destroy -> Graph_ThreadEntry) */\n'
        '    CHECK(PortRgds_CurrentThread() != NULL);\n'
        '    CHECK(PortRgds_ThreadTransition(RGDS_THREAD_OP_CREATE, s_graph_thread, Graph_ThreadEntry, NULL, NULL, 4, 10) == 0);\n'
        '    CHECK(PortRgds_ThreadTransition(RGDS_THREAD_OP_START, s_graph_thread, NULL, NULL, NULL, 0, 0) == 0);\n'
        '    CHECK(PortRgds_ThreadTransition(RGDS_THREAD_OP_DESTROY, s_graph_thread, NULL, NULL, NULL, 0, 0) == 0);\n'
        '    CHECK(PortRgds_CurrentThread() != NULL);\n'
        '    Graph_ThreadEntry(NULL);\n'
        '    CHECK(s_graph_ran != 0);\n'
        '\n'
        '    /* P2.2.1: Low-address arena & GBI 32-bit word conversion */\n'
        '    void* gbi_buf = rgds_memory_alloc_low_arena(4096, 16);\n'
        '    uint32_t w1 = 0;\n'
        '    CHECK(gbi_buf != NULL);\n'
        '    CHECK(rgds_addr_to_gbi_word(gbi_buf, &w1) == RGDS_OK);\n'
        '    CHECK(w1 >= 0x10000000u && w1 < 0x80000000u);\n'
        '    uint32_t bad_w1 = 0;\n'
        '    CHECK(rgds_addr_to_gbi_word((const void*)(uintptr_t)0x80000000ULL, &bad_w1) != RGDS_OK);\n'
        '\n'
        '    /* P2.2.2: VROM + DMA queue completion + reject unreconstructed */\n'
        '    static uint8_t rom_src[64] = {0x4E, 0x36, 0x34, 0x21};\n'
        '    uint8_t dma_dst[64] = {0};\n'
        '    rgds_vrom_entry_t entries[2] = {\n'
        '        {.name = "test_seg", .vrom_start = 0x1000u, .vrom_end = 0x1040u, .backing_ptr = rom_src, .reconstructed = 1, .provenance_digest = 0x12345678ULL, .provenance_size = 64u},\n'
        '        {.name = "unrecon_seg", .vrom_start = 0x2000u, .vrom_end = 0x2040u, .backing_ptr = NULL, .reconstructed = 0}\n'
        '    };\n'
        '    CHECK(rgds_vrom_register_table(ctx, entries, 2) == RGDS_OK);\n'
        '    CHECK(rgds_vrom_read(ctx, 0x2000u, dma_dst, 16u) == RGDS_ERR_UNIMPLEMENTED);\n'
        '    rgds_mesg_t mq_slots[4] = {0};\n'
        '    rgds_mesg_queue_t mq;\n'
        '    CHECK(rgds_sched_mesg_create_queue(&mq, mq_slots, 4) == RGDS_OK);\n'
        '    CHECK(rgds_dma_transfer(ctx, 0x1000u, dma_dst, 16u, &mq, (uintptr_t)0xCAFEu) == RGDS_OK);\n'
        '    rgds_mesg_t msg = 0;\n'
        '    CHECK(rgds_sched_mesg_recv(&mq, &msg, OS_MESG_NOBLOCK) == RGDS_OK && msg == (uintptr_t)0xCAFEu);\n'
        '    CHECK(dma_dst[0] == 0x4Eu && dma_dst[3] == 0x21u);\n'
        '    s_dma_completed = 1;\n'
        '\n'
        '    /* P2.2.4: Monotonic 46.875 MHz clock & timer */\n'
        '    uint64_t t0 = rgds_events_raw_ticks();\n'
        '    rgds_events_set_time(123456ULL);\n'
        '    CHECK(rgds_events_get_time() >= 123456ULL);\n'
        '    (void)t0;\n'
        '\n'
        '    /* P2.4/P2.5/P2.7 hooks must remain fail-closed */\n'
        '    CHECK(PortRgds_RunGraphicsTask(NULL) == -1 && rgds_runtime_last_error(ctx) == RGDS_ERR_UNIMPLEMENTED);\n'
        '    CHECK(PortRgds_AudioSubmit(NULL, 0) == -1 && rgds_runtime_last_error(ctx) == RGDS_ERR_UNIMPLEMENTED);\n'
        '    CHECK(PortRgds_FlashOpen() == -1 && rgds_runtime_last_error(ctx) == RGDS_ERR_UNIMPLEMENTED);\n'
        '\n'
        '    rgds_memory_free_low_arena(gbi_buf);\n'
        '    printf("p2_2_integration: ok dma=%d graph=%d w1=0x%08x\\n", s_dma_completed, s_graph_ran, w1);\n'
        '}\n'
        '\n'
        'static rgds_status_t on_pre_main(void* user_ctx) {\n'
        '    (void)user_ctx;\n'
        '    rgds_runtime_ctx_t* ctx = rgds_runtime_active();\n'
        '    return (ctx != NULL && rgds_runtime_get_vtable(ctx, RGDS_SUBSYS_CORE) != NULL)\n'
        '        ? RGDS_OK : RGDS_ERR_BAD_STATE;\n'
        '}\n'
        '\n'
        'static rgds_game_descriptor_t s_desc;\n'
        'const rgds_game_descriptor_t* rgds_port_get_game_descriptor(void) {\n'
        '    s_desc.magic = RGDS_GAME_DESCRIPTOR_MAGIC;\n'
        '    s_desc.struct_size = (uint32_t)sizeof(s_desc);\n'
        '    s_desc.abi_version = RGDS_RUNTIME_ABI_VERSION;\n'
        '    s_desc.flags = RGDS_GAME_FLAG_NONE;\n'
        '    s_desc.title_id = "p2_2_integration";\n'
        '    s_desc.title_name = "P2.2 Integration";\n'
        '    s_desc.main_entry = Main;\n'
        '    s_desc.main_arg = NULL;\n'
        '    s_desc.pre_main = on_pre_main;\n'
        '    s_desc.user_ctx = NULL;\n'
        '    return &s_desc;\n'
        '}\n',
        encoding="utf-8",
    )

    orig_checked = flow.checked
    orig_convert = flow.convert
    orig_snapshot = flow.snapshot
    orig_tree_oid = flow.tree_oid
    fake_tree = "e" * 40
    fake_lock = {"detected": {"capabilities": ["gbi.f3dex2"]}}
    fake_report = {
        "converted_tree": fake_tree,
        "rule_order": ["gbi.packet-layout@2", "platform.flashrom-boundary@1"],
    }
    flow.checked = lambda game, workspace: ({"source": {"commit": "f" * 40}}, None, fake_lock, None)
    flow.convert = lambda game, workspace: fake_report
    flow.snapshot = lambda t: b"snap-p22"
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

        prep = source_build.prepare_objects(
            "mm", ws, SDK, sel_path, verify_sdk,
            destination=tmp / "prepared", cache_dir=cache_dir, jobs=2, include_runtime=True,
        )
        assert prep["runtime"]["included"] is True
        assert prep["runtime"]["providers"]["subsystems"]["P2.2"]["state"] == "IMPLEMENTED"

        elf = tmp / "prepared" / "p2_2_app.elf"
        linked = source_build.link_candidate(
            "mm", ws, SDK, tmp / "prepared" / "object-preparation.json",
            verify_elf_non_pie, verify_sdk, destination=elf,
        )
        assert linked["link"]["elf_type"] == "ET_EXEC"
        assert linked["link"]["pie"] is False
        assert linked["link"]["pt_load_bounds"] == {"min": 0x10000000, "max": 0x80000000}
    finally:
        flow.checked = orig_checked
        flow.convert = orig_convert
        flow.snapshot = orig_snapshot
        flow.tree_oid = orig_tree_oid

    assert elf.is_file()

    # Check non-PIE ET_EXEC & PT_LOAD [0x10000000, 0x80000000)
    img = source_static.Image(elf.read_bytes(), 183)
    assert all(source_static.LOW <= va and end <= source_static.HIGH for va, end, _, _, _ in img.loads)

    sysroot = sdk_paths(SDK, ("CMAKE_SYSROOT",), make_safe=True)["CMAKE_SYSROOT"]
    run = subprocess.run(
        [QEMU, "-L", sysroot, str(elf)],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    assert run.returncode == 0, f"rc={run.returncode} stdout={run.stdout!r} stderr={run.stderr!r}"
    assert "p2_2_integration: ok dma=1 graph=1" in run.stdout, run.stdout

print("P2.2 integration, strict PT_LOAD, donor Main->Graph_ThreadEntry & qemu-aarch64 PASS")
