"""P1.7 offline receipt and selection controls (no SDK or game data)."""
from copy import deepcopy
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import source_prepare as p

TREE = "1" * 40
BLOB = "2" * 40
SRC = {"commit": "3" * 40}

def sym(name, role, binding="GLOBAL"):
    return {"name": name, "role": role, "binding": binding}


def unit(symbols, markers=0):
    return {"source_blob": BLOB, "status": "PASS", "compile": "PASS", "preprocess": "PASS",
            "compiler_exit": 0, "static_markers": markers,
            "marker_lowering": "PASS" if markers else "NOT NEEDED",
            "lowered_records": markers, "symbols": symbols}


def fixture():
    units = {"a.c": unit([sym("api", "undefined"), sym("backend", "undefined"), sym("cos", "undefined"), sym("weak", "undefined", "WEAK")], 2),
             "b.c": unit([sym("api", "definition")]),
             "c.c": {"source_blob": BLOB, "status": "BLOCKED", "reason": "missing-header"}}
    graph = {"source_selection": "PASS", "units": {x: {"state": "candidate", "source_blob": BLOB} for x in units}, "linker_symbol_candidates": {}}
    graph["units"]["assets/missing.c"] = {"state": "missing-generated"}
    conversion = {"schema": 1, "game": "mm", "source": SRC, "converted_tree": TREE, "conversion_status": "converted",
                  "source_graph": graph, "platform_audit": {"required_native_hooks": ["backend"]}}
    diagnostic = {"schema": 1, "coverage": "PASS", "candidate_units": 3, "units": units,
                  "missing_generated": ["assets/missing.c"], "symbols": {"api": {"object_providers": [{"unit": "b.c"}]}, "cos": {"firmware_candidates": [{"soname": "libm.so.6"}]}},
                  "asset_wire_receipt": {"table_native_abi": "PASS", "asset_spans": {"texture": {"status": "NOT PRESENT IN COMPILED OBJECTS"}}}}
    build = {"schema": 1, "kind": "probe", "full_game_link": False, "game": "mm", "source": SRC, "converted_tree": TREE,
             "sdk": {"release": "test"}, "source_graph_diagnostic": {"status": "PASS", "candidate_units": 3, "missing_generated": 1}}
    return conversion, build, diagnostic


def prepare(c, b, d, selection=None):
    sha = p.digest(p.canonical(d))
    b["source_graph_diagnostic"]["report_sha256"] = sha
    return p.prepare(c, b, d, sha, selection)


def rejected(fn):
    try:
        fn()
    except ValueError:
        return
    raise AssertionError("invalid receipt accepted")

c, b, d = fixture()
r = prepare(c, b, d)
assert r == prepare(c, b, d)
assert r["selection"] == "CANDIDATE" and r["title_link"] == "BLOCKED" and not r["release_allowed"]
assert r["blocked_units"] == {"c.c": "missing-header"}
assert r["static_records_observed"] == 2 and r["unknown_marker_units"] == ["assets/missing.c", "c.c"]
assert r["required_hooks_without_selected_definition"] == ["backend"]
assert r["unresolved"]["backend"]["classification"] == "runtime-hook"
assert r["unresolved"]["cos"]["classification"] == "firmware-link-required"
assert r["unresolved"]["weak"]["classification"] == "weak-undefined-review"
assert "api" not in r["unresolved"]
selection = {"schema": 1, "converted_tree": TREE, "units": {x: {"state": "include", "source_blob": BLOB} for x in d["units"]}}
selection["units"]["b.c"].update(state="exclude", reason="test alternate provider")
r = prepare(c, b, d, selection)
assert r["selection"] == "EXPLICIT_UNREVIEWED" and r["unresolved"]["api"]["excluded_providers"] == ["b.c"]
assert r["missing_generated"] == ["assets/missing.c"]
d["units"]["a.c"]["symbols"].append(sym("api", "definition"))
assert "api" in prepare(c, b, d)["duplicate_strong_symbols"]
for change in (lambda c,b,d: c.update(converted_tree="0"*40),
               lambda c,b,d: d["units"].pop("b.c"),
               lambda c,b,d: d["units"]["a.c"].update(source_blob="0"*40),
               lambda c,b,d: d["units"]["a.c"].update(lowered_records=1),
               lambda c,b,d: d.update(missing_generated=[]),
               lambda c,b,d: b.update(game="oot"),
               lambda c,b,d: d["asset_wire_receipt"].update(table_native_abi="FAIL")):
    cc, bb, dd = fixture()
    change(cc, bb, dd)
    rejected(lambda: prepare(cc, bb, dd))
cc, bb, dd = fixture()
prepare(cc, bb, dd)
rejected(lambda: p.prepare(cc, bb, dd, "0"*64))
for change in (lambda s: s["units"].pop("a.c"),
               lambda s: s["units"]["b.c"].pop("reason"),
               lambda s: s["units"]["a.c"].update(source_blob="0"*40)):
    ss = deepcopy(selection)
    change(ss)
    rejected(lambda: prepare(cc, bb, dd, ss))
print("P1.7 offline preparation: deterministic selection, symbol closure, marker accounting and rejection controls PASS")
