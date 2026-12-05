"""P1.7 offline native title preparation gate; no compilation or ROM access.

Consumes the P1.6 conversion/build/diagnostic receipts, never runs donor code.
A candidate is not a final build selection and a diagnostic export is not a
resolved linker symbol. This tool cannot approve a title, ELF or release.
"""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import sys

HEX40 = re.compile(r"[0-9a-f]{40}")
HEX64 = re.compile(r"[0-9a-f]{64}")


def need(ok, message):
    if not ok:
        raise ValueError(message)


def canonical(value):
    return (json.dumps(value, sort_keys=True, indent=2, ensure_ascii=True) + "\n").encode()


def digest(data):
    return hashlib.sha256(data).hexdigest()


def unique_pairs(pairs):
    result = {}
    for key, value in pairs:
        need(key not in result, "duplicate JSON key: " + key)
        result[key] = value
    return result


def load(path):
    need(path.is_file() and not path.is_symlink(), "missing or symlinked receipt: " + str(path))
    data = path.read_bytes()
    return json.loads(data, object_pairs_hook=unique_pairs), digest(data)


def safe_unit(path):
    p = PurePosixPath(path)
    return (not p.is_absolute() and p.as_posix() == path and ".." not in p.parts
            and bool(re.fullmatch(r"[A-Za-z0-9_.+-]+(?:/[A-Za-z0-9_.+-]+)*\.c", path)))


