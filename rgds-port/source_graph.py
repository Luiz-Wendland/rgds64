"""Reviewable donor build-source census. Never evaluate donor Make or shell.

The parser recognizes the source-selection grammar of the two pinned
Zelda-family donors, not arbitrary Makefiles. An unrecognized expression,
changed build input, or duplicate unit is a hard diagnostic error. The
result is a native *candidate* graph, not an executable build plan.
"""
import hashlib
from pathlib import PurePosixPath
import re

PATH=re.compile(r"[A-Za-z0-9_.+-]+(?:/[A-Za-z0-9_.+-]+)*")
SYMBOL=re.compile(r"([A-Za-z_.$][A-Za-z0-9_.$]*)\s*=\s*(.*?)\s*;\s*$")
def need(ok,msg):
    if not ok:raise ValueError(msg)
def blob(data):
    return hashlib.sha1(b"blob "+str(len(data)).encode()+b"\0"+data).hexdigest()
def checked_path(p):
    need(PATH.fullmatch(p) and all(x not in (".","..") for x in p.split("/")),"unsupported graph path "+repr(p))
    return p
def lines(s):
    # Only reviewed assignments; never execute $(shell ...) or make.
    return re.sub(r"\\\r?\n"," ",s).splitlines()
def assignments(s,key):
    return [x.split(":=",1)[1].strip() for x in lines(s) if re.match(r"^"+re.escape(key)+r"\s*:=",x)]
def one(s,key):
    a=assignments(s,key)
    need(len(a)==1,"expected exactly one "+key+" assignment")
    return a[0]
def files_under(manifest,root):
    checked_path(root)
    prefix=root+"/"
    return sorted(p for p,r in manifest.items() if p.startswith(prefix) and r["mode"]!="120000" and p.endswith(".c") and not p.endswith(".inc.c"))
def match_make(path,pattern):
    return re.fullmatch(re.escape(pattern).replace("%",".*"),path) is not None
def expand_wildcards(s,manifest):
    def expansion(m):
        root=checked_path(m.group(1))
        # GNU Make wildcard includes .inc.c; the find expression alone excludes it.
        return " ".join(sorted(p for p,r in manifest.items() if p.startswith(root+"/")
                               and p.endswith(".c") and r["mode"]!="120000"
                               and p.count("/")==root.count("/")+1))
    s=re.sub(r"\$\(\s*wildcard\s+([A-Za-z0-9_./+-]+)/\*\.c\s*\)",expansion,s)
    return [checked_path(p) for p in s.split()]
def parse_lists(make,assets,manifest,profile):
    version=one(make,"VERSION")
    need(version==profile["version"],"unreviewed donor version")
    exclude=one(make,"GAME_EXCLUDE").split()
    need(all(re.fullmatch(r"[A-Za-z0-9_./%+-]+",p) and ".." not in p for p in exclude),"unsupported exclusion pattern")
    expr=one(make,"GAME_DECOMP")
    m=re.fullmatch(r"\$\(\s*filter-out\s+\$\(GAME_EXCLUDE\),\s*\$\(shell\s+find\s+([A-Za-z0-9_./\s-]+?)\s+-name\s+'\*\.c'\s+!\s+-name\s+'\*\.inc\.c'\)\)\s+\$\(wildcard\s+src/libultra/gu/\*\.c\)",expr)
    need(m is not None,"unsupported GAME_DECOMP expression")
    decomp=[]
    for root in m.group(1).split():
        decomp.extend(p for p in files_under(manifest,root) if not any(match_make(p,x) for x in exclude))
    # Donor applies exclusions to find only, not the final gu wildcard.
    decomp+=expand_wildcards("$(wildcard src/libultra/gu/*.c)",manifest)
    shims=expand_wildcards(one(make,"PORT_GAME_SRCS"),manifest)
    backends=expand_wildcards(one(make,"DEVKIT_SRCS"),manifest)
    asset_expr=one(assets,"ASSET_SRCS").replace("$(ASSET_BUILDDIR)","build/"+version).replace("$(ASSET_EXTRACTED)","extracted/"+version)
    asset_list=[checked_path(x) for x in asset_expr.split()]
    asset_filter=assignments(make,"ASSET_SRCS")
    if asset_filter:
        need(asset_filter==["$(filter-out $(wildcard assets/objects/gameplay_keep/*.c),$(ASSET_SRCS))"],"unknown asset filter")
        drop=set(expand_wildcards("$(wildcard assets/objects/gameplay_keep/*.c)",manifest))
        asset_list=[x for x in asset_list if x not in drop]
    selected=decomp+shims+backends+asset_list
    need(len(selected)==len(set(selected)),"duplicate donor translation unit")
    need(all(p.endswith(".c") for p in selected),"non-C unit in C source list")
    need(all(p in manifest and manifest[p]["mode"]!="120000" for p in decomp+shims+backends),"missing selected donor source")
    return decomp,shims,backends,asset_list,exclude
