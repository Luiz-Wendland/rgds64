import os
import struct
from pathlib import Path
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory() as directory:
    cap = Path(directory) / "synthetic.cap"
    ppm = Path(directory) / "synthetic.ppm"
    subprocess.run([sys.argv[1], "--fixture", str(cap)], check=True)
    subprocess.run([sys.argv[1], str(cap), str(ppm)], check=True)
    header = b"P6\n320 240\n255\n"
    data = ppm.read_bytes()
    assert data.startswith(header) and len(data) == len(header) + 320 * 240 * 3
    def pixel(x, y):
        n = len(header) + (y * 320 + x) * 3
        return tuple(data[n:n+3])
    assert pixel(5, 5) == (255, 0, 0), pixel(5, 5)
    assert pixel(160, 120) == (0, 255, 0), pixel(160, 120)
    traced = Path(directory) / "traced.ppm"
    proc = subprocess.run([sys.argv[1], "--probe", "160,120", str(cap), str(traced)],
                          check=True, capture_output=True, text=True)
    assert traced.read_bytes() == data, "probe changed output"
    assert "Output color target: 80010000" in proc.stdout, proc.stdout
    lines = proc.stderr.splitlines()
    assert any("kind=color-clear" in line and "after=255,0,0," in line for line in lines), lines
    assert any("kind=triangle" in line and "before=255,0,0," in line
               and "after=0,255,0," in line and "changed=1" in line for line in lines), lines
    assert "truncated=0" in proc.stderr
    for coord in ("-1,0", "320,0", "0,240", "1,2,3", "x,y"):
        assert subprocess.run([sys.argv[1], "--probe", coord, str(cap), str(traced)],
                              capture_output=True).returncode == 2, coord
    timed = Path(directory) / "timed.ppm"
    proc = subprocess.run([sys.argv[1], "--timing", str(cap), str(timed)],
                          check=True, capture_output=True, text=True)
    assert timed.read_bytes() == data, "timing changed output"
    assert "Probe:" not in proc.stderr
    line = next(line for line in proc.stdout.splitlines() if line.startswith("Cold replay wall ms:"))
    fields = dict(field.split("=") for field in line.split(": ", 1)[1].split())
    assert set(fields) == {"capture_load", "egl_create", "setup", "interpret_submit",
                           "flush_target", "gpu_wait", "readback", "ppm_write"}, fields
    assert all(float(value) >= 0 for value in fields.values()), fields
    repeated = Path(directory) / "repeated.ppm"
    proc = subprocess.run([sys.argv[1], "--repeat", "4", str(cap), str(repeated)],
                          check=True, capture_output=True, text=True)
    assert repeated.read_bytes() == data, "repeated replay changed output"
    samples = [dict(field.split("=") for field in line.split(": ", 1)[1].split())
               for line in proc.stdout.splitlines() if line.startswith("Repeat wall ms:")]
    assert len(samples) == 4, proc.stdout
    assert int(samples[0]["shader_misses"]) > 0, samples
    for i, sample in enumerate(samples):
        assert sample["iteration"] == str(i + 1), sample
        assert sample["phase"] == ("warm" if i else "cold"), sample
        assert sample["rgba_match"] == "1" and sample["readbacks"] == "1", sample
        assert sample["draws"] == samples[0]["draws"], sample
        assert sample["upload_bytes"] == samples[0]["upload_bytes"], sample
        if i:
            assert sample["shader_misses"] == "0" and int(sample["shader_hits"]) > 0, sample
        assert all(float(sample[key]) >= 0 for key in
                   ("reset", "interpret_submit", "flush_target", "gpu_wait", "readback")), sample
    for count in ("0", "1", "101", "2x"):
        assert subprocess.run([sys.argv[1], "--repeat", count, str(cap), str(repeated)],
                              capture_output=True).returncode == 2, count
    profiled = Path(directory) / "profiled.ppm"
    proc = subprocess.run([sys.argv[1], "--profile", "3", str(cap), str(profiled)],
                          check=True, capture_output=True, text=True)
    assert profiled.read_bytes() == data, "profile changed output"
    profiles = [dict(field.split("=") for field in line.split(": ", 1)[1].split())
                for line in proc.stdout.splitlines() if line.startswith("Profile host ms:")]
    assert len(profiles) == 3, proc.stdout
    assert int(profiles[0]["shader_builds"]) > 0, profiles
    assert all(p["shader_builds"] == "0" for p in profiles[1:]), profiles
    assert all(int(p["target_allocs"]) >= 1 and int(p["tex_resolve_calls"]) >= 1 for p in profiles), profiles
    assert all(float(p[key]) >= 0 for p in profiles for key in
               ("shader_build", "draw_driver", "texture_create", "target_alloc",
                "color_upload", "target_bind", "clear", "tex_resolve")), profiles

    # Retain programs, texture storage and decoded CPU textures without
    # retaining logical framebuffer contents; validate warm allocations.
    resident = Path(directory) / "resident.ppm"
    proc = subprocess.run([sys.argv[1], "--resident-profile", "4", str(cap), str(resident)],
                          check=True, capture_output=True, text=True)
    assert resident.read_bytes() == data
    samples = [dict(field.split("=") for field in line.split(": ", 1)[1].split())
               for line in proc.stdout.splitlines() if line.startswith("Repeat wall ms:")]
    profiles = [dict(field.split("=") for field in line.split(": ", 1)[1].split())
                for line in proc.stdout.splitlines() if line.startswith("Profile host ms:")]
    assert len(samples) == len(profiles) == 4
    assert int(profiles[0]["target_allocs"]) >= 1
    assert int(profiles[0]["texture_creates"]) >= 1
    assert int(samples[0]["cpu_texture_decodes"]) >= 1
    for sample, profile in zip(samples[1:], profiles[1:]):
        assert sample["resident"] == "1" and sample["rgba_match"] == "1", sample
        assert sample["cpu_texture_decodes"] == "0", sample
        assert profile["target_allocs"] == "0" and profile["texture_creates"] == "0", profile
        assert int(profile["color_upload_bytes"]) > 0, profile
    unprofiled = Path(directory) / "resident-unprofiled.ppm"
    subprocess.run([sys.argv[1], "--resident", "3", str(cap), str(unprofiled)], check=True)
    assert unprofiled.read_bytes() == data

    inspected = Path(directory) / "inspected.ppm"
    proc = subprocess.run([sys.argv[1], "--inspect", str(cap), str(inspected)],
                          check=True, capture_output=True, text=True)
    assert inspected.read_bytes() == data
    assert "Inspect summary: states=" in proc.stdout and "overflow=0" in proc.stdout
    assert "Inspect state: kind=0" in proc.stdout and "Inspect opcode: opcode=" in proc.stdout

    for experiment in ("decal-no-depth", "decal-no-alpha", "skip-blended-fill", "decal-tolerance"):
        changed = Path(directory) / (experiment + ".ppm")
        proc = subprocess.run([sys.argv[1], "--experiment", experiment, str(cap), str(changed)],
                              check=True, capture_output=True, text=True)
        assert changed.read_bytes() == data
        assert "modified_primitives=0 non_reference=1" in proc.stdout

    # Independent synthetic experiment: insert a blended black fill after the
    # green triangle. Removing only that fill must recover the original PPM.
    content = bytearray(cap.read_bytes())
    state_size = struct.unpack_from("<I", content, 16)[0]
    dl_offset = 24 + state_size + 4
    end_offset = dl_offset + 12 * 4
    assert struct.unpack_from("<I", content, end_offset)[0] == 0xdf000000
    struct.pack_into("<6I", content, end_offset,
                     0xef000000, 0x4000, 0xf6000000 | (319 * 4 << 12) | (239 * 4), 0,
                     0xdf000000, 0)
    blended_cap = Path(directory) / "blended.cap"
    blended_cap.write_bytes(content)
    blended = Path(directory) / "blended.ppm"
    subprocess.run([sys.argv[1], str(blended_cap), str(blended)], check=True)
    assert blended.read_bytes() != data
    assert blended.read_bytes()[len(header) + (120 * 320 + 160) * 3:
                                len(header) + (120 * 320 + 160) * 3 + 3] == b"\x00\x00\x00"
    skipped = Path(directory) / "skipped.ppm"
    proc = subprocess.run([sys.argv[1], "--experiment", "skip-blended-fill", str(blended_cap), str(skipped)],
                          check=True, capture_output=True, text=True)
    assert skipped.read_bytes() == data, "skip-blended-fill changed unrelated output"
    assert "modified_primitives=1 non_reference=1" in proc.stdout
    assert subprocess.run([sys.argv[1], "--experiment", "unknown", str(cap), str(skipped)],
                          capture_output=True).returncode == 2
    subprocess.run([sys.argv[1], "--selftest-decal"], check=True)
    # Both arms use a sampled depth attachment; only the seed changes.
    cap_z = Path(directory) / "depth.cap"
    subprocess.run([sys.argv[1], "--fixture-depth", str(cap_z)], check=True)
    depth_ppm = {}
    for mode in ("keep", "far"):
        target = Path(directory) / (mode + ".ppm")
        proc = subprocess.run([sys.argv[1], "--captured-depth", mode, str(cap_z), str(target)],
                              check=True, capture_output=True, text=True)
        imports = 1 if mode == "keep" else 0
        assert f"[oot-replay-depth] mode={mode} initial=80040000 imports={imports}" in proc.stderr, proc.stderr
        depth_ppm[mode] = target.read_bytes()
    # Collect the depth seed, probe and selected experiment in one process.
    # The ordinary triangle must remain unaffected by the decal-only flag.
    for mode in ("keep", "far"):
        combined = Path(directory) / ("combined-" + mode + ".ppm")
        proc = subprocess.run(
            [sys.argv[1], "--probe", "160,100", "--experiment", "decal-tolerance",
             "--inspect", "--captured-depth", mode, str(cap_z), str(combined)],
            check=True, capture_output=True, text=True)
        assert combined.read_bytes() == depth_ppm[mode]
        assert f"[oot-replay-depth] mode={mode}" in proc.stderr
        assert "kind=triangle" in proc.stderr and "truncated=0" in proc.stderr
        assert "Inspect summary:" in proc.stdout
        assert "modified_primitives=0 non_reference=1" in proc.stdout
    for options in (
        ("--inspect", "--inspect"),
        ("--probe", "0,0", "--probe", "1,1"),
        ("--captured-depth", "keep", "--captured-depth", "far"),
        ("--experiment", "decal-tolerance", "--experiment", "decal-no-depth"),
        ("--inspect", "--timing"), ("--timing", "--inspect"),
    ):
        bad = Path(directory) / "invalid-options.ppm"
        proc = subprocess.run([sys.argv[1], *options, str(cap_z), str(bad)], capture_output=True)
        assert proc.returncode == 2 and not bad.exists(), proc
    def depth_pixel(mode, x, y):
        i = len(header) + (y * 320 + x) * 3
        return tuple(depth_ppm[mode][i:i+3])
    assert depth_pixel("keep", 160, 100) == (255, 0, 0), depth_pixel("keep", 160, 100)
    assert depth_pixel("keep", 160, 140) == (0, 255, 0), depth_pixel("keep", 160, 140)
    assert depth_pixel("far", 160, 100) == (0, 255, 0), depth_pixel("far", 160, 100)
    assert depth_pixel("far", 160, 140) == (0, 255, 0), depth_pixel("far", 160, 140)
    default_z = Path(directory) / "default-depth.ppm"
    subprocess.run([sys.argv[1], str(cap_z), str(default_z)], check=True)
    assert default_z.read_bytes() == depth_ppm["far"], "default replay depth changed"

    # A legal sparse capture with one missing depth page is still replayable
    # in legacy mode but must not be imported as real depth.
    content = bytearray(cap_z.read_bytes())
    num_pages = struct.unpack_from("<I", content, 20)[0]
    struct.pack_into("<I", content, 20, num_pages - 1)
    incomplete = Path(directory) / "incomplete-depth.cap"
    incomplete.write_bytes(content[:-4100])
    rejected = Path(directory) / "rejected.ppm"
    proc = subprocess.run([sys.argv[1], "--captured-depth", "keep", "--probe", "160,100", str(incomplete), str(rejected)],
                          capture_output=True, text=True)
    assert proc.returncode == 1 and "missing pages" in proc.stderr and not rejected.exists(), proc
    print("synthetic OOTCAP1 replay, profiling, inspection and controlled experiments passed")
