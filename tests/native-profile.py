"""Profile the real local owner under both trace settings, preserving counts."""
import os
import re
import subprocess
import sys

for trace in ("0", "1"):
    env = dict(os.environ, RGDS_NATIVE_PROFILE="1", RGDS_NATIVE_VISUAL_TRACE=trace,
               RGDS_NATIVE_PACE="1")
    r = subprocess.run([sys.argv[1], "--window"], env=env, capture_output=True,
                       text=True, timeout=25)
    log = r.stdout + r.stderr
    assert r.returncode == 0, log
    assert "[native-profile] swaps=11 game_swaps=3 menu_swaps=8" in log, log
    for stage, count in (("task", 2), ("color_sync", 2), ("compose", 11),
                         ("swap", 11), ("host_game_interval", 2)):
        assert re.search(r"side=native stage=" + stage + r" n=" + str(count) + r"\b", log), log
    assert re.search(r"\[native-profile-render\] tasks=2 presents=11 .*readbacks=2\b", log), log
    assert log.count("[native-swap]") == (11 if trace == "1" else 0), log
print("Native profile: same task, sync, swap, menu and readback counts with tracing on/off")
