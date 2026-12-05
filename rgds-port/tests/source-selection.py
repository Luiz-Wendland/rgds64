"""All selected/missing/excluded units retained; metadata cannot satisfy a link."""
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import source_selection as s

generated = "extracted/v/assets/objects/example/example.c"
graph = {"units": {"a.c": {"state": "candidate", "source_blob": "1" * 40},
                   "b.c": {"state": "candidate", "source_blob": "2" * 40},
                   "legacy.c": {"state": "excluded-native", "reason": "legacy backend"},
                   generated: {"state": "missing-generated"}}}
header = "assets/objects/example/example.h"
diagnostic = {"units": {"a.c": {"status": "PASS"}, "b.c": {"status": "BLOCKED"}},
              "public_declaration_headers": {header: {"missing_source": generated, "payload": "BLOCKED", "header_sha256": "a" * 64,
                                                      "rows": [{"symbol": "Tex", "bytes": 8}, {"symbol": "Display", "kind": "DList", "native_bytes": None}]}}}
plan = s.audit(graph, diagnostic, ["a.c", "b.c"], {}, {}, {"PortRgds_RunGraphicsTask"})
assert sum(plan["counts"].values()) == len(graph["units"])
assert plan["missing_asset_sources"][generated]["declaration_headers"] == [header]
assert plan["known_asset_declarations"]["Tex"]["native_bytes"] == 8
assert plan["known_asset_declarations"]["Display"]["native_bytes"] is None
assert plan["native_selection"] == "BLOCKED" and not plan["release_allowed"]
assert not plan["startup_provider_candidates"] and plan["missing_runtime_hooks"] == ["PortRgds_RunGraphicsTask"]
assert s.audit(graph, diagnostic, ["a.c"], {"b.c": "review needed"}, {}, set())["source_units"]["b.c"]["state"] == "EXPLICIT_UNREVIEWED_EXCLUSION"
try:
    s.audit(graph, diagnostic, ["a.c"], {}, {}, set())
except ValueError:
    pass
else:
    raise AssertionError("dropped candidate accepted")
diagnostic["public_declaration_headers"][header]["payload"] = "PASS"
try:
    s.audit(graph, diagnostic, ["a.c", "b.c"], {}, {}, set())
except ValueError:
    pass
else:
    raise AssertionError("declaration treated as storage")
print("source selection and absent asset provider accounting PASS")
