"""Classify all required title sources and known absent asset providers.

An extern declaration is not storage. A tracked file is not automatically
approved asset provenance. A successful probe is not a complete selection.
"""
from pathlib import PurePosixPath
import re


def need(ok, msg):
    if not ok:
        raise ValueError(msg)


def source_kind(path):
    p = PurePosixPath(path).parts
    if len(p) >= 4 and p[0] == "extracted" and p[2] == "assets":
        return "extracted-asset-source"
    if len(p) >= 4 and p[0] == "build" and p[2] == "assets":
        if p[3] == "audio":
            return "generated-audio-source"
        if p[3] == "text":
            return "encoded-message-source"
        return "generated-asset-source"
    if path == "port/src_gen/sequence_font_table_data.c":
        return "generated-sequence-font-source"
    return "unattributed-generation-source"


def audit(graph, diagnostic, included, excluded, providers, hooks):
    missing = {p: {"kind": source_kind(p), "origin": r.get("origin"), "payload": "BLOCKED",
                   "declaration_headers": []}
               for p, r in sorted(graph["units"].items()) if r["state"] == "missing-generated"}
    declarations = {}
    for header, receipt in sorted(diagnostic.get("public_declaration_headers", {}).items()):
        unit = receipt["missing_source"]
        need(unit in missing and receipt["payload"] == "BLOCKED", "declaration receipt does not name absent payload")
        need(re.fullmatch(r"[0-9a-f]{64}", receipt["header_sha256"]), "invalid declaration hash")
        missing[unit]["declaration_headers"].append(header)
        for row in receipt["rows"]:
            sym = row["symbol"]
            need(re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", sym) and sym not in declarations, "ambiguous public asset symbol: " + sym)
            declarations[sym] = {"header": header, "missing_source": unit,
                                 "native_bytes": row.get("native_bytes", row.get("bytes")),
                                 "kind": row.get("kind", "Texture"), "payload": "BLOCKED"}
    units = {}
    for path, row in sorted(graph["units"].items()):
        state = row["state"]
        if state == "candidate":
            if path in excluded:
                status = "EXPLICIT_UNREVIEWED_EXCLUSION"
            else:
                need(path in included, "candidate dropped from selection: " + path)
                status = "OBJECT_DIAGNOSTIC_PASS" if diagnostic["units"][path]["status"] == "PASS" else "COMPILE_BLOCKED"
        elif state == "missing-generated":
            status = "GENERATED_SOURCE_BLOCKED"
        elif state in ("excluded-native", "excluded-donor"):
            status = "REVIEWED_GRAPH_EXCLUSION"
        else:
            raise ValueError("unknown source selection state: " + state)
        units[path] = {"state": status, "source_blob": row.get("source_blob"), "origin": row.get("origin")}
        if state in ("excluded-native", "excluded-donor"):
            units[path]["reason"] = row.get("reason")
        if path in excluded:
            units[path]["reason"] = excluded[path]
    counts = {}
    blocked_reasons = {}
    for path, row in units.items():
        state = row["state"]
        counts[state] = counts.get(state, 0) + 1
        if state == "COMPILE_BLOCKED":
            reason = diagnostic["units"][path].get("reason") or "unknown"
            blocked_reasons[reason] = blocked_reasons.get(reason, 0) + 1
    deferred_hooks = sorted(set(hooks) - set(providers))
    return {"source_units": units, "counts": counts, "blocked_reasons": blocked_reasons,
            "missing_asset_sources": missing,
            "known_asset_declarations": declarations,
            "startup_provider_candidates": providers.get("main", []),
            "game_entry_provider_candidates": providers.get("Main", []),
            "missing_runtime_hooks": deferred_hooks,
            "p2_deferred_hooks": deferred_hooks,
            "native_selection": "BLOCKED", "object_provenance": "NOT RUN",
            "asset_payload_provenance": "NOT RUN", "release_allowed": False}