def linker_metadata(tree,make,manifest):
    paths=sorted(set(re.findall(r"-Wl,-T,(port/[A-Za-z0-9_./+-]+\.ld)",make)))
    need(paths,"no donor linker metadata")
    result={};symbols={}
    for p in paths:
        need(p in manifest and manifest[p]["mode"]!="120000","missing linker metadata "+p)
        raw=(tree/p).read_bytes()
        need(blob(raw)==manifest[p]["blob"],"changed linker input "+p)
        text=re.sub(r"/\*[\s\S]*?\*/",lambda m:"\n"*m.group(0).count("\n"),raw.decode())
        unresolved=[]
        local=0
        for n,line in enumerate(text.splitlines(),1):
            line=line.strip()
            if not line:continue
            m=SYMBOL.fullmatch(line)
            if not m:
                unresolved.append(n);continue
            name,value=m.groups()
            kind="integer" if re.fullmatch(r"(?:0[xX][0-9a-fA-F]+|[0-9]+)",value) else "expression"
            symbols.setdefault(name,[]).append({"path":p,"kind":kind})
            local+=1
        result[p]={"blob":manifest[p]["blob"],"assignments":local,"unparsed_lines":unresolved}
    return result,symbols
def parse_u32_assets(text):
    stripped=re.sub(r"/\*[\s\S]*?\*/","",text)
    decl=re.findall(r"extern const unsigned int ([A-Za-z_]\w*)\[\] __attribute__\(\(weak\)\);",stripped)
    m=re.search(r"const PortU32Asset gPortU32Assets\[\]\s*=\s*\{([\s\S]*?)\};",stripped)
    count=re.findall(r"const int gPortU32AssetCount\s*=\s*(\d+)\s*;",stripped)
    need(m is not None and len(count)==1,"unreviewed u32 asset table")
    rows={}
    for line in m.group(1).splitlines():
        if not line.strip():continue
        r=re.fullmatch(r"\s*\{\s*([A-Za-z_]\w*)\s*,\s*(\d+)\s*\},\s*",line)
        need(r is not None,"unreviewed u32 asset row")
        name,size=r.group(1),int(r.group(2))
        need(name not in rows and 0<size<=0xffffffff and size%4==0,"invalid u32 asset span "+name)
        rows[name]=size
    need(len(rows)==int(count[0])==len(decl) and set(rows)==set(decl),
         "u32 asset declaration/row/count mismatch")
    return rows

def asset_wire_metadata(tree,manifest,profile):
    p="port/src_gen/u32_asset_ranges.c";hdr="port/include/port_u32_assets.h"
    need(manifest.get(p,{}).get("blob")==profile["u32_asset_blob"],"unreviewed u32 asset table")
    need(manifest.get(hdr,{}).get("blob")==profile["u32_header_blob"],"unreviewed u32 asset header")
    for path in (p,hdr):
        need(blob((tree/path).read_bytes())==manifest[path]["blob"],"asset metadata source changed")
    rows=parse_u32_assets((tree/p).read_text())
    need(len(rows)==profile["u32_rows"],"u32 asset count differs from reviewed donor")
    return {"source":p,"source_blob":profile["u32_asset_blob"],"header_blob":profile["u32_header_blob"],
            "rows":rows,"row_count":len(rows),"declared_bytes":sum(rows.values()),
            "wire_word_bytes":4,"native_record_bytes_expected":16,
            "source_metadata":"PASS","linked_asset_extents":"NOT RUN",
            "scope":"declared u32 texture/TLUT byte spans; absent generated arrays are not verified"}

