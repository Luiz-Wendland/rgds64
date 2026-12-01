# Batched diagnostic suite

## Purpose and evidence

Collect enough evidence in one hardware session to prioritize visual correctness,
shader/cache work, texture processing, GL submission and future runtime
integration. The suite is for trusted local 320x240 OOTCAP1 captures, not
gameplay or untrusted files. The six known real captures in issue #2 are the
first corpus; add pause, dialogue, and pre-rendered background captures when
already available. Retain their order and original paired reference PNGs.
The new modes are pending native and hardware validation; the previous
35476c3 hardware result and 436b5b2 native CI remain the established baseline.

## Modes

| Mode | Evidence |
| --- | --- |
| Normal replay | Renderer, primitive counts, uploads, draw calls, output PPM |
| --timing | Cold EGL setup, interpretation/submission, final flush, remaining GL wait, readback and output writing |
| --repeat N | Persistent EGL/program/vertex-buffer context with restored capture RAM, interpreter state and re-created GPU texture/target resources; per-iteration cache and wall-time counters |
| --profile N | Same repeat workload, plus opt-in host wall time for shader generation/compile/link, GL draw work, texture resolution/creation, target allocation/binding, color uploads and clears; shader/texture cache counters and byte counts |
| --resident N | Same restored capture, but retains CPU decoded textures, GPU textures and target storage across repetitions |
| --resident-profile N | Resident replay with category timers and cache counters; includes per-iteration CPU texture decode count/time |
| --inspect | Bounded histogram of raw N64 geometry, other-mode and combiner state, mapped GL depth/blend state, primitive kind, display-list opcodes and target counts |
| --probe X,Y | Top-left pixel history with candidate draw state and RGBA before/after; up to 512 events per invocation |
| --experiment decal-no-depth | Disable depth testing only for decal triangles whose depth writes are disabled; preserve target selection |
| --experiment decal-tolerance | Candidate bounded depth tolerance for read-only decal triangles, based on the donor fixed-point depth gradient; keeps depth comparison and disables no additional tests |
| --experiment decal-no-alpha | Disable supported alpha-threshold/coverage rejection for decal triangles |
| --experiment skip-blended-fill | Omit blended combiner fill draws; preserve normal material/target preparation |

Experiments modify output on purpose; they are not proposed renderer fixes.
The modification counter identifies eligible affected primitives, not visible
pixels. An unchanged image can mean no relevant primitive or no visible effect.
The no-depth experiment is not an implementation of N64 decal tolerance;
the no-alpha experiment does not emulate all coverage or dithering behavior;
skipping fills can remove unrelated overlays. Use software traces and the
actual pixel history to distinguish these hypotheses. A/B images must never
replace the normal baseline.

Host profiles are not GPU timer queries. They include CPU/driver work and
possible implicit waits. Categories exclude preceding explicit batch flushes
where measured separately; uninstrumented work remains. Shader compilation
can also be deferred by the driver. Do not sum these measurements as if
they were independent GPU stages. Legacy repeat's warm samples retain programs, not decoded textures or render targets. Resident replay retains those allocations too; it invalidates donor tile-generation memoization when restoring TMEM, and reuploads initial color and initializes depth on first target use. This deliberately does not preserve logical framebuffer contents between captured tasks. All modes validate identical RGBA and output identity. The resident modes provide the implementation's resource-reuse control, not continuous gameplay. Neither cold nor warm replay timing
can be converted into gameplay FPS. Probe and profile overhead is isolated
from ordinary repeat measurements by separate invocations.

## One device session

1. Check native x86-64 and ARM64 CI for the selected commit. Only after both
   pass, dispatch one BananaOS release compatibility build; use the
   artifact from that exact commit and record its SHA-256.
2. Use the existing SSH connection, a fresh isolated working directory, and
   the existing captures. Do not replace installed game files, use DRM
   presentation, or modify firmware, saves, drivers, clocks or governors.
   Copy the collector script from the same checkout as the binary. Run
   the packaged device-check first.
3. Optionally prepare a probe manifest (case ID and top-left coordinate,
   up to eight unique points per case). The issue #2 points below assume
   the original six-case ordering. Verify capture hashes/order before
   reusing those identifiers.

```text
case-0004 153,202
case-0005 191,90
case-0006 197,84
```

Run on the device via SSH, adapting paths to local files:

```sh
RGDS64_PROBE_FILE=/tmp/probes.txt \
RGDS64_REPEAT=10 RGDS64_PROFILE_REPEAT=5 \
sh /tmp/diagnose-corpus.sh /tmp/rgds64-full \
  /tmp/package/rgds64-oot-replay \
  /tmp/captures/case1.cap /tmp/captures/case2.cap \
  /tmp/captures/case3.cap /tmp/captures/case4.cap \
  /tmp/captures/case5.cap /tmp/captures/case6.cap
```

The collector disables the Mesa shader disk cache, clears the forced
software GL setting by default, records the binary and capture hashes,
driver-related environment, per-mode stdout/stderr and output images,
and samples readable CPU/GPU frequency, governor and thermal sysfs files
before/after every mode. These are point samples, not a continuous trace.
If timeout is available, each invocation is limited to 180 seconds.
The collector keeps going after a failed mode, returns nonzero if any
mode fails or a nonexperimental mode differs from the normal image,
and refuses an existing output directory. Check actual renderer strings
for every invocation; software GL is accepted only for synthetic CI
and cannot serve as hardware evidence.

