#!/usr/bin/env python3
from pathlib import Path
import runpy
import tempfile
import json
base = runpy.run_path(str(Path(__file__).resolve().parents[1] / "tools/miyoo64-port.py"))
profiles = ("o2", "o3", "o2-lto", "o3-lto")
identities = {}
for profile in profiles:
    _, cfg, identity = base["manifest"]("sm64", profile)
    assert cfg["build"]["make_variables"].get("BANANA_OPT_PROFILE", "o2") == profile
    assert identity not in identities.values()
    identities[profile] = identity
assert base["manifest"]("sm64")[2] == identities["o2"]
with tempfile.TemporaryDirectory() as temp:
    work = Path(temp)
    _, cfg, identity = base["manifest"]("sm64", "o2")
    (work / ".rgds64-port.json").write_text(json.dumps(
        dict(game=cfg["game"], donor_commit=cfg["donor"]["commit"], recipe_sha256=identity)))
    for profile in profiles[1:]:
        _, candidate, candidate_id = base["manifest"]("sm64", profile)
        try:
            base["checked_work"](candidate, candidate_id, work)
        except ValueError:
            pass
        else:
            raise AssertionError("mixed optimization-profile worktree accepted")
try:
    base["manifest"]("sm64", "fast-math")
except ValueError:
    pass
else:
    raise AssertionError("unknown profile accepted")
print("SM64 optimization profiles: unique identities and mixed work rejection passed")
