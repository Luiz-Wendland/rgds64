"""P2.3 First-Boot, Atomic Cache, VROM/NOBITS ELF Audit, and Donor/ROM Diagnostics."""
import hashlib
import json
from pathlib import Path
import resource
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tools"))

from rgds_sdk import sdk_paths
import source_firstboot as fb
import source_vrom as vrom

SDK = Path("/home/luiz/.local/state/oot-arm64-59350/sdk")
MM_DONOR = Path("/home/luiz/dev/mm-3ds-reference")
OOT_DONOR = Path("/home/luiz/dev/oot-3ds-reference")
DOWNLOADS = Path("/home/luiz/Downloads")
assert SDK.is_dir(), "Buildroot ARM64 SDK missing: " + str(SDK)
QEMU = shutil.which("qemu-aarch64")
assert QEMU, "qemu-aarch64 missing"

RUNTIME_C_UNITS = [
    ROOT / "runtime/src/rgds_runtime.c",
    ROOT / "runtime/src/rgds_hooks_dispatch.c",
    ROOT / "runtime/src/rgds_memory.c",
    ROOT / "runtime/src/rgds_dma_vrom.c",
    ROOT / "runtime/src/rgds_events.c",
    ROOT / "runtime/src/rgds_scheduler.c",
    ROOT / "runtime/src/rgds_core_subsystem.c",
    ROOT / "runtime/src/rgds_firstboot.c",
    ROOT / "runtime/src/rgds_firstboot_cache.c",
    ROOT / "runtime/src/rgds_firstboot_sha256.c",
    ROOT / "runtime/tests/test_p2_3_firstboot.c",
]


