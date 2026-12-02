# BananaOS native port performance protocol (schema 2)

Reference firmware: BananaOS v0.5.3.6, RG DS Plus. The official
[performance method](https://github.com/JorreFog/BananaLinux/blob/v0.5.3.6/docs/PERFORMANCE-0.5.0.md)
uses matched hardware/settings, alternating builds, a cool start below 50 C,
a 60-second full-speed efficiency test, and a separate 30-second
unthrottled throughput test. Run-to-run noise is around 2–3% in their DS
tests; this is a starting estimate, not a measured SM64 confidence bound.

Read the exact release's [run-port](https://github.com/JorreFog/BananaLinux/blob/v0.5.3.6/system/rootfs/usr/libexec/banana/run-port),
[systems.conf](https://github.com/JorreFog/BananaLinux/blob/v0.5.3.6/system/rootfs/etc/banana/systems.conf),
[banana-perf](https://github.com/JorreFog/BananaLinux/blob/v0.5.3.6/system/rootfs/usr/bin/banana-perf)
and [SDL zero-copy patch](https://github.com/JorreFog/BananaLinux/blob/v0.5.3.6/buildroot/patches/sdl2/0002-banana-zero-copy-panels.patch).
Ports launch through the menu's performance profile; run-port creates its
own process group and normally darkens the bottom panel. Our launcher
restores the companion panel as needed. Do not override governors or bypass
the normal launcher in the benchmark. The collector reads policy0,
the unambiguous GPU devfreq node and thermal_zone0 (also used by the
BananaOS stress scripts). Missing values are N/D/-1, never zero.

## Normal launch

SM64's packaged launcher records a lightweight schema-2 summary to run.log
even with the HUD off. It logs the actual executable SHA256, firmware,
board, thermal sensor type, SDL backend diagnostics, active mode, once per
second timing, process CPU, memory, clocks, temperature and PCM depth.
No per-batch counters or GPU profiling writes in summary mode. Set
RGDS_PERF=0 explicitly to disable recording for an overhead control.
The launcher still follows BananaOS process-group and panel ownership.

For detailed measurement create the empty file
`/data/roms/ports/sm64-gles-menu-exp/state/benchmark.flag`
(with the actual installation directory if different) **before** launching
through Ports. This enables RGDS_PERF=1 and RGDS_PERF_GPU=1 by default.
Remove the marker after the benchmark. Explicit environment values take
precedence. Panfrost counters need the kernel's profiling switch; use the
documented sysfs ABI, preserve a previously enabled value and restore on
clean exit. Permission denial or unavailable counters remain unknown.
SIGKILL/power failure cannot run cleanup; inspect the profiling switch
before the next experiment. Do not enable profiling for ordinary play.

SDL_BANANA_TRACE=1 records GBM surface creation and backend failures.
The zero-copy path waits for the previous flips, then queues the new
frame. SDL return does not certify that both current flips succeeded.
Do not label swaps as display refreshes, unique frames, GPU completion,
or physical dropped frames. A late interval means >1.5 times the target
period; it is a software cadence indicator only. Check video of the
actual panels for artifacts and pacing.

## Run a comparison

1. Use the same RG DS Plus, card, firmware, save and route, power/charging
   state, brightness, filter, HUD, screen layout and frame-rate setting.
   Start each launch below 50 C. Record whether the device is plugged in.
2. Use normal Ports launch, enter the chosen level/area, warm up five
   seconds, then run 60 seconds without menu, scene/mode changes or
   fast-forward. Alternate A/B, then B/A, at least three paired runs.
3. Exit normally. Copy run.log to a unique name on the PC. Previous logs
   are rotated by the native launch guard; never assume run.log belongs to
   the latest desired binary without its SHA256.
4. Compare using the schema-2 report tool. Supply the same route label and
   level/area, and review the accepted segment before interpreting deltas.
   A/B test one change at a time; e.g. O2 vs O3, streaming off vs on, or
   depth discard vs retain. Use the same capture mode and GPU profiling.
5. SM64's existing 2x fast-forward still targets a fixed rate and does
   not remove the display limit. It is NOT equivalent to BananaDS Max
   unthrottled throughput. Do not report it as maximum renderer speed.
   For the first pass use full-speed efficiency metrics and frame pacing.

## Meaning of schema-2 fields

- swap_fps and tick_hz: completed SDL swaps and owner iterations per actual
  elapsed window; interpolation does not double game simulation rate.
- interval_p95_ms / interval_max_ms: window interval statistics;
  late_intervals / intervals: software intervals above 1.5x target period.
  A summary median of window p95 values is not the combined frame p95.
- host_work_ms: time between start_frame and pre-pacing (may include
  simulation on the first pose). The legacy fast3d_submit_ms field is a
  compatibility alias for this same mixed interval, NOT pure Fast3D.
- fast3d_host_ms: trace-only mean wall time inside gfx_run per render,
  including display-list interpretation and driver submissions; not GPU time.
- pace_ms, present_setup_ms, swap_ms, between_ms: separate host intervals
  for sleep, composition, SDL swap and work between presentations.
- cpu_pct_one_core: all process threads, 100% equals one core; rss_mib is
  resident memory. CPU/GPU clock and temperature are point samples, not
  energy measurements. PCM frames are queue depth, not an underrun count.
- flags: bit 0 stacked, bit 1 UI on top, bit 2 smooth, bit 3 integer,
  bit 4 HUD, bit 5 companion requested, bit 6 fast-forward, bit 7
  skip-covered-clear experiment. Filter and strength are menu enum values.
- render counters: full trace only; normalize by actual render_calls.
- epoch/window: a scene, resume, or mode transition invalidates the
  partial window; don't concatenate across epochs.

The old [compare-port-perf.py](../tools/compare-port-perf.py) remains
available for legacy manual manifests; old logs cannot retroactively
supply missing clocks, backend proof or capture mode.

## Automatic report

```sh
python3 tools/banana-perf-report.py --level 16 --area 1 --route courtyard A1.log B1.log A2.log B2.log A3.log B3.log
```

The route and scene are examples; use the actual log identifiers. Defaults:
5 seconds warmup, 60 seconds of continuous same-scene gameplay. The script
requires GBM startup evidence, binary hash, matching mode/clock settings,
initial temperature below 50 C and within 3 C between builds. It rejects
panel failures, missing windows and abnormal durations. Use --vary
vertex_stream, keep_depth or skip_clear for deliberate one-toggle A/B.
Temperature at startup is sampled after graphics initialization, not before
launch; the operator must also verify the cool start. The script cannot
prove the physical panel output or matching input sequence.

## External sampler for old binaries and other native ports

The official BananaOS stress script measures process ticks from /proc/PID/stat
and reads clock and temperature sysfs values. The shared read-only BusyBox
sampler follows that approach without requiring a modified port, Python on
BananaOS or a privileged clock change. Copy tools/banana-sample.sh to the
handheld, launch the game through Ports, reach the chosen scene, then run
via SSH (replace PID with the one actual game process):

```sh
sh /tmp/banana-sample.sh PID 60 > /tmp/A1.external.log
```

Copy the file to the PC and summarize:

```sh
python3 tools/banana-external-report.py A1.external.log B1.external.log
```

The sampler records executable hash, PID start time, firmware, governor,
actual elapsed uptime, process ticks, RSS, clocks and temperature, with
unknowns explicit. It stops on process loss/reuse. It does not infer FPS,
GPU utilization or panel flips from these values. This is useful to compare
034f98a, b186027 and later SM64 binaries or the independent Zelda process
on identical hardware/settings. Avoid running the external sampler on only
one side of an A/B; its own overhead and device activity must match.

### Panfrost diagnostic refinement

The DRM fdinfo ABI identifies duplicated descriptors by client ID (and
pdev when present). Aggregate distinct clients on the same device instead
of rejecting every multi-client session. The sample has its own clock.
Each window records gpu_status, client/descriptor/missing-field counts,
raw engine time deltas, actual sampling interval and profiling readback.
A regression waits for the previous high-water counter. The kernel's
estimated job durations can exceed wall time; report the raw values and
rate_over_100, never clamp or misrepresent as whole-GPU utilization.
Sources: https://docs.kernel.org/gpu/drm-usage-stats.html and
https://docs.kernel.org/gpu/panfrost.html. Physical validation remains needed.

### Automatic device reports

After exiting through the normal menu, read state/performance.latest for the
name of the new state/performance.XXXXXX directory. It contains
performance.csv (all windows), performance.json and performance.md (longest
gameplay epoch, explicit missing measurements, audio shutdown, GPU status
counts and throughput result if present). Reports are diagnostic summaries;
the candidate-segment marker is not A/B certification. The raw run.log is
preserved. If the process was killed, regenerate on the device with
sh rgds-perf-export.sh run.log state from the package directory. No Python
on BananaOS and no shell wrapper around the running game are required.

### Independent uncapped renderer throughput

For a frozen-scene throughput test, cool the device below 50 C, remove
benchmark.flag (unless deliberately using full logging for both builds),
and write a line such as `16 1` to state/throughput.flag (use your actual
level and area). Launch through Ports. At the end of 150 consecutive game
iterations in that area, the test pauses PCM/rumble and replays the live
Fast3D display list without advancing simulation, input, audio or saves.
It warms 32 poses, records one reference pose's batch/triangle/byte counts
and pixel hash, then renders for 30 seconds with glFinish every eight
poses. No SDL swap, no panel composition, no frame-rate limiter. This is
frozen-scene renderer throughput, NOT gameplay FPS, and not equivalent to
BananaDS Max. It exits to Ports afterward; remove throughput.flag to play
normally. A hot start, unavailable thermal sensor, suspend, termination,
GL error or temperature >=75 C invalidates/aborts the test. The report
includes elapsed time, poses/s, reference workload/hash and temperature.
Match exact scene/camera and reference hash for comparisons. Final hash
is diagnostic (some materials use frame-dependent noise). Never publish
framebuffer data or ROM-derived captures. The raw log contains hashes only.
Full efficiency logs emit benchmark_segment_ready after a continuous
65-second normal-speed epoch (operator still verifies route/temperature).

### Paired reports and decisions

All three comparison tools accept --output-dir NEW_DIRECTORY and write
comparison.json and comparison.md. Example legacy A/B (same route, HUD off,
RGDS_PERF=0 for both builds, external sampler on both):

```sh
python3 tools/banana-external-report.py --compare --route courtyard --output-dir compare-old A1.external.log B1.external.log A2.external.log B2.external.log A3.external.log B3.external.log
python3 tools/banana-throughput-report.py --output-dir compare-renderer A1.log B1.log A2.log B2.log A3.log B3.log
```

The throughput comparator requires identical reference pixels and triangle
count, duration and thermal/clock-policy gates; --vary vertex_stream or
keep_depth permits exactly that experimental condition to differ. The old
034f98a and b186027 binaries can be compared using the external sampler
without recompiling them, but they cannot retroactively provide frozen
throughput or schema-2 engine counters. Keep O2/donor upload/normal clear
as the default and do not promote alternatives merely because CI passes.
Use at least three alternating matched pairs, inspect actual pixels/audio,
and remove an optimization only after measuring its marginal effect and
checking correctness. A difference inside measured run-to-run variation
is inconclusive, not a proof of no benefit.

### Recommended one-shot efficiency capture

Instead of an empty benchmark.flag, put the intended level and area on one
line (for example, `16 1`). The ordinary Ports launch now waits until that
scene is reached. It collects five seconds of whole warmup windows and
then at least 60 seconds of normal-speed uninterrupted windows using the
same boundary policy as the host comparator. Menu/resume/scene/mode reset
restarts the measurement. At completion the port exits cleanly at the end
of the game iteration and writes all report files. It does not force a
clock setting or certify that the capture passed the thermal/panel gates.
An empty flag still leaves the game running for unrestricted diagnosis.
Never use a nonempty efficiency marker and throughput.flag together.
Remove the marker to play normally. Keep a save backup as with any test.