def make_graph(tree,manifest,recipe,rule_rows):
    profile=recipe["source_graph"]
    makepath="Makefile.3ds";assetpath="port/asset_srcs.mk"
    for path,digest in ((makepath,profile["make_blob"]),(assetpath,profile["asset_list_blob"])):
        need(manifest.get(path,{}).get("blob")==digest,"unreviewed source selection input "+path)
        need(blob((tree/path).read_bytes())==digest,"source selection input changed "+path)
    make=(tree/makepath).read_text();assets=(tree/assetpath).read_text()
    decomp,shims,backends,asset_list,exclude=parse_lists(make,assets,manifest,profile)
    defs=one(make,"GAME_DEFS").split()
    need(all(re.fullmatch(r"-D[A-Za-z_][A-Za-z0-9_]*(?:=[A-Za-z0-9_]+)?",x) for x in defs),"unreviewed define syntax")
    drop={"__3DS__","_3DS","TARGET_N3DS","ARM11","_MIPS_SZINT","_MIPS_SZLONG","_MIPS_SZPTR"}
    removed=[x for x in defs if x[2:].split("=")[0] in drop]
    defs=[x for x in defs if x not in removed]
    for required in ("-DPORT_RGDS_NATIVE","-DGBI_DOWHILE","-D_LANGUAGE_C"):
        if required not in defs:defs.append(required)
    # The N64 game-variant flags are kept as donor semantics for diagnostics,
    # not a license to use physical MMIO at runtime. Hosted libc is required.
    include_dirs=["port/include","port/src","port/src/gfx","port/src/gfx/PR",
                  "include","include/audio","src","build/"+profile["version"],
                  ".","extracted/"+profile["version"]]
    rows={}
    def add(p,origin,state,reason=None):
        row={"origin":origin,"state":state,"source_blob":manifest.get(p,{}).get("blob")}
        if reason:row["reason"]=reason
        rows[p]=row
    for p in decomp:
        if p in profile["native_exclude"]:
            add(p,"game","excluded-native",profile["native_exclude"][p])
        else:add(p,"game","candidate")
    for p in shims:add(p,"shim-or-generated","candidate")
    for p in backends:
        if p in profile["native_exclude"] or p.startswith("port/src/gfx3ds/"):
            add(p,"donor-backend","excluded-native",profile["native_exclude"].get(p,"PICA200 backend"))
        else:add(p,"donor-backend","candidate")
    for p in asset_list:
        # A tracked source is only a candidate, not proof that generated
        # dependencies or native layout are present/licensed.
        present=p in manifest and manifest[p]["mode"]!="120000"
        add(p,"asset-list","candidate" if present else "missing-generated",
            None if present else "declared asset source absent in clean checkout")
    for p in profile["missing_generated"]:
        need(p not in rows and p not in manifest,"generated-source contract changed "+p)
        add(p,"donor-generation-rule","missing-generated","explicit generation target; no ROM generation in diagnostic")
    for p,entry in sorted(manifest.items()):
        if not p.startswith(("src/","port/src/","port/src_gen/","assets/")) or not p.endswith((".c",".cpp",".cc",".s",".S",".asm")):continue
        if p not in rows:
            add(p,"unselected-source","excluded-donor","not in reviewed donor source selection; no inferred replacement")
    for p in profile["native_exclude"]:
        need(p in rows and rows[p]["state"]=="excluded-native","reviewed native exclusion absent "+p)
    for row in rule_rows:
        if row["path"].endswith(".c"):
            need(row["path"] in rows and rows[row["path"]]["state"]=="candidate",
                 "converted C unit missing from candidate graph "+row["path"])
    ld,symbols=linker_metadata(tree,make,manifest)
    counts={}
    for row in rows.values():counts[row["state"]]=counts.get(row["state"],0)+1
    return {"schema":1,"source_selection":"PASS","make_blob":profile["make_blob"],
            "asset_list_blob":profile["asset_list_blob"],"version":profile["version"],
            "defines":defs,"removed_donor_defines":removed,"include_dirs":include_dirs,
            "donor_exclusions":exclude,"units":dict(sorted(rows.items())),"counts":counts,
            "declared_asset_sources":len(asset_list),"asset_wire_metadata":asset_wire_metadata(tree,manifest,profile),
            "linker_metadata":ld,
            "linker_symbol_candidates":symbols,"native_build_selection":"CANDIDATE",
            "scope":"pinned source-list grammar and source inventory; no donor make execution, no game link",
            "release_allowed":False}