def run_c_tests(tmp: Path):
    inc = str(ROOT / "runtime/include")
    host_bin = tmp / "test_p2_3_firstboot_host"
    subprocess.run(
        [
            "cc",
            "-std=gnu11",
            "-O2",
            "-g",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-fsanitize=address,undefined",
            f"-I{inc}",
            *[str(p) for p in RUNTIME_C_UNITS],
            "-o",
            str(host_bin),
        ],
        check=True,
    )
    host_res = subprocess.run([str(host_bin)], check=True, stdout=subprocess.PIPE, text=True)
    assert "test_p2_3_firstboot: PASS" in host_res.stdout

    paths = sdk_paths(SDK, ("CMAKE_C_COMPILER", "CMAKE_SYSROOT"), make_safe=True)
    arm_cc = paths["CMAKE_C_COMPILER"]
    sysroot = paths["CMAKE_SYSROOT"]
    arm_bin = tmp / "test_p2_3_firstboot_arm64"
    subprocess.run(
        [
            str(arm_cc),
            "-mcpu=cortex-a55",
            "-std=gnu11",
            "-O2",
            "-fno-common",
            "-fno-strict-aliasing",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-fno-pie",
            "-no-pie",
            "-Wl,-Ttext-segment=0x10000000",
            f"-I{inc}",
            *[str(p) for p in RUNTIME_C_UNITS],
            "-o",
            str(arm_bin),
        ],
        check=True,
    )
    arm_res = subprocess.run(
        [QEMU, "-L", sysroot, str(arm_bin)],
        check=True,
        stdout=subprocess.PIPE,
        text=True,
        preexec_fn=lambda: resource.setrlimit(resource.RLIMIT_CORE, (0, 0)),
    )
    assert "test_p2_3_firstboot: PASS" in arm_res.stdout

    # Cache tests link the real cache/SHA implementation and count payload allocations.
    cache_units = [str(ROOT / "runtime/src/rgds_firstboot_cache.c"),
                   str(ROOT / "runtime/src/rgds_firstboot_sha256.c"),
                   str(ROOT / "runtime/tests/test_firstboot_cache.c")]
    host_cache = tmp / "cache_host"
    subprocess.run(["cc", "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-no-pie",
                    "-Wl,--wrap=malloc", f"-I{inc}", *cache_units, "-o", str(host_cache)], check=True)
    subprocess.run([str(host_cache)], check=True)
    subprocess.run([sys.executable, str(ROOT / "tests/test_firstboot_cache.py"), str(host_cache)], check=True)
    arm_cache = tmp / "cache_arm64"
    subprocess.run([str(arm_cc), "-mcpu=cortex-a55", "-std=c11", "-O2", "-Wall",
                    "-Wextra", "-Werror", "-no-pie", "-Wl,-Ttext-segment=0x10000000",
                    "-Wl,--wrap=malloc", f"-I{inc}", *cache_units, "-o", str(arm_cache)], check=True)
    subprocess.run([QEMU, "-L", sysroot, str(arm_cache)], check=True)

    # Exercise the actual full firstboot flow with a synthetic builder.
    flow_units = [str(ROOT / f"runtime/src/{name}.c") for name in
                  ("rgds_firstboot", "rgds_firstboot_cache", "rgds_firstboot_sha256", "rgds_dma_vrom")]
    flow_units.append(str(ROOT / "runtime/tests/test_firstboot_flow.c"))
    host_flow = tmp / "firstboot_flow_host"
    subprocess.run(["cc", "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-no-pie",
                    "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                    f"-I{inc}", *flow_units, "-o", str(host_flow)], check=True)
    subprocess.run([str(host_flow)], check=True)
    arm_flow = tmp / "firstboot_flow_arm64"
    subprocess.run([str(arm_cc), "-mcpu=cortex-a55", "-std=c11", "-O2", "-Wall",
                    "-Wextra", "-Werror", "-no-pie", "-Wl,-Ttext-segment=0x10000000",
                    "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                    f"-I{inc}", *flow_units, "-o", str(arm_flow)], check=True)
    subprocess.run([QEMU, "-L", sysroot, str(arm_flow)], check=True)

    # Native ROM containers: independent fixture, no ROM/SDK download.
    wire_sources = [str(ROOT / "runtime/src/rgds_rom_wire.c"),
                    str(ROOT / "runtime/tests/test_rom_wire.c")]
    host_wire = tmp / "rom_wire_host"
    subprocess.run(["cc", "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-no-pie",
                    f"-I{inc}", *wire_sources, "-o", str(host_wire)], check=True)
    subprocess.run([str(host_wire)], check=True)
    arm_wire = tmp / "rom_wire_arm64"
    subprocess.run([str(arm_cc), "-mcpu=cortex-a55", "-std=c11", "-O2", "-Wall",
                    "-Wextra", "-Werror", "-fno-pie", "-no-pie",
                    "-Wl,-Ttext-segment=0x10000000", f"-I{inc}", *wire_sources,
                    "-o", str(arm_wire)], check=True)
    subprocess.run([QEMU, "-L", sysroot, str(arm_wire)], check=True)

    # Compile both the original graphics reconstruction suite and the new
    # compiler-array parity fixture against the full runtime implementation.
    for name in ("test_p2_3_recon_gfx", "test_texture_storage", "test_p2_3_recon_game"):
        units = [str(p) for p in RUNTIME_C_UNITS[:-1]] + [
            str(ROOT / "runtime/src/rgds_recon_gfx.c"),
            str(ROOT / "runtime/src/rgds_recon_game.c"),
            str(ROOT / f"runtime/tests/{name}.c")]
        host = tmp / (name + "_host")
        subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-no-pie",
                        f"-I{inc}", *units, "-o", str(host)], check=True)
        subprocess.run([str(host)], check=True)
        arm = tmp / (name + "_arm64")
        subprocess.run([str(arm_cc), "-mcpu=cortex-a55", "-std=gnu11", "-O2", "-Wall", "-Wextra",
                        "-Werror", "-fno-pie", "-no-pie", "-Wl,-Ttext-segment=0x10000000",
                        f"-I{inc}", *units, "-o", str(arm)], check=True)
        subprocess.run([QEMU, "-L", sysroot, str(arm)], check=True)


def test_python_firstboot(tmp: Path):
    # 1. ROM format normalization (.z64 / .n64 / .v64) & negative controls
    z64 = bytearray(0x2000)
    z64[0:4] = b"\x80\x37\x12\x40"
    struct.pack_into(">II", z64, 0x10, 0xEC7011B7, 0x7616D72B)
    z64[0x20:0x34] = b"THE LEGEND OF ZELDA "
    z64[0x3B:0x3F] = b"NZLE"
    z64[0x3F] = 0
    for i in range(0x1000, len(z64)):
        z64[i] = (i * 13) & 0xFF

    n64 = struct.pack(f"<{len(z64)//4}I", *struct.unpack(f">{len(z64)//4}I", z64))
    v64 = struct.pack(f"<{len(z64)//2}H", *struct.unpack(f">{len(z64)//2}H", z64))

    info_z = fb.inspect_rom(bytes(z64))
    info_n = fb.inspect_rom(n64)
    info_v = fb.inspect_rom(v64)
    assert info_z["orig_format"] == "z64"
    assert info_n["orig_format"] == "n64"
    assert info_v["orig_format"] == "v64"
    assert info_z["sha256"] == info_n["sha256"] == info_v["sha256"]

    for bad in (b"\x00" * 0x2000, b"\x80\x37\x12\x40" * 10):
        try:
            fb.inspect_rom(bad)
        except ValueError:
            pass
        else:
            raise AssertionError("accepted invalid ROM")

    # 2. Yaz0 + dmadata + MM .yar unpacking (no ZAPD.out)
    seg0 = bytes((i * 7) & 0xFF for i in range(256))
    seg1 = bytes((i * 11 + 3) & 0xFF for i in range(128))
    yaz0_seg1 = fb.encode_yaz0_literal(seg1)
    assert fb.decompress_yaz0(yaz0_seg1) == seg1

    rom_dma = bytearray(0x4000)
    rom_dma[0:4] = b"\x80\x37\x12\x40"
    rom_dma[0x2000 : 0x2000 + len(seg0)] = seg0
    p1_start = 0x2200
    p1_end = p1_start + len(yaz0_seg1)
    rom_dma[p1_start:p1_end] = yaz0_seg1
    # dmadata at 0x1000
    struct.pack_into(">IIII", rom_dma, 0x1000, 0x0000, 0x0100, 0x2000, 0)
    struct.pack_into(">IIII", rom_dma, 0x1010, 0x0100, 0x0180, p1_start, p1_end)
    dma_entries = fb.parse_dmadata(bytes(rom_dma), 0x1000)
    assert len(dma_entries) == 2
    assert fb.reconstruct_dmadata_segment(bytes(rom_dma), dma_entries[0]) == seg0
    assert fb.reconstruct_dmadata_segment(bytes(rom_dma), dma_entries[1]) == seg1

    # MM .yar archive
    yaz0_seg0 = fb.encode_yaz0_literal(seg0)
    yar_blob = struct.pack(">III", 12, len(yaz0_seg1), len(yaz0_seg1) + len(yaz0_seg0)) + yaz0_seg1 + yaz0_seg0
    yar_blocks = fb.unpack_yar(yar_blob)
    assert yar_blocks == [seg1, seg0]

    # 3. Atomic cache publish, reuse, invalidation & corrupt negative control
    cache_path = tmp / "py_firstboot.cache"
    rules_dig = hashlib.sha256(b"rules-v1").digest()
    rom_sha = hashlib.sha256(info_z["normalized_bytes"]).digest()
    fb.publish_cache(cache_path, "mm", "mm-n64-us", 1, rules_dig, rom_sha, seg0)
    loaded = fb.load_cache(cache_path, "mm", "mm-n64-us", 1, rules_dig, rom_sha)
    assert loaded == seg0

    for bad_call in (
        lambda: fb.load_cache(cache_path, "mm", "mm-n64-us", 2, rules_dig, rom_sha),
        lambda: fb.load_cache(cache_path, "mm", "mm-n64-us", 1, hashlib.sha256(b"rules-v2").digest(), rom_sha),
        lambda: fb.load_cache(cache_path, "mm", "mm-n64-us", 1, rules_dig, hashlib.sha256(b"other-rom").digest()),
    ):
        try:
            bad_call()
        except ValueError:
            pass
        else:
            raise AssertionError("cache invalidation failed to reject mismatch")

    corrupt_path = tmp / "corrupt.cache"
    corrupt_path.write_bytes(b"BAD!" * 80)
    try:
        fb.load_cache(corrupt_path, "mm", "mm-n64-us", 1, rules_dig, rom_sha)
    except ValueError:
        pass
    else:
        raise AssertionError("accepted corrupt cache")


def test_vrom_nobits(tmp: Path):
    paths = sdk_paths(SDK, ("CMAKE_C_COMPILER",), make_safe=True)
    arm_cc = paths["CMAKE_C_COMPILER"]

    rows = [
        {"segment": "_aSegment", "start": 0x100, "end": 0x180, "native_symbol": "nobits_a", "base_subtract": 0},
    ]
    c_src = tmp / "nobits_fixture.c"
    c_src.write_text(
        "#include <stdint.h>\n"
        "uint8_t nobits_a[4096] __attribute__((section(\".rgds.asset._aSegment\"),aligned(4096)));\n"
        "typedef struct { void* start; void* end; void* native; } Entry;\n"
        "Entry gVromMap[] = { {(void*)0x100, (void*)0x180, nobits_a} };\n"
        "uint32_t gVromMapCount = 1;\n"
        "int main(void) { return gVromMapCount != 1; }\n"
    )
    ld_script = tmp / "nobits.ld"
    ld_script.write_text(
        "SECTIONS {\n"
        "  .rgds.asset._aSegment (NOLOAD) : ALIGN(4096) {\n"
        "    *(.rgds.asset._aSegment)\n"
        "  }\n"
        "}\n"
        "INSERT AFTER .bss;\n"
    )
    elf_ok = tmp / "nobits_ok.elf"
    subprocess.run(
        [
            str(arm_cc),
            "-mcpu=cortex-a55",
            "-std=gnu11",
            "-Werror",
            "-O0",
            "-fno-lto",
            "-fno-pie",
            "-no-pie",
            "-Wl,-Ttext-segment=0x20000000",
            f"-Wl,-T,{ld_script}",
            str(c_src),
            "-o",
            str(elf_ok),
        ],
        check=True,
    )
    elf_bytes = elf_ok.read_bytes()

    # Must FAIL without explicit allow_nobits=True
    try:
        vrom.audit(elf_bytes, rows, machine=183, allow_nobits=False)
    except ValueError as exc:
        assert "unauthorized SHT_NOBITS" in str(exc)
    else:
        raise AssertionError("default audit accepted SHT_NOBITS")

    # Must PASS with allow_nobits=True
    rep = vrom.audit(elf_bytes, rows, machine=183, allow_nobits=True)
    assert rep["linked_native_extent"] == "PASS"
    assert rep["first_boot_nobits_mode"] is True
    assert rep["nobits_sections"] == 1

    # Negative control: unaligned NOBITS
    ld_unaligned = tmp / "nobits_unaligned.ld"
    ld_unaligned.write_text(
        "SECTIONS {\n"
        "  . = . + 16;\n"
        "  .rgds.asset._aSegment (NOLOAD) : {\n"
        "    *(.rgds.asset._aSegment)\n"
        "  }\n"
        "}\n"
        "INSERT AFTER .bss;\n"
    )
    c_unaligned = tmp / "nobits_unaligned.c"
    c_unaligned.write_text(
        "#include <stdint.h>\n"
        "uint8_t nobits_a[256] __attribute__((section(\".rgds.asset._aSegment\"),aligned(16)));\n"
        "typedef struct { void* start; void* end; void* native; } Entry;\n"
        "Entry gVromMap[] = { {(void*)0x100, (void*)0x180, nobits_a} };\n"
        "uint32_t gVromMapCount = 1;\n"
        "int main(void) { return 0; }\n"
    )
    elf_unaligned = tmp / "nobits_unaligned.elf"
    subprocess.run(
        [
            str(arm_cc),
            "-mcpu=cortex-a55",
            "-std=gnu11",
            "-Werror",
            "-O0",
            "-fno-lto",
            "-fno-pie",
            "-no-pie",
            "-Wl,-Ttext-segment=0x20000000",
            f"-Wl,-T,{ld_unaligned}",
            str(c_unaligned),
            "-o",
            str(elf_unaligned),
        ],
        check=True,
    )
    try:
        vrom.audit(elf_unaligned.read_bytes(), rows, machine=183, allow_nobits=True)
    except ValueError as exc:
        assert "not page-aligned" in str(exc)
    else:
        raise AssertionError("accepted unaligned SHT_NOBITS")

    # Negative control: synthetic PT_GNU_RELRO overlap
    img = vrom.LinkedMap(elf_bytes, 183)
    nobits_sec = next(s for s in img.sections if s[0] == ".rgds.asset._aSegment")
    sec_va, sec_sz = nobits_sec[3], nobits_sec[5]
    mutated = bytearray(elf_bytes)
    phoff = struct.unpack_from("<Q", mutated, 32)[0]
    phsize = struct.unpack_from("<H", mutated, 54)[0]
    phnum = struct.unpack_from("<H", mutated, 56)[0]
    patched_relro = False
    for n in range(phnum):
        off = phoff + n * phsize
        ptyp = struct.unpack_from("<I", mutated, off)[0]
        if ptyp in (0x6474e552, 4):  # PT_GNU_RELRO or PT_NOTE
            struct.pack_into("<IIQQQQQQ", mutated, off, 0x6474e552, 4, 0, sec_va, sec_va, 0, sec_sz, 1)
            patched_relro = True
            break
    assert patched_relro
    try:
        vrom.audit(bytes(mutated), rows, machine=183, allow_nobits=True)
    except ValueError as exc:
        assert "PT_GNU_RELRO" in str(exc)
    else:
        raise AssertionError("accepted SHT_NOBITS overlapping PT_GNU_RELRO")


def check_local_roms():
    if not DOWNLOADS.is_dir():
        return {"status": "downloads_missing_skipped"}
    roms = sorted(
        p for p in DOWNLOADS.iterdir()
        if p.is_file() and p.suffix.lower() in (".z64", ".n64", ".v64")
    )
    if not roms:
        return {"status": "no_local_rom_skipped"}
    results = []
    for rom_path in roms:
        info = fb.inspect_rom(rom_path.read_bytes())
        entry_summary = {
            "name": rom_path.name,
            "orig_format": info["orig_format"],
            "size": info["size"],
            "md5": info["md5"],
            "matched_profile": info["matched_profile"],
        }
        if info["matched_profile"]:
            dmadata = fb.parse_dmadata(
                info["normalized_bytes"],
                info["matched_profile"]["dmadata_start"],
            )
            entry_summary["dmadata_entries"] = len(dmadata)
            comp_entry = next((e for e in dmadata if e["compressed"]), None)
            if comp_entry is not None:
                dec = fb.reconstruct_dmadata_segment(info["normalized_bytes"], comp_entry)
                entry_summary["yaz0_verified_bytes"] = len(dec)
        results.append(entry_summary)
    return {"status": "verified_local_roms", "roms": results}


def main():
    with tempfile.TemporaryDirectory(prefix="rgds-p2_3-") as td:
        tmp = Path(td).resolve()
        run_c_tests(tmp)
        test_python_firstboot(tmp)
        test_vrom_nobits(tmp)

    donor_diag = fb.diagnose_donors(MM_DONOR, OOT_DONOR)
    local_rom_diag = check_local_roms()
    print(json.dumps({
        "p2_3_c_host_asan_ubsan": "PASS",
        "p2_3_c_arm64_qemu": "PASS",
        "p2_3_python_firstboot": "PASS",
        "p2_3_vrom_nobits_controls": "PASS",
        "donor_diagnostics": donor_diag,
        "local_rom_diagnostics": local_rom_diag,
    }, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
