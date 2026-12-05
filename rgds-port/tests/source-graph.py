"""P1.6 parser and symbol attribution negative controls."""
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import source_graph as g
import source_diagnose as d

make="""VERSION := v1
GAME_EXCLUDE := %_JPN.c
GAME_DECOMP := $(filter-out $(GAME_EXCLUDE), $(shell find src/code -name '*.c' ! -name '*.inc.c')) $(wildcard src/libultra/gu/*.c)
PORT_GAME_SRCS := port/src/shim.c $(wildcard port/src_gen/*.c)
DEVKIT_SRCS := port/src/3ds_main.c
"""
paths=("src/code/main.c","src/code/a_JPN.c","src/code/a.inc.c","src/libultra/gu/math.c","src/libultra/gu/data.inc.c","port/src/shim.c","port/src/3ds_main.c","port/src_gen/map.c")
manifest={p:{"mode":"100644","blob":"0"*40} for p in paths}
assets="ASSET_SRCS := $(ASSET_EXTRACTED)/assets/foo.c assets/bar.c\n"
a,b,c,z,_=g.parse_lists(make,assets,manifest,{"version":"v1"})
assert a==["src/code/main.c","src/libultra/gu/data.inc.c","src/libultra/gu/math.c"]
assert b==["port/src/shim.c","port/src_gen/map.c"] and c==["port/src/3ds_main.c"]
assert z==["extracted/v1/assets/foo.c","assets/bar.c"]
for bad,asset in [(make.replace("$(shell find","$(shell touch"),assets),
                  (make,assets.replace("assets/bar.c","../../evil.c")),
                  (make,assets+"ASSET_SRCS := other.c\n"),
                  (make,assets.replace("assets/bar.c","$(ASSET_EXTRACTED)/assets/foo.c")),
                  (make.replace("port/src/shim.c","port/src/missing.c"),assets)]:
    try:g.parse_lists(bad,asset,manifest,{"version":"v1"})
    except ValueError:pass
    else:raise AssertionError("unsupported graph accepted")
raw=b"""  2: 0000000000000000     0 NOTYPE  GLOBAL DEFAULT  UND api
  3: 0000000000000010    12 FUNC    GLOBAL DEFAULT    1 game
  4: 0000000000000000     0 NOTYPE  WEAK DEFAULT  UND optional
  5: 0000000000000000     0 NOTYPE  LOCAL DEFAULT    1 local
"""
syms=d.symbols(raw)
assert [x["name"] for x in syms]==["api","game","optional"]
units={"a.c":{"status":"PASS","symbols":syms},
       "b.c":{"status":"PASS","symbols":[{"name":"api","role":"definition","binding":"GLOBAL","type":"FUNC"}]},
       "c.c":{"status":"BLOCKED","symbols":[{"name":"optional","role":"definition","binding":"GLOBAL","type":"FUNC"}]}}
r,dups=d.attribute(units,{},set())
assert r["api"]["classification"]=="object-provider-candidate"
assert r["optional"]["classification"]=="weak-undefined" and not dups
units["b.c"]["symbols"].append({"name":"game","role":"definition","binding":"GLOBAL","type":"FUNC"})
assert "game" in d.attribute(units,{},set())[1]
assert d.reason("a.c: fatal error: missing.h: No such file or directory","preprocess",1)=="missing-header"
assert d.reason("error: cast from pointer to integer of different size","compile",1)=="pointer-width"
print("source graph grammar, traversal, duplicate rejection and object-symbol attribution PASS")

u32="""extern const unsigned int texture[] __attribute__((weak));
const PortU32Asset gPortU32Assets[] = {
    { texture, 16 },
};
const int gPortU32AssetCount = 1;
"""
assert g.parse_u32_assets(u32)=={"texture":16}
for bad in (u32.replace("16","15"),u32.replace("= 1;","= 2;"),u32.replace("{ texture, 16 },","{ alien, 16 },")):
    try:g.parse_u32_assets(bad)
    except ValueError:pass
    else:raise AssertionError("invalid wire metadata accepted")
dyn=b"""  2: 0000000000000000     0 FUNC    GLOBAL DEFAULT  UND missing@V1 (2)
  3: 0000000000000010    12 FUNC    GLOBAL DEFAULT    1 api@@V2
  4: 0000000000000010    12 FUNC    GLOBAL DEFAULT    1 api@V1
  5: 0000000000000010    12 FUNC    GLOBAL HIDDEN     1 hidden
  6: 0000000000000010    12 FUNC    WEAK   DEFAULT    1 plain
"""
assert d.dynamic_exports(dyn)=={"api":["V2"],"plain":[""]}
r,_=d.attribute({"a.c":units["a.c"]},{},set(),{"api":[{"soname":"libc.so.6"}]})
assert r["api"]["classification"]=="firmware-export-candidate"
print("u32 asset metadata and versioned firmware export controls PASS")