def prepare(conversion, build, diagnostic, diagnostic_sha, selection=None):
    need(all(x.get("schema") == 1 for x in (conversion, build, diagnostic)), "unsupported receipt schema")
    need(conversion["conversion_status"] == "converted", "conversion incomplete")
    tree = conversion["converted_tree"]
    need(HEX40.fullmatch(tree) and tree == build["converted_tree"], "converted tree identity differs")
    need(conversion["source"] == build["source"] and conversion["game"] == build["game"], "donor or game identity differs")
    need(build["kind"] == "probe" and build["full_game_link"] is False, "not a P1.6 probe receipt")
    graph = conversion["source_graph"]
    summary = build["source_graph_diagnostic"]
    need(graph["source_selection"] == "PASS" and diagnostic["coverage"] == summary["status"] == "PASS", "incomplete diagnosis")
    need(HEX64.fullmatch(diagnostic_sha) and summary["report_sha256"] == diagnostic_sha, "diagnostic digest differs")
    candidates = {p: r for p, r in graph["units"].items() if r["state"] == "candidate"}
    missing = sorted(p for p, r in graph["units"].items() if r["state"] == "missing-generated")
    units = diagnostic["units"]
    need(bool(candidates) and set(candidates) == set(units), "candidate coverage differs")
    need(len(candidates) == diagnostic["candidate_units"] == summary["candidate_units"], "candidate count differs")
    need(missing == diagnostic["missing_generated"] and len(missing) == summary["missing_generated"], "missing generation census differs")
    for path, row in units.items():
        need(safe_unit(path), "invalid candidate path: " + path)
        need(HEX40.fullmatch(candidates[path]["source_blob"]) and row["source_blob"] == candidates[path]["source_blob"], "source blob differs: " + path)
        need(row["status"] in ("PASS", "BLOCKED"), "invalid TU status: " + path)
        if row["status"] == "PASS":
            need(row["compile"] == row["preprocess"] == "PASS" and row["compiler_exit"] == 0, "inconsistent compile receipt: " + path)
            n = row["static_markers"]
            need(type(n) is int and n >= 0, "unknown marker count: " + path)
            need((n == 0 and row["marker_lowering"] == "NOT NEEDED") or (n > 0 and row["marker_lowering"] == "PASS" and row["lowered_records"] == n), "inconsistent static lowering: " + path)
    excluded = {}
    if selection is not None:
        need(selection.get("schema") == 1 and selection["converted_tree"] == tree, "selection tree differs")
        need(set(selection) == {"schema", "converted_tree", "units"}, "unknown selection fields")
        need(set(selection["units"]) == set(candidates), "selection must classify every candidate")
        for path, row in selection["units"].items():
            need(row.get("source_blob") == candidates[path]["source_blob"], "selection source blob differs: " + path)
            need(row.get("state") in ("include", "exclude"), "invalid selection state: " + path)
            if row["state"] == "exclude":
                need(isinstance(row.get("reason"), str) and bool(row["reason"].strip()), "exclusion without reason: " + path)
                excluded[path] = row["reason"]
    included = sorted(set(candidates) - set(excluded))
    need(bool(included), "empty title selection")
    blocked = {p: units[p].get("reason") for p in included if units[p]["status"] != "PASS"}
    providers, consumers = {}, {}
    for path in included:
        if path in blocked:
            continue
        for sym in units[path]["symbols"]:
            role, binding = sym["role"], sym["binding"]
            need(role in ("definition", "common", "undefined") and binding in ("GLOBAL", "WEAK", "UNIQUE", "GNU_UNIQUE"), "unknown symbol classification")
            table = consumers if role == "undefined" else providers
            table.setdefault(sym["name"], []).append({"unit": path, "role": role, "binding": binding})
    duplicates = {name: rows for name, rows in sorted(providers.items()) if sum(r["role"] == "definition" and r["binding"] != "WEAK" for r in rows) > 1}
    unresolved = {}
    hooks = set(conversion["platform_audit"]["required_native_hooks"])
    import source_selection
    selection_audit = source_selection.audit(graph, diagnostic, included, excluded, providers, hooks)
    for name, refs in sorted(consumers.items()):
        if name in providers:
            continue
        original = diagnostic["symbols"].get(name, {})
        if name in hooks:
            kind = "runtime-hook"
        elif name in selection_audit["known_asset_declarations"]:
            kind = "missing-generated-asset"
        elif all(r["binding"] == "WEAK" for r in refs):
            kind = "weak-undefined-review"
        elif original.get("firmware_candidates"):
            kind = "firmware-link-required"
        elif graph["linker_symbol_candidates"].get(name):
            kind = "linker-metadata-review"
        else:
            kind = "missing-provider"
        unresolved[name] = {"classification": kind, "consumers": refs,
                            "excluded_providers": sorted({r["unit"] for r in original.get("object_providers", []) if r["unit"] in excluded})}
    wire = diagnostic["asset_wire_receipt"]
    need(wire["table_native_abi"] == "PASS", "asset table ABI not verified")
    return {"schema": 1, "game": build["game"], "source": build["source"], "converted_tree": tree,
            "sdk": build["sdk"], "diagnostic_sha256": diagnostic_sha,
            "selection": "CANDIDATE" if selection is None else "EXPLICIT_UNREVIEWED",
            "selection_audit": selection_audit,
            "included": included, "excluded": excluded, "blocked_units": blocked,
            "missing_generated": missing, "duplicate_strong_symbols": duplicates,
            "unresolved": unresolved, "required_hooks_without_selected_definition": sorted(hooks - set(providers)),
            "static_records_observed": sum(units[p]["static_markers"] for p in included if p not in blocked),
            "unknown_marker_units": sorted(set(blocked) | set(missing)),
            "asset_wire_table": wire["table_native_abi"], "asset_spans": wire["asset_spans"],
            "public_declaration_headers": diagnostic.get("public_declaration_headers", {}),
            "asset_provenance": "NOT RUN", "linked_asset_extents": "NOT RUN",
            "title_link": "BLOCKED", "rom_free_proven": False, "release_allowed": False,
            "scope": "offline consistency and selected-object dependency planning; no object reuse, final link, asset generation or hardware proof"}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--conversion", required=True, type=Path)
    p.add_argument("--build", required=True, type=Path)
    p.add_argument("--diagnostic", required=True, type=Path)
    p.add_argument("--selection", type=Path)
    p.add_argument("--output", type=Path)
    args = p.parse_args()
    try:
        conversion, ch = load(args.conversion)
        build, bh = load(args.build)
        diagnostic, dh = load(args.diagnostic)
        selection, sh = load(args.selection) if args.selection else (None, None)
        result = prepare(conversion, build, diagnostic, dh, selection)
        result.update(conversion_sha256=ch, build_sha256=bh, selection_sha256=sh)
        data = canonical(result)
        if args.output:
            with args.output.open("xb") as f:
                f.write(data)
        else:
            sys.stdout.buffer.write(data)
        return 0
    except (ValueError, TypeError, KeyError, AttributeError, OSError) as exc:
        print("title preparation rejected: " + str(exc), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
