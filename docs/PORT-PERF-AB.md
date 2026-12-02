# RG DS Plus: compare two builds of a port

Start the baseline and candidate with `RGDS_PERF=1`. This protocol uses
the shared `[rgds-perf]` logger (currently used by SM64). Ports not
emitting this format need their own collector until they adopt it. Use the
same firmware, save/progress, scene, route, input sequence, resolution,
presentation mode, display layout and audio settings. Allow both games to
warm up and run at least three alternating pairs. Avoid menus, pauses
and scene transitions inside a capture. Keep hardware captures private
unless reviewed separately.

For each pair choose the same number of complete windows. Take line
numbers from `nl -ba run.log`; select windows after the scene marker
and away from the first partial window after a mode change. Create a
manifest beside each log, for example:

```json
{
  "port": "sm64",
  "build": "verified git SHA of this executable",
  "firmware": "device firmware version",
  "level": 6,
  "area": 1,
  "resolution": "640x480",
  "present_fps": 60,
  "sequence": "description or ID of the identical gameplay sequence",
  "profile": "same layout, audio, power and interpolation settings",
  "log": "run.log",
  "first_line": 42,
  "last_line": 82
}
```

```sh
python3 tools/compare-port-perf.py baseline.json candidate.json
python3 tests/compare-port-perf.py
```

Read across repetitions, not just the best pair. A smaller Fast3D submit
time points to less host work, but does not prove faster GPU execution.
The script reports the median of each window's p95, **not** the combined
frame-level p95. Confirm duplicate frames, presentation pacing and visual
defects on the display. Missing GPU counter samples are treated as unknown
and omitted, never approximated as zero. CPU is in percent of one core
(e.g. 150% is 1.5 core equivalents). Compare normal gameplay before and
after changes; measure each supported presentation rate and resolution as
its own pair, not as interchangeable configurations.

For the final SM64 candidate, keep the default O2 build and donor vertex
upload for the first comparison. In a separate matched pair test each
opt-in upload/clear strategy or compiler profile. The trace records
render-normalized draw batches, triangles, vertex bytes and texture
hits/misses/reuses/evictions when available; do not infer these from older
logs. See [the candidate checklist](NATIVE-PERFORMANCE-CANDIDATE.md).