Copy the private collection back to the PC. Do not put captures, images,
command addresses, raw traces, or unredacted logs in git or public issues.

## Software-side comparison (optional, no new runtime build required)

Use the existing compatible standalone software replay executable if present:

```sh
RGDS64_PROBE_FILE=/tmp/probes.txt \
sh tools/diagnose-software.sh /tmp/rgds64-software \
  /path/to/oot_replay /path/to/case1.cap /path/to/case2.cap \
  /path/to/case3.cap /path/to/case4.cap \
  /path/to/case5.cap /path/to/case6.cap
```

This runs ordinary software replay and per-point traces with GX_PROBE_ALL=1.
It checks the replay's bad-command count and probe output marker and reports
if probe images differ from its own ordinary image. The pinned compatible
software executable must support --resolucao, --repeat, --probe and --out;
if absent or incompatible, preserve the paired --gfx-ref PNGs and report
the missing independent trace rather than rebuilding a runtime just for this
step. Do not confuse paired ARM32/QEMU images with independently replayed
images or compare PC software timing directly with the device's GL timings.

## Report on the PC

```sh
python3 tools/summarize-diagnostics.py /path/to/copied/rgds64-full
```

For optional software comparisons, use a directory with
case-NNNN/capture.sha256 and case-NNNN/software.png for each case. A prior
GPU baseline directory uses case-NNNN/capture.sha256 and case-NNNN/gpu.ppm.
Prepare these directories from verified local capture/reference pairs,
not from assumed filename correspondence.

```sh
python3 tools/summarize-diagnostics.py /path/to/copied/rgds64-full \
    --references /path/to/paired-references \
    --previous /path/to/previous-gpu
```

Pillow is only needed when comparing reference PNGs; the ordinary report
uses Python's standard library. The report writes diagnostics-summary.json,
including per-mode status, exact RGB hashes, cold/warm samples and medians,
host profiles, state summary, experimental image differences, and actual
RGB at chosen probes (including the reference and A/B outputs when
available). It verifies paired capture hashes. Prior GPU differences and
unexpected diagnostic differences are explicitly flagged. The JSON is
private; manually share only aggregate findings and minimal non-sensitive
evidence in issue #2.

## Acceptance and next implementation batch

- All native tests pass, including the full ROM-free collector/report test.
- Device diagnostics pass and normal output matches the preceding GPU
  baseline where the capture hashes match.
- Timing, repeat, profile, inspection and probe images match normal output.
  Experiments are explicitly marked non-reference; no image equality
  requirement applies to experiments.
- Cold/warm host profiles explain the major costs, and state/probe/experiment
  evidence narrows the shadow and fog hypotheses. Record unsupported modes,
  truncation and failed cases instead of silently dropping them.
- Proceed with a single subsequent correction/optimization batch, with
  synthetic regression fixtures and all real cases. If shader misses or
  build costs dominate, examine cache keys/capacity and program reuse;
  if uploads or texture resolution dominate, investigate resource ownership
  and cache lifetime. Do not assume either before measurement.
- In parallel, audit the AArch64 runtime ABI and presentation boundary on
  the PC, without requiring another hardware session for documentation or
  static checks. Only move to playable integration after the required
  platform and ownership gates are met.

Future batches should group related instrumentation and tests before
dispatching the deployment build. Keep the ordinary renderer path intact
until evidence justifies a change.

## Resource-resident optimization gate

The hardware batch at 384f4c6 reported 47–74 ms warm submission while re-creating 79–127 textures per pass, with zero warm shader misses. The resource-lifetime implementation keeps the legacy repeat as a control and adds resident/resident-profile to the same collector. Compare per-iteration decode counts, allocation counts, texture bytes and total host times, not just shader cache hits. A steady capture that fits the cache should show no new decoded textures or GPU texture/target allocations after warmup. Cache identity follows the pinned donor's content-keyed TMEM/palette decoder; the generated donor hook invalidates transient per-tile memoization on state restore. This is tested with a ROM-free fixture before hardware validation.

## Submission optimization gate

The core caches actual program/texture bindings, per-program uniform values and depth/blend state, and appends vertices to a reusable stream with buffer orphaning at wrap. Repeat logs also count program_binds, texture_binds, uniform_updates and vertex_orphans. Compare the same capture and output across all modes; reduced state traffic is an implementation metric, not a measured FPS gain. The smoke test exercises wrap, depth-mask restoration after clear, and texture deletion/recreation; combiner tests verify that repeating an unchanged material sends no redundant uniform, program or texture binding calls. The complete real-capture regression remains required on Mali-G52.

## Candidate decal correction

Issue #2 found that bypassing decal depth comparison moved the shadow sample toward the software reference, while bypassing alpha rejection did not. The new decal-tolerance variant instead offsets the normalized clip depth of read-only decal triangles by a constant derived from the donor's quarter-pixel coordinate and fixed-point depth gradients, including its default disappearing-path multiplier and 16-unit Z18 allowance. It limits the normalized offset to 1/256 and to the nearest vertex's distance from the near plane. It does not bypass depth comparison, enable depth writes, or alter the normal renderer. This is a bounded approximation: GPU linear Z24 differs from the donor's compressed Z14, and coverage/quantization may differ. The synthetic --selftest-decal runs flat and sloped floors, verifying that a close decal becomes visible but a genuinely farther decal is still rejected. Compare this candidate against paired software references across all six captures; do not promote it as the default until validated. The device can execute the selftest directly with the same diagnostic binary.
