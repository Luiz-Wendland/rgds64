"""Capability-driven source conversion. Only audited, revision-pinned rules execute."""
import argparse
import difflib
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import posixpath
import re
import shutil
import stat
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parent
CAT = ROOT / "conversion"
HEX40 = re.compile(r"[0-9a-f]{40}")
ENGINE_SCHEMA = 1

def require(ok, message):
    if not ok:
        raise ValueError(message)

def canonical(value):
    return (json.dumps(value, sort_keys=True, indent=2, ensure_ascii=True) + "\n").encode()

def digest(data):
    return hashlib.sha256(data).hexdigest()

def engine_identity():
    # Rules and recipe hashes alone cannot identify changes in the executor.
    return {"schema": ENGINE_SCHEMA, "source_flow_sha256": digest(Path(__file__).read_bytes()),
            "source_static_sha256": digest(Path(__file__).with_name("source_static.py").read_bytes()),
            "source_vrom_sha256": digest(Path(__file__).with_name("source_vrom.py").read_bytes()),
            "source_platform_sha256": digest(Path(__file__).with_name("source_platform.py").read_bytes()),
            "source_graph_sha256": digest(Path(__file__).with_name("source_graph.py").read_bytes()),
            "source_diagnose_sha256": digest(Path(__file__).with_name("source_diagnose.py").read_bytes()),
            "source_title_abi_sha256": digest(Path(__file__).with_name("source_title_abi.py").read_bytes()),
            "source_message_sha256": digest(Path(__file__).with_name("source_message.py").read_bytes()),
            "source_asset_headers_sha256": digest(Path(__file__).with_name("source_asset_headers.py").read_bytes()),
            "source_geometry_headers_sha256": digest(Path(__file__).with_name("source_geometry_headers.py").read_bytes()),
            "source_native_decls_sha256": digest(Path(__file__).with_name("source_native_decls.py").read_bytes())}

def blob(data):
    return hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest()

def run(*args, **kwargs):
    return subprocess.check_output([str(a) for a in args], **kwargs)

def load(path):
    return json.loads(path.read_bytes())

def read_recipe(game):
    require(re.fullmatch(r"[a-z0-9-]+", game), "invalid game id")
    path = CAT / "recipes" / (game + ".json")
    r = load(path)
    require(r["schema"] == 1 and r["game"] == game, "invalid conversion recipe")
    require(HEX40.fullmatch(r["source"]["commit"]) and HEX40.fullmatch(r["source"]["tree"]),
            "source revision and tree must be pinned")
    require(re.fullmatch(r"https://github\.com/[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+\.git", r["source"]["url"]),
            "unsupported donor URL")
    return r, digest(path.read_bytes())

def read_rules(r):
    out = []
    require(isinstance(r["rules"],list) and len(r["rules"])==len(set(r["rules"])),
            "invalid or duplicate rule sequence")
    for name in r["rules"]:
        require(re.fullmatch(r"[a-z0-9.-]+@[1-9][0-9]*", name), "invalid rule id")
        path = CAT / "rules" / (name + ".json")
        rule = load(path)
        require(rule["schema"] == 1 and name == rule["id"] + "@" + str(rule["version"]),
                "rule identity mismatch")
        require(isinstance(rule["requires"],list) and isinstance(rule["contexts"],list)
                and isinstance(rule["test"],dict), "incomplete rule contract")
        for ctx in rule["contexts"]:
            require(HEX40.fullmatch(ctx["commit"]) and HEX40.fullmatch(ctx["blob"]),
                    "invalid rule precondition hash")
            safe_path(ctx["path"])
        out.append((name, rule, digest(path.read_bytes())))
    return out

def safe_path(name):
    require(name and not name.startswith("/") and "\\" not in name
            and all(p not in ("", ".", "..", ".git") for p in name.split("/")),
            "unsafe tracked path: " + repr(name))
    return name

def safe_link(name, target):
    require(target and not target.startswith("/") and "\\" not in target,
            "unsafe symlink: " + name)
    resolved = posixpath.normpath(posixpath.join(posixpath.dirname(name), target))
    safe_path(resolved)

def entries(repo, commit):
    raw = run("git", "-C", repo, "ls-tree", "-r", "-z", commit)
    out = {}
    for line in raw.split(b"\0"):
        if not line:
            continue
        meta, name = line.split(b"\t", 1)
        mode, typ, sha = meta.decode("ascii").split()
        name = safe_path(name.decode("utf-8"))
        require(mode in ("100644", "100755", "120000", "160000") and HEX40.fullmatch(sha),
                "unsupported Git tree entry: " + name)
        out[name] = {"mode": mode, "blob": sha}
    return out

def tree_oid(manifest):
    """Reconstruct Git's tree identity, not a self-reported filesystem hash."""
    root = {}
    for name, record in manifest.items():
        parts = safe_path(name).split("/")
        d = root
        for part in parts[:-1]:
            d = d.setdefault(part, {})
            require("mode" not in d, "tree path collision")
        require(parts[-1] not in d, "duplicate tree path")
        d[parts[-1]] = record
    def encode(d):
        items = []
        for name, item in d.items():
            if "mode" in item:
                mode, sha = item["mode"], item["blob"]
            else:
                mode, sha = "40000", encode(item)
            order = name.encode() + (b"/" if mode == "40000" else b"")
            items.append((order, mode.encode() + b" " + name.encode() + b"\0" + bytes.fromhex(sha)))
        data = b"".join(x[1] for x in sorted(items))
        return hashlib.sha1(b"tree " + str(len(data)).encode() + b"\0" + data).hexdigest()
    return encode(root)

def snapshot(root):
    out = {}
    for base, dirs, files in os.walk(root, followlinks=False):
        for name in dirs[:]:
            if (Path(base)/name).is_symlink():
                dirs.remove(name)
                files.append(name)
        for name in files:
            p = Path(base)/name
            relative = safe_path(p.relative_to(root).as_posix())
            mode = p.lstat().st_mode
            if stat.S_ISLNK(mode):
                target = os.readlink(p)
                safe_link(relative, target)
                data = os.fsencode(target)
                gitmode = "120000"
            else:
                require(stat.S_ISREG(mode), "nonregular source: " + relative)
                data = p.read_bytes()
                gitmode = "100755" if mode & stat.S_IXUSR else "100644"
            out[relative] = {"mode": gitmode, "blob": blob(data)}
    return out

def unpack(repo, commit, expected, dest, scratch):
    archive = scratch / "source.tar"
    with archive.open("wb") as f:
        subprocess.run(["git","-C",str(repo),"archive","--format=tar",commit],
                       stdout=f,check=True)
    dest.mkdir()
    with tarfile.open(archive) as t:
        seen = set()
        for m in t:
            name = safe_path(m.name.rstrip("/"))
            require(name not in seen, "duplicate archive entry")
            seen.add(name)
            p = dest / name
            require(not any(a.is_symlink() for a in p.parents if a != dest.parent),
                    "archive path crosses symlink")
            if m.isdir():
                p.mkdir(parents=True, exist_ok=True)
                continue
            record = expected.get(name)
            require(record is not None, "archive contains untracked entry: " + name)
            p.parent.mkdir(parents=True, exist_ok=True)
            if m.issym():
                require(record["mode"] == "120000", "symlink mode mismatch")
                safe_link(name, m.linkname)
                p.symlink_to(m.linkname)
            else:
                require(m.isfile() and record["mode"] in ("100644","100755"),
                        "unsupported archive entry: " + name)
                with t.extractfile(m) as src, p.open("xb") as dst:
                    shutil.copyfileobj(src,dst)
                p.chmod(0o755 if record["mode"]=="100755" else 0o644)
    require(snapshot(dest) == expected, "archive differs from pinned Git tree (including export filters)")

def evidence(tree):
    checks = [
        ("3ds.build","Makefile.3ds","-DTARGET_N3DS"),
        ("citro3d","port/src/gfx3ds/gfx_citro3d.c","#include <citro3d.h>"),
        ("fast3d.api","port/src/gfx/gfx_rendering_api.h","struct GfxRenderingAPI"),
        ("fast3d.interpreter","port/src/gfx/gfx_pc.c","gfx_run_dl(Gfx* cmd)"),
        ("sdl2","port/src/gfx/gfx_sdl2.c","#include <SDL2/SDL.h>"),
        ("gles.headers","port/src/gfx/gfx_opengl.c","#include <SDL2/SDL_opengles2.h>"),
        ("gbi.f3dex2","Makefile.3ds","-DF3DEX_GBI_2"),
        ("gbi.positional-lighting","Makefile.3ds","-DF3DEX_GBI_PL"),
        ("dma.vrom","port/src/dma_shim.c","VromMapEntry"),
        ("platform.libultra-mesg","port/src/ultra_shims.c","void osCreateMesgQueue("),
        ("platform.libultra-clock","port/src/ultra_shims.c","static u64 TicksNow(void)"),
        ("audio.ndsp","port/src/audio_3ds.c","ndspWaveBuf"),
        ("touch.3ds","port/src/3ds_main.c","hidTouchRead("),
        ("save.flash","src/code/sys_flashrom.c","osFlashWriteArray("),
        ("interpolation.tags","port/include/port_interp.h","PORT_INTERP_TAG"),
        ("abi.legacy-n64-scalars","include/PR/ultratypes.h","typedef unsigned long          u32;"),
        ("abi.legacy-n64-scalars","include/ultra64/ultratypes.h","typedef unsigned long          u32;"),
        ("abi.legacy-pointer-limits","include/libc/stdint.h","#define UINTPTR_MAX"),
        ("address.mixed-segment-resolver","port/include/segmented_address.h","PortSegmentedToVirtual(uintptr_t addr)"),
        ("address.system-arena","port/src/arena_shim.c","void* SystemArena_Malloc(u32 size)"),
        ("matrix.gu-pack","port/src/libultra_mgu/mtxutil.c","void guMtxF2L("),
        ("matrix.gu-pack","src/libultra/gu/mtxutil.c","void guMtxF2L("),
        ("gbi.texrect","include/PR/gbi.h","} TexRect;"),
        ("gbi.texrect","include/ultra64/gbi.h","} TexRect;"),
    ]
    found = {}
    for key, path, token in checks:
        p = tree / path
        if p.is_file() and not p.is_symlink():
            for no,line in enumerate(p.read_text(errors="replace").splitlines(),1):
                if token in line:
                    found.setdefault(key,[]).append({"path":path,"line":no,"marker":token})
                    break
    family = ("zelda3ds" if all(k in found for k in
              ("3ds.build","fast3d.api","fast3d.interpreter","dma.vrom","gbi.texrect"))
              else "unknown")
    return {"family":family,"capabilities":found,
            "scope":"positive source markers only; presence does not prove active build path or runtime support"}

def normalize_url(s):
    return s.rstrip("/").removesuffix(".git").lower()

def import_source(game, workspace, donor=None):
    r, rh = read_recipe(game)
    rules = read_rules(r)
    workspace = workspace.absolute()
    require(not workspace.exists() and not workspace.is_symlink(), "workspace must be new")
    require(not workspace.is_relative_to(ROOT.parent), "workspace must be outside platform checkout")
    workspace.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".rgds-import-",dir=workspace.parent) as td:
        scratch=Path(td)
        if donor is None:
            repo=scratch/"git"
            subprocess.run(["git","init","--bare",str(repo)],check=True,stdout=subprocess.DEVNULL)
            subprocess.run(["git","-C",str(repo),"fetch","--depth=1",r["source"]["url"],
                            r["source"]["commit"]],check=True,stdout=subprocess.DEVNULL)
        else:
            repo=donor.resolve(strict=True)
            actual=run("git","-C",repo,"remote","get-url","origin",text=True).strip()
            require(normalize_url(actual)==normalize_url(r["source"]["url"]), "local donor remote differs from recipe")
        commit=r["source"]["commit"]
        require(run("git","-C",repo,"rev-parse",commit+"^{commit}",text=True).strip()==commit,
                "pinned commit missing")
        require(run("git","-C",repo,"rev-parse",commit+"^{tree}",text=True).strip()==r["source"]["tree"],
                "pinned Git tree mismatch")
        manifest=entries(repo,commit)
        gitlinks={n:v["blob"] for n,v in manifest.items() if v["mode"]=="160000"}
        require(not gitlinks, "submodule materialization unsupported in this first adapter: "+str(gitlinks))
        require(tree_oid(manifest)==r["source"]["tree"], "source manifest tree identity mismatch")
        stage=scratch/"publish"
        stage.mkdir()
        unpack(repo,commit,manifest,stage/"source",scratch)
        detected=evidence(stage/"source")
        lock={"schema":1,"game":game,"source":r["source"],"recipe_sha256":rh,
              "rule_sha256":{n:h for n,_,h in rules},"rule_order":[n for n,_,_ in rules],
              "engine":engine_identity(),"detected":detected,
              "dependencies":dict(r["dependencies"],gitlinks=gitlinks),"target":r["target"],
              "source_manifest":manifest}
        (stage/"lock.json").write_bytes(canonical(lock))
        stage.rename(workspace)
    return {k:v for k,v in lock.items() if k!="source_manifest"}

def checked(game, workspace):
    r,rh=read_recipe(game)
    rules=read_rules(r)
    require(workspace.is_dir() and not workspace.is_symlink(), "invalid workspace")
    source=workspace/"source"
    require(source.is_dir() and not source.is_symlink(), "missing original source")
    lock=load(workspace/"lock.json")
    require(lock["schema"]==1 and lock["game"]==game and lock["source"]==r["source"]
            and lock["recipe_sha256"]==rh and lock["rule_sha256"]=={n:h for n,_,h in rules}
            and lock["rule_order"]==[n for n,_,_ in rules] and lock["engine"]==engine_identity(),
            "recipe, rule or engine lock mismatch; import into fresh workspace")
    require(lock["target"]==r["target"] and lock["dependencies"]==dict(r["dependencies"],gitlinks={}),
            "target or dependency lock mismatch")
    manifest=snapshot(source)
    require(manifest==lock["source_manifest"] and tree_oid(manifest)==r["source"]["tree"],
            "original source changed")
    detected=evidence(source)
    require(detected==lock["detected"], "detected source contract changed")
    return r,rules,lock,source

def texrect(original, context):
    tag=context["tag"]
    before=("typedef struct"+tag+" {\n"+"".join("    unsigned long w%d;\n"%i for i in range(4))
            +"} TexRect;").encode()
    after=before.replace(b"unsigned long",b"unsigned int")
    pairs=[(before,after)]
    if context.get("layout")=="full-gbi":
        noop=(b"        void       (*callback)();\n"
              b"        const char*  str;\n"
              b"        unsigned int u32;\n"
              b"        float        f32;\n"
              b"        void*        addr;\n"
              b"    } value;\n} Gnoop;")
        fixed=(b"        unsigned int callback;\n"
               b"        unsigned int str;\n"
               b"        unsigned int u32;\n"
               b"        float        f32;\n"
               b"        unsigned int addr;\n"
               b"    } value;\n} Gnoop;")
        pairs.extend([(noop,fixed),
            (b"        unsigned long color;\n        struct {",b"        unsigned int color;\n        struct {"),
            (b"typedef long int Mtx_t[4][4];",b"typedef signed int Mtx_t[4][4];")])
    pairs.extend((e["before"].encode(),e["after"].encode()) for e in context.get("edits",[]))
    pre=b"Textured rectangles are 128 bits not 64 bits"
    if original.count(pre)==1 and blob(original)==context["blob"]:
        converted=original
        for a,b in pairs:
            require(converted.count(a)==1,"exact GBI field context missing or ambiguous")
            converted=converted.replace(a,b,1)
        return "applicable",converted,after
    restored=original
    for a,b in reversed(pairs):
        require(restored.count(b)==1,"GBI field shape or exact header blob differs")
        restored=restored.replace(b,a,1)
    if blob(restored)==context["blob"]:
        return "already-adapted",original,after
    raise ValueError("GBI field shape, context or exact header blob differs")

def contextual(original, context):
    """Exact, reversible data-driven edits. Never widen/narrow unrelated casts."""
    pairs=[(e["before"].encode(),e["after"].encode()) for e in context["edits"]]
    require(pairs and all(a and b and a!=b for a,b in pairs),"invalid contextual edits")
    def rewrite(data, edits):
        for a,b in edits:
            require(data.count(a)==1,"contextual edit missing or ambiguous")
            data=data.replace(a,b,1)
        return data
    if blob(original)==context["blob"]:
        return "applicable",rewrite(original,pairs),None
    restored=rewrite(original,[(b,a) for a,b in reversed(pairs)])
    require(blob(restored)==context["blob"],"contextual edit does not match pinned blob")
    return "already-adapted",original,None

def plan(r,rules,lock,source):
    changes={}
    rows=[]
    for name,rule,rh in rules:
        row={"rule":name,"rule_sha256":rh,"test_contract":rule["test"],"tests":"NOT RUN"}
        try:
            require(all(k in lock["detected"]["capabilities"] for k in rule["requires"]),
                    "required capability missing")
            require(name in ("gbi.texrect-wire32@1","gbi.packet-layout@2","abi.n64-scalars@1","matrix.gu-fixed16@3","matrix.renderer-decode@2","matrix.game-pack@2","matrix.skin-pack@1","matrix.mm-fast-pack@1","abi.host-stdint@1","address.segmented-native@2","address.gbi-dynamic@1","address.renderer-consumer@1","address.low-arena@2","address.root-header@1","address.physical-bridge@1","address.physical-shim@1","address.s2dex-wire@1","address.gbi-static@2","address.s2dex-room@1","dma.vrom-bounds@1","abi.host-libc-copy@1","dma.request-abi@1","dma.vrom-map-count@1","overlay.native-statics@1","overlay.native-load-abi@1","overlay.actor-profile@1","overlay.effect-profile@1","overlay.kaleido-reset@1","wire.yaz0-bounded@1","platform.cooperative-mesg@1","platform.monotonic-clock@1","platform.cooperative-timers@1","platform.native-sleep@1","platform.mm-sleep-header@1","platform.mm-sleep-stubs@1","platform.typed-scheduler@1","platform.pi-ai-boundary@1","platform.ai-native-submit@1","platform.thread-boundary@1","platform.flashrom-boundary@1","abi.oot-hosted-constants@1","address.oot-icon-vrom@1","address.mm-segment-storage@1","assets.mm-message-types@1","assets.mm-message-consumer@1","abi.mm-hosted-math@1","abi.oot-channel-identity@1","assets.mm-subs-types@1","abi.mm-fixed-point@1","abi.mm-actor-dlftbls-print@1","address.mm-prerender-bg@1","address.mm-visfbuf-bg@1","address.mm-scene-object-bounds@1","abi.oot-maxfloat@1","address.oot-main-buffers@1","abi.oot-game-null-init@1","abi.oot-camera-sfx@1","overlay.oot-skelanime-native@1","abi.oot-ultra-shims-mesg@1","abi.oot-audio-reloc-start@1","abi.mm-audio-thread-mgr@1","abi.mm-fault-lp64@1","abi.mm-audio-abi@1","abi.mm-audiothread-cmd@1","abi.mm-functions-audiocmd@1","abi.mm-audio-thread@1","abi.mm-audio-microcode@1","abi.mm-audio-seqtable@1","abi.mm-audio-heap@1","abi.mm-audio-load@1","abi.mm-audio-playback@1","abi.oot-fault-n64-lp64@1","overlay.oot-dlf-lp64@1","abi.oot-sram-lp64@1","abi.oot-osmalloc-lp64@1","abi.oot-audio-abi@1","abi.oot-audio-microcode@1","abi.oot-audio-table-entry@1","abi.oot-audio-seqtable@1","abi.oot-audio-heap@1","abi.oot-audio-load@1","abi.oot-audio-playback@1","abi.oot-audio-thread@1","abi.mm-audio-seqplayer-filter@1","abi.mm-audio-synthesis@1","abi.mm-audio-sequence@1","abi.oot-audio-synthesis@1"),"unimplemented rule")
            completed={x["rule"] for x in rows if x["status"] in ("applicable","already-adapted")}
            require(all(n in completed for n in rule.get("depends_on",[])),"rule dependency missing or blocked")
            choices=[c for c in rule["contexts"] if c["commit"]==r["source"]["commit"]]
            require(len(choices)==1,"donor revision not supported by rule")
            ctx=choices[0]
            path=ctx["path"]
            row["path"]=path
            original=(source/path).read_bytes()
            current=original
            active_context=ctx
            if "after_rule" in ctx:
                predecessor=ctx["after_rule"]
                require(predecessor in rule.get("depends_on",[]),"composition prerequisite not declared")
                prior=[x for x in rows if x.get("path")==path and x["status"] in ("applicable","already-adapted")]
                require(path in changes and prior and prior[-1]["rule"]==predecessor,
                        "composition requires exact prior rule for this path")
                require(blob(original)==ctx["blob"],"composition original blob differs")
                current=changes[path][1]
                require(blob(current)==prior[-1]["after_blob"],"composition intermediate blob differs")
                active_context=dict(ctx,blob=blob(current))
                row["after_rule"]=predecessor
                row["original_blob"]=blob(original)
            else:
                require(path not in changes,"conflicting rule target")
            status,after,typedef=(contextual(current,active_context) if name in ("abi.n64-scalars@1","matrix.gu-fixed16@3","matrix.renderer-decode@2","matrix.game-pack@2","matrix.skin-pack@1","matrix.mm-fast-pack@1","abi.host-stdint@1","address.segmented-native@2","address.gbi-dynamic@1","address.renderer-consumer@1","address.low-arena@2","address.root-header@1","address.physical-bridge@1","address.physical-shim@1","address.s2dex-wire@1","address.gbi-static@2","address.s2dex-room@1","dma.vrom-bounds@1","abi.host-libc-copy@1","dma.request-abi@1","dma.vrom-map-count@1","overlay.native-statics@1","overlay.native-load-abi@1","overlay.actor-profile@1","overlay.effect-profile@1","overlay.kaleido-reset@1","wire.yaz0-bounded@1","platform.cooperative-mesg@1","platform.monotonic-clock@1","platform.cooperative-timers@1","platform.native-sleep@1","platform.mm-sleep-header@1","platform.mm-sleep-stubs@1","platform.typed-scheduler@1","platform.pi-ai-boundary@1","platform.ai-native-submit@1","platform.thread-boundary@1","platform.flashrom-boundary@1","abi.oot-hosted-constants@1","address.oot-icon-vrom@1","address.mm-segment-storage@1","assets.mm-message-types@1","assets.mm-message-consumer@1","abi.mm-hosted-math@1","abi.oot-channel-identity@1","assets.mm-subs-types@1","abi.mm-fixed-point@1","abi.mm-actor-dlftbls-print@1","address.mm-prerender-bg@1","address.mm-visfbuf-bg@1","address.mm-scene-object-bounds@1","abi.oot-maxfloat@1","address.oot-main-buffers@1","abi.oot-game-null-init@1","abi.oot-camera-sfx@1","overlay.oot-skelanime-native@1","abi.oot-ultra-shims-mesg@1","abi.oot-audio-reloc-start@1","abi.mm-audio-thread-mgr@1","abi.mm-fault-lp64@1","abi.mm-audio-abi@1","abi.mm-audiothread-cmd@1","abi.mm-functions-audiocmd@1","abi.mm-audio-thread@1","abi.mm-audio-microcode@1","abi.mm-audio-seqtable@1","abi.mm-audio-heap@1","abi.mm-audio-load@1","abi.mm-audio-playback@1","abi.oot-fault-n64-lp64@1","overlay.oot-dlf-lp64@1","abi.oot-sram-lp64@1","abi.oot-osmalloc-lp64@1","abi.oot-audio-abi@1","abi.oot-audio-microcode@1","abi.oot-audio-table-entry@1","abi.oot-audio-seqtable@1","abi.oot-audio-heap@1","abi.oot-audio-load@1","abi.oot-audio-playback@1","abi.oot-audio-thread@1","abi.mm-audio-seqplayer-filter@1","abi.mm-audio-synthesis@1","abi.mm-audio-sequence@1","abi.oot-audio-synthesis@1")
                                  else texrect(current,active_context))
            row.update(status=status,before_blob=blob(current),after_blob=blob(after),
                       test_profile=ctx.get("layout","texrect-only"))
            for field in ("headers","gu_path","type_header","static_matrix","gbi_header","convert_header","return_type","segment_constants_blob","map_entry_count","overlay_table_blob","overlay_count","overlay_key"):
                if field in ctx:
                    row[field]=ctx[field]
            if path in changes:
                typedef=changes[path][2]
            changes[path]=(original,after,typedef)
        except (ValueError,OSError) as exc:
            row.update(status="blocked",reason=str(exc))
        rows.append(row)
    report={"schema":1,"game":r["game"],"source":r["source"],"recipe_sha256":lock["recipe_sha256"],
            "engine":lock["engine"],"rule_order":lock["rule_order"],
            "detected":lock["detected"],"target":r["target"],"dependencies":lock["dependencies"],
            "family_status":"matched" if lock["detected"]["family"]==r["family_hint"] else "blocked",
            "rules":rows,"manual":r["manual"],"full_game_link":False,"release_allowed":False}
    report["conversion_status"]=("blocked" if report["family_status"]=="blocked"
                                 or any(x["status"]=="blocked" for x in rows) else
                                 "ready" if rows else "no-rules")
    return report,changes

def fixture(typedef):
    return (b"#include <stddef.h>\n#include <stdint.h>\n"+typedef+b"\n"+
        b'_Static_assert(sizeof(unsigned int)==4,"word");\n'
        b'_Static_assert(sizeof(TexRect)==16,"wire width");\n'
        b'_Static_assert(offsetof(TexRect,w0)==0 && offsetof(TexRect,w1)==4 && offsetof(TexRect,w2)==8 && offsetof(TexRect,w3)==12,"wire offsets");\n'
        b'_Static_assert(sizeof(uintptr_t)==8,"LP64 probe");\n'
        b'int main(void) { TexRect a={0x12345678u,0x89abcdefu,0u,0xffffffffu};\n'
        b'uintptr_t native=UINT64_C(0x123456789a); const unsigned char *p=(const unsigned char*)&a;\n'
        b'return !(a.w0==0x12345678u && a.w1==0x89abcdefu && a.w3==0xffffffffu && p[0]==0x78 && p[4]==0xef && native==UINT64_C(0x123456789a)); }\n')

def full_fixture(header, static_matrix=False):
    # Use the real public donor header, not a reconstructed typedef. The PR
    # header expects its own types first; do not import its legacy size_t.
    types=header.replace("gbi.h","ultratypes.h")
    static_decl = ""
    static_check = ""
    if static_matrix:
        static_decl = r"""
static Mtx rgds_static_matrix = gdSPDefMtx(
    -1.25f, 0.25f, 8.0f, -12.5f,
     2.5f, -0.5f, 9.0f, 13.25f,
     3.0f, 6.0f, -10.25f, -14.75f,
    -4.0f, 7.0f, 11.0f, 1.0f
);
static int rgds_check_static_matrix(void) {
    const uint32_t expected[16] = {
        0xfffe0002u,0x0003fffcu,0x0000ffffu,0x00060007u,
        0x00080009u,0xfff5000bu,0xfff3000du,0xfff10001u,
        0xc0008000u,0x00000000u,0x40008000u,0x00000000u,
        0x00000000u,0xc0000000u,0x80004000u,0x40000000u
    };
    volatile float negative = -1.25f;
    Mtx dynamic = gdSPDefMtx(
        negative, 0.25f, 8.0f, -12.5f,
        2.5f, -0.5f, 9.0f, 13.25f,
        3.0f, 6.0f, -10.25f, -14.75f,
        -4.0f, 7.0f, 11.0f, 1.0f
    );
    uint32_t actual[16], dyn[16];
    memcpy(actual,&rgds_static_matrix,sizeof actual);
    memcpy(dyn,&dynamic,sizeof dyn);
    return memcmp(actual,expected,sizeof expected)==0 && memcmp(dyn,expected,sizeof expected)==0;
}
"""
        static_check = "  if(!rgds_check_static_matrix()) return 2;\n"
    return ("#include <stddef.h>\n#include <stdint.h>\n#include <string.h>\n"
            "#define _LANGUAGE_C 1\n#ifndef _SIZE_T\n#define _SIZE_T\n#endif\n#define F3DEX_GBI_2 1\n"
            + ("#define F3DEX_GBI_PL 1\n" if header.startswith("include/PR/") else "")
            + "#define GBI_DOWHILE 1\n#include \""+types+"\"\n#include \""+header+"\"\n"
            + '_Static_assert(sizeof(Gfx)==8,"Gfx packet stride");\n'
            '_Static_assert(sizeof(Gnoop)==8 && offsetof(Gnoop,value)==4,"Gnoop wire operand");\n'
            '_Static_assert(sizeof(Gsetcolor)==8 && offsetof(Gsetcolor,color)==4,"RGBA wire word");\n'
            '_Static_assert(sizeof(TexRect)==16 && offsetof(TexRect,w3)==12,"TexRect width");\n'
            '_Static_assert(sizeof(Mtx)==64 && sizeof(Mtx_t)==64,"packed matrix width");\n'
            '_Static_assert(sizeof(uintptr_t)==8,"native pointer width");\n'
            + static_decl + 'int main(void) {\n' + static_check +
            '  Gfx commands[2]; Gfx* cmd=commands; TexRect rect={1u,2u,3u,4u};\n'
            '  gDPPipeSync(cmd++); gSPEndDisplayList(cmd++);\n'
            '  Gnoop noop={0}; noop.value.addr=0x89abcdefu;\n'
            '  Mtx m={0}; m.m[0][0]=0x00010002;\n'
            '  uintptr_t host=UINT64_C(0x123456789a);\n'
            '  return !(cmd==commands+2 && (unsigned char*)cmd-(unsigned char*)commands==16 &&\n'
            '      commands[0].words.w0==((uint32_t)G_RDPPIPESYNC<<24) && commands[0].words.w1==0 &&\n'
            '      commands[1].words.w0==((uint32_t)G_ENDDL<<24) && commands[1].words.w1==0 &&\n'
            '      noop.value.addr==0x89abcdefu && rect.w3==4u && m.m[0][0]==0x00010002 &&\n'
            '      host==UINT64_C(0x123456789a));\n}\n').encode()

def scalar_fixture(header):
    hosted = ("#include <stddef.h>\n#include <stdint.h>\n#include <limits.h>\n"
              "#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n")
    return ("#define _LANGUAGE_C 1\n#ifdef RGDS_PROBE_LIBC_FIRST\n"+hosted+
            "#endif\n#include \""+header+"\"\n"+hosted+
            "_Static_assert(CHAR_BIT==8,\"eight-bit byte\");\n"
            "_Static_assert(sizeof(s32)==4 && sizeof(u32)==4,\"N64 scalar width\");\n"
            "_Static_assert(sizeof(vs32)==4 && sizeof(vu32)==4,\"volatile scalar width\");\n"
            "_Static_assert(sizeof(s8)==1 && sizeof(u8)==1 && sizeof(s16)==2 && sizeof(u16)==2 && sizeof(s64)==8 && sizeof(u64)==8,\"other scalar widths\");\n"
            "_Static_assert(sizeof(vs8)==1 && sizeof(vu8)==1 && sizeof(vs16)==2 && sizeof(vu16)==2 && sizeof(vs64)==8 && sizeof(vu64)==8,\"other volatile widths\");\n"
            "_Static_assert((s8)-1<0 && (s16)-1<0 && (s32)-1<0 && (s64)-1<0,\"signed aliases\");\n"
            "_Static_assert((u8)-1>0 && (u16)-1>0 && (u32)-1>0 && (u64)-1>0,\"unsigned aliases\");\n"
            "_Static_assert(sizeof(f32)==4 && sizeof(f64)==8,\"float widths\");\n"
            "_Static_assert(sizeof(size_t)==8 && sizeof(uintptr_t)==8 && sizeof(void*)==8,\"host LP64\");\n"
            "int main(void){\n"
            "    volatile u32 word=(u32)UINT32_MAX; word++;\n"
            "    volatile s32 signed_word=(s32)INT32_MIN; signed_word++;\n"
            "    uintptr_t high=UINT64_C(0x123456789a); size_t big=(size_t)UINT64_C(0x100000001);\n"
            "    u32 *p=malloc(sizeof(*p)); if(!p)return 1;\n"
            "    u32 input=UINT32_C(0x89abcdef); memcpy(p,&input,sizeof(input));\n"
            "    uintptr_t native=(uintptr_t)p; u32 *roundtrip=(u32*)native;\n"
            "    char label[32]; int n=snprintf(label,sizeof(label),\"%zu\",big);\n"
            "    int ok=(word==0 && signed_word==INT32_MIN+1 && high==UINT64_C(0x123456789a) &&\n"
            "            big==UINT64_C(0x100000001) && roundtrip==p && *roundtrip==input &&\n"
            "            n==10 && strcmp(label,\"4294967297\")==0);\n"
            "    free(p); return !ok;\n"
            "}\n").encode()

def matrix_fixture(path, headers):
    return (("#include <stddef.h>\n#include <stdint.h>\n#include <string.h>\n"
             "#define _LANGUAGE_C 1\n#define F3DEX_GBI_2 1\n#define GBI_DOWHILE 1\n")
            + ("#define F3DEX_GBI_PL 1\n" if headers=="PR" else "")
            + "#include \""+path+"\"\n"
            + r'''
_Static_assert(sizeof(Mtx)==64 && _Alignof(Mtx)>=8,"N64 matrix ABI");
_Static_assert(sizeof(s32)==4 && sizeof(u32)==4,"N64 scalar ABI");

int main(void) {
    const int32_t values[4][4] = {
        {INT32_MIN, -65537, -65536, -32768},
        {-1, 0, 1, 32768},
        {65535, 65536, 98304, -98304},
        {0x7fff8000, -0x123400, 0x123400, 0x10000}
    };
    /* Integer halves then fractional halves, two elements per native word. */
    const uint32_t golden[16] = {
        0x8000fffeu,0xffffffffu,0xffff0000u,0x00000000u,
        0x00000001u,0x0001fffeu,0x7fffffedu,0x00120001u,
        0x0000ffffu,0x00008000u,0xffff0000u,0x00018000u,
        0xffff0000u,0x80008000u,0x8000cc00u,0x34000000u
    };
    struct { uint64_t before; Mtx matrix; uint64_t after; } guarded;
    guarded.before=UINT64_C(0x0123456789abcdef);
    guarded.after=UINT64_C(0xfedcba9876543210);
    float input[4][4], output[4][4];
    for(int i=0;i<4;i++)
        for(int j=0;j<4;j++)
            input[i][j]=(float)values[i][j]/65536.0f;
    guMtxF2L(input,&guarded.matrix);
    uint32_t packed[16];
    memcpy(packed,&guarded.matrix,sizeof packed);
    if(memcmp(packed,golden,sizeof golden)!=0)return 1;
    if(guarded.before!=UINT64_C(0x0123456789abcdef) ||
       guarded.after!=UINT64_C(0xfedcba9876543210))return 2;
    guMtxL2F(output,&guarded.matrix);
    for(int i=0;i<4;i++)
        for(int j=0;j<4;j++)
            if(output[i][j]!=input[i][j])return 3;
    guMtxIdent(&guarded.matrix);
    guMtxL2F(output,&guarded.matrix);
    for(int i=0;i<4;i++)
        for(int j=0;j<4;j++)
            if(output[i][j]!=(i==j ? 1.0f : 0.0f))return 4;
    return guarded.before!=UINT64_C(0x0123456789abcdef) ||
           guarded.after!=UINT64_C(0xfedcba9876543210);
}
''').encode()

def matrix_rule_test(scratch, tree, source, row):
    p=scratch/"matrix-fixture.c"
    text=matrix_fixture(row["path"],row["headers"])
    p.write_bytes(text)
    flags=["-std=gnu11","-Wall","-Wextra","-Werror","-Wno-missing-braces",
           "-O1","-fsanitize=undefined","-fno-sanitize-recover=undefined",
           "-I",str(tree),"-I",str(tree/"include")]
    exe=scratch/"matrix-fixture"
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    # Use the original arithmetic with only its umbrella include narrowed to
    # the same real converted scalar/GBI/gu headers. Negative is a runtime UB
    # failure, not a missing header or the P1.1 type-width bug.
    old=(source/row["path"]).read_bytes()
    include=b'#include "ultra64.h"'
    require(old.count(include)==1,"matrix negative include context differs")
    prefix=("#include <stddef.h>\n"+
            "".join('#include "%s/%s.h"\n'%(row["headers"],h)
                    for h in ("ultratypes","gu","gbi"))).encode()
    negative=scratch/"matrix-original.c"
    negative.write_bytes(old.replace(include,prefix,1))
    p.write_bytes(matrix_fixture(str(negative),row["headers"]))
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    bad=subprocess.run([str(exe)],capture_output=True,text=True)
    require(bad.returncode!=0 and "left shift of negative value" in bad.stderr,
            "original matrix pack must fail signed-shift UBSan control: "+bad.stderr)
    return {"host_lp64":"PASS","negative_original":"PASS","ubsan":"PASS",
            "scope":"actual gu pack/unpack, golden words, alignment, canaries, identity and roundtrip"},text

def exact_region(data, start, end):
    """Extract a reviewed region of the real source for a standalone probe."""
    require(data.count(start)==1,"fixture source start missing or ambiguous")
    i=data.index(start)
    j=data.index(end,i)+len(end)
    return data[i:j]

def renderer_matrix_fixture(tree,row):
    g=(tree/row["path"]).read_text()
    helper=exact_region(g,"static void rgds_decode_fixed_matrix(","\n}")
    # Include real producer source and real extracted renderer helper, not a mock.
    return ("#include <stdint.h>\n#include <stddef.h>\n#include <string.h>\n"
            "#define _LANGUAGE_C 1\n#define F3DEX_GBI_2 1\n#define GBI_DOWHILE 1\n"
            + ("#define F3DEX_GBI_PL 1\n" if row["headers"]=="PR" else "")
            + "#include \""+row["gu_path"]+"\"\n"+helper+"\n"+
            r'''
int main(void) {
    float in[4][4]={{-32768.0f,-1.25f,2.5f,0.0f},{0.5f,-0.5f,16.0f,-7.0f},
                   {0.0000152587890625f,-0.0000152587890625f,32767.5f,1.0f},
                   {-13.25f,14.5f,-15.75f,1.0f}};
    Mtx m;
    float decoded[4][4];
    unsigned char bytes[sizeof(Mtx)+2];
    guMtxF2L(in,&m);
    rgds_decode_fixed_matrix(decoded,&m);
    if(memcmp(decoded,in,sizeof in))return 1;
    bytes[0]=0x3a; bytes[sizeof bytes-1]=0x7c;
    memcpy(bytes+1,&m,sizeof m);
    rgds_decode_fixed_matrix(decoded,bytes+1);
    if(memcmp(decoded,in,sizeof in))return 2;
    return bytes[0]!=0x3a || bytes[sizeof bytes-1]!=0x7c ||
           memcmp(bytes+1,&m,sizeof m)!=0;
}
''').encode()

def game_matrix_fixture(tree, row, negative_tree=None):
    actual=(tree/row["path"]).read_text()
    original=(negative_tree/row["path"]).read_text() if negative_tree else actual
    if row["headers"]=="PR":
        type_text=exact_region((tree/row["type_header"]).read_text(),
                               "typedef float MtxF_t[4][4];","} MtxF;")
    else:
        type_text="" # actual OoT ultratypes.h declares MtxF already
    main_functions=[exact_region(original,"Mtx* Matrix_MtxFToMtx(","\n}"),
                    exact_region(original,"void Matrix_MtxToMtxF(","\n}")]
    special=""
    special_checks=""
    if row["headers"]=="ultra64" and not negative_tree:
        functions=["void Matrix_SetTranslateUniformScaleMtxF(",
                   "void Matrix_SetTranslateUniformScaleMtx(",
                   "void Matrix_SetTranslateUniformScaleMtx2(",
                   "void Matrix_SetTranslateScaleMtx1(",
                   "void Matrix_SetTranslateScaleMtx2("]
        special="\n".join(exact_region(actual,n,"\n}") for n in functions)
        special_checks=r'''
    float uniform[4][4]={{-1.5f,0,0,0},{0,-1.5f,0,0},{0,0,-1.5f,0},{-2.25f,3.5f,-4.75f,1}};
    guMtxF2L(uniform,&expected);
    Matrix_SetTranslateUniformScaleMtx(&actual,-1.5f,-2.25f,3.5f,-4.75f);
    if(memcmp(&expected,&actual,sizeof expected))return 3;
    Matrix_SetTranslateUniformScaleMtx2(&actual,-1.5f,-2.25f,3.5f,-4.75f);
    if(memcmp(&expected,&actual,sizeof expected))return 4;
    float scale[4][4]={{-1.5f,0,0,0},{0,0.5f,0,0},{0,0,2.25f,0},{-2.25f,3.5f,-4.75f,1}};
    guMtxF2L(scale,&expected);
    Matrix_SetTranslateScaleMtx1(&actual,-1.5f,0.5f,2.25f,-2.25f,3.5f,-4.75f);
    if(memcmp(&expected,&actual,sizeof expected))return 5;
    Matrix_SetTranslateScaleMtx2(&actual,-1.5f,0.5f,2.25f,-2.25f,3.5f,-4.75f);
    if(memcmp(&expected,&actual,sizeof expected))return 6;
'''
    # OoT's original primary functions contain a preprocessor branch. Extract
    # through the final brace (the guarded branch has no own function brace).
    helper=exact_region((tree/"port/src/gfx/gfx_pc.c").read_text(),
                        "static void rgds_decode_fixed_matrix(","\n}")
    return ("#include <stdint.h>\n#include <stddef.h>\n#include <string.h>\n"
            "#define _LANGUAGE_C 1\n#define F3DEX_GBI_2 1\n#define GBI_DOWHILE 1\n"
            + ("#define F3DEX_GBI_PL 1\n" if row["headers"]=="PR" else "")
            + "#include \""+row["gu_path"]+"\"\n"+type_text+"\n"+
            "\n".join(main_functions)+"\n"+special+"\n"+helper+"\n"+
            r'''
int main(void) {
    MtxF input, back;
    float values[4][4]={{-1.25f,2.5f,3.0f,-4.0f},{0.25f,-0.5f,6.0f,7.0f},
                        {8.0f,9.0f,-10.25f,11.0f},{-12.5f,13.25f,-14.75f,1.0f}};
    Mtx actual, expected;
    float decoded[4][4];
    memcpy(input.mf,values,sizeof values);
    guMtxF2L(input.mf,&expected);
    if(Matrix_MtxFToMtx(&input,&actual)!=&actual ||
       memcmp(&expected,&actual,sizeof actual))return 1;
    Matrix_MtxToMtxF(&actual,&back);
    rgds_decode_fixed_matrix(decoded,&actual);
    if(memcmp(back.mf,values,sizeof values)||memcmp(decoded,values,sizeof values))return 2;
''' +special_checks+"    return 0;\n}\n").encode()

def pipeline_matrix_test(scratch,tree,source,row):
    decoder=row["test_profile"]=="matrix-decode"
    text=renderer_matrix_fixture(tree,row) if decoder else game_matrix_fixture(tree,row)
    p=scratch/"pipeline-matrix.c"
    exe=scratch/"pipeline-matrix"
    flags=["-std=gnu11","-Wall","-Wextra","-Werror","-Wno-missing-braces",
           "-O1","-fsanitize=undefined","-fno-sanitize-recover=undefined",
           "-I",str(tree),"-I",str(tree/"include")]
    p.write_bytes(text)
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    if decoder:
        old=(source/row["path"]).read_text()
        start=old.index("static void gfx_sp_matrix(")
        i=old.index("#ifndef GBI_FLOATS",start)
        j=old.index("#else",i)
        # The original reader is executed on the same aligned negative data.
        block=old[i+len("#ifndef GBI_FLOATS"):j]
        original="static void rgds_decode_fixed_matrix(float matrix[4][4], const void *addr) {"+block+"\n}"
        helper=exact_region((tree/row["path"]).read_text(),
                            "static void rgds_decode_fixed_matrix(","\n}")
        require(text.count(helper.encode())==1,"decoder fixture helper mismatch")
        p.write_bytes(text.replace(helper.encode(),original.encode(),1))
    else:
        p.write_bytes(game_matrix_fixture(tree,row,negative_tree=source))
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    bad=subprocess.run([str(exe)],capture_output=True,text=True)
    if decoder:
        require(bad.returncode!=0 and "left shift of negative value" in bad.stderr,
                "original decoder did not trip signed-shift control: "+bad.stderr)
    else:
        require(bad.returncode==1 or "runtime error:" in bad.stderr,
                "original game writer did not fail canonical pack comparison")
    return {"host_lp64":"PASS","negative_original":"PASS","ubsan":"PASS",
            "scope":"real extracted renderer decoder with actual gu producer, aligned/unaligned" if decoder else
            "real extracted Matrix_* writer/reader and specialized builders with canonical gu/renderer"},text

def extra_matrix_fixture(tree,row,negative_tree=None):
    data=((negative_tree or tree)/row["path"]).read_text()
    skin=row["test_profile"]=="matrix-skin"
    helper=exact_region((tree/"port/src/gfx/gfx_pc.c").read_text(),
                        "static void rgds_decode_fixed_matrix(","\n}")
    intro=("#include <stdint.h>\n#include <stddef.h>\n#include <string.h>\n"
           "#define _LANGUAGE_C 1\n#define F3DEX_GBI_2 1\n#define GBI_DOWHILE 1\n"
           + ("#define F3DEX_GBI_PL 1\n" if row["headers"]=="PR" else "")
           + "#include \""+row["gu_path"]+"\"\n"+helper+"\n")
    if skin:
        if row["headers"]=="PR":
            intro+=exact_region((tree/row["type_header"]).read_text(),
                               "typedef float MtxF_t[4][4];","} MtxF;")+"\n"
        intro+=exact_region(data,"void SkinMatrix_MtxFToMtx(","\n}")+"\n"
        body=r'''
int main(void) {
    MtxF input;
    float values[4][4]={{-1.25f,2.5f,3,-4},{0.25f,-0.5f,6,7},
                        {8,9,-10.25f,11},{-12.5f,13.25f,-14.75f,1}};
    float decoded[4][4]; Mtx expected,actual;
    memcpy(input.mf,values,sizeof values);
    guMtxF2L(input.mf,&expected);
    SkinMatrix_MtxFToMtx(&input,&actual);
    if(memcmp(&expected,&actual,sizeof actual))return 1;
    rgds_decode_fixed_matrix(decoded,&actual);
    return memcmp(decoded,values,sizeof values)!=0;
}
'''
    else:
        funcs=["void Mtx_SetTranslateScaleMtx("]
        if not negative_tree:
            funcs+=["void Mtx_SetRotationMtx(","void Mtx_SetTranslationRotationScaleMtx("]
            intro+=r'''
/* Controlled trig outputs; isolate packing from the donor's trig tables. */
static f32 Math_SinS(s32 angle) { return angle==0 ? 0.0f : 1.0f; }
static f32 Math_CosS(s32 angle) { return angle==0 ? 1.0f : 0.0f; }
'''
        intro+="\n".join(exact_region(data,n,"\n}") for n in funcs)+"\n"
        body=r'''
int main(void) {
    Mtx expected, actual; float decoded[4][4];
    float scale[4][4]={{-1.5f,0,0,0},{0,0.5f,0,0},{0,0,2.25f,0},{-2.25f,3.5f,-4.75f,1}};
    guMtxF2L(scale,&expected);
    Mtx_SetTranslateScaleMtx(&actual,-1.5f,0.5f,2.25f,-2.25f,3.5f,-4.75f);
    if(memcmp(&expected,&actual,sizeof actual))return 1;
    rgds_decode_fixed_matrix(decoded,&actual);
    if(memcmp(decoded,scale,sizeof scale))return 2;
'''
        if not negative_tree:
            body+=r'''
    float rotate[4][4]={{0,0,1,0},{0,1,0,0},{-1,0,0,0},{0,0,0,1}};
    guMtxF2L(rotate,&expected);
    Mtx_SetRotationMtx(&actual,16384,0,1,0);
    if(memcmp(&expected,&actual,sizeof actual))return 3;
    float combined[4][4]={{0,0,-1.5f,0},{0,0.5f,0,0},{-2.25f,0,0,0},{-2.25f,3.5f,-4.75f,1}};
    guMtxF2L(combined,&expected);
    Mtx_SetTranslationRotationScaleMtx(&actual,-1.5f,0.5f,2.25f,16384,0,1,0,-2.25f,3.5f,-4.75f);
    if(memcmp(&expected,&actual,sizeof actual))return 4;
    Mtx_SetTranslationRotationScaleMtx(&actual,-1.5f,0.5f,2.25f,0,0,1,0,-2.25f,3.5f,-4.75f);
    guMtxF2L(scale,&expected);
    if(memcmp(&expected,&actual,sizeof actual))return 5;
'''
        body+="    return 0;\n}\n"
    return (intro+body).encode()

def extra_matrix_test(scratch,tree,source,row):
    text=extra_matrix_fixture(tree,row)
    p=scratch/"matrix-extra.c"; exe=scratch/"matrix-extra"
    flags=["-std=gnu11","-Wall","-Wextra","-Werror","-Wno-missing-braces",
           "-O1","-fsanitize=undefined","-fno-sanitize-recover=undefined",
           "-I",str(tree),"-I",str(tree/"include")]
    p.write_bytes(text)
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    p.write_bytes(extra_matrix_fixture(tree,row,negative_tree=source))
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    bad=subprocess.run([str(exe)],capture_output=True,text=True)
    require(bad.returncode==1 or "runtime error:" in bad.stderr,
            "original extra matrix producer did not fail canonical packing")
    return {"host_lp64":"PASS","negative_original":"PASS","ubsan":"PASS",
            "scope":"actual skin or MM fast writer with canonical gu packing and controlled trig inputs"},text

def address_fixture(row):
    if row["test_profile"]=="host-stdint":
        return r'''
#ifdef RGDS_SHADOW_STDINT
#include <stdint.h>
#else
#include "include/libc/stdint.h"
#endif
_Static_assert(sizeof(uintptr_t)==8 && sizeof(intptr_t)==8,"host pointer width");
_Static_assert(UINTPTR_MAX==UINT64_MAX && INTPTR_MAX==INT64_MAX && INTPTR_MIN==INT64_MIN,"host pointer limits");
_Static_assert(sizeof(uint32_t)==4,"wire width");
int main(void) {
    uintptr_t wide=UINT64_C(0x123456789a);
    return !(wide>UINT32_MAX && (uint32_t)wide==UINT32_C(0x3456789a));
}
'''.encode()
    return r'''
#define PORT_RGDS_NATIVE 1
#include "port/include/segmented_address.h"
#include <stdlib.h>
#include <string.h>
uintptr_t gSegments[16];
static int calls;
static uintptr_t next_addr(void) { calls++; return 0x01000004u; }
_Static_assert(sizeof(uintptr_t)==8 && sizeof(uint32_t)==4,"LP64 and guest word");
int main(int argc,char **argv) {
    if(argc>1) {
        if(strcmp(argv[1],"wide")==0)
            return PortSegmentedToVirtual(UINT64_C(0x123456789a))!=0;
        return PortSegmentedToVirtual(0x02000004u)!=0;
    }
    uint32_t word=0xfeedfaceu;
    uintptr_t out=UINT64_C(0x1122334455667788);
    const uintptr_t sentinel=out;
    if(PortNativeAddressTryEncode(UINT64_C(0x123456789a),&word)||word!=0xfeedfaceu)return 1;
    if(PortNativeAddressTryEncode(0x08000004u,&word)||word!=0xfeedfaceu)return 2;
    if(PortNativeAddressTryEncode(0x80000000u,&word)||word!=0xfeedfaceu)return 3;
    if(!PortNativeAddressTryEncode(0x7fffffffu,&word)||word!=0x7fffffffu)return 4;
    if(!PortNativeAddressTryEncode(0,&word)||word!=0)return 5;
    if(PortResolveGuestSegment(0x02000004u,&out)||out!=sentinel)return 6;
    if(PortResolveAddressWord(0x80000004u,&out)||out!=sentinel)return 7;
    if(PortResolveAddressWord(0xa0000004u,&out)||out!=sentinel)return 8;
    gSegments[0]=0x10000000u; gSegments[1]=0x20000000u; gSegments[15]=0x7f000000u;
    if(!PortResolveGuestSegment(0x00000001u,&out)||out!=0x10000001u)return 9;
    if(!PortResolveGuestSegment(0x0fffffffu,&out)||out!=0x7fffffffu)return 10;
    if(!PortResolveAddressWord(0,&out)||out!=0)return 11;
    if(!PortResolveAddressWord(0x30000004u,&out)||out!=0x30000004u)return 12;
    gSegments[2]=0x7ffffff0u; out=sentinel;
    if(PortResolveGuestSegment(0x02000010u,&out)||out!=sentinel)return 13;
    gSegments[2]=UINTPTR_MAX-4u;
    if(PortResolveGuestSegment(0x02000008u,&out)||out!=sentinel)return 14;
    gSegments[2]=0;
    if((uintptr_t)SEGMENTED_TO_VIRTUAL(next_addr())!=0x20000004u || calls!=2)return 15;
    void *p=malloc(1);
    if(!p)return 16;
    uintptr_t host=(uintptr_t)p;
    int ok=(void*)host==p;
    free(p);
    return !ok;
}
'''.encode()

def address_rule_test(scratch,tree,source,row):
    text=address_fixture(row)
    p=scratch/"address-fixture.c"; exe=scratch/"address-fixture"
    p.write_bytes(text)
    flags=["-std=gnu11","-Wall","-Wextra","-Werror","-O1",
           "-fsanitize=undefined","-fno-sanitize-recover=undefined",
           "-I",str(tree),"-I",str(tree/"include")]
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    if row["test_profile"]=="host-stdint":
        subprocess.run(["cc",*flags,"-I",str(tree/"include/libc"),"-DRGDS_SHADOW_STDINT",
                        str(p),"-o",str(exe)],check=True)
        subprocess.run([str(exe)],check=True)
        # The donor lacks the fixed-width declarations itself. Include the
        # real stdint.h afterwards and assert the specific legacy limit first.
        negative=scratch/"legacy-stdint.c"
        negative.write_text('#include "include/libc/stdint.h"\n_Static_assert(UINTPTR_MAX==__UINTPTR_MAX__,"legacy pointer limit");\n')
        bad=subprocess.run(["cc","-std=gnu11","-I",str(source),"-c",str(negative),
                            "-o",str(scratch/"legacy.o")],capture_output=True,text=True)
        require(bad.returncode!=0 and "legacy pointer limit" in bad.stderr,
                "original header did not fail pointer-limit assertion")
    else:
        for arg in ("wide","unset"):
            bad=subprocess.run([str(exe),arg],capture_output=True)
            require(bad.returncode<0,"invalid mixed resolver did not trap: "+arg)
    return {"host_lp64":"PASS","negative_original":"PASS" if row["test_profile"]=="host-stdint" else "NOT RUN",
            "ubsan":"PASS","address_rejection":"PASS",
            "scope":"actual hosted header or checked native segment boundary; no game memory mapping"},text

def integrated_address_fixture(tree,row):
    profile=row["test_profile"]
    header=row["gbi_header"]
    types=header.replace("gbi.h","ultratypes.h")
    intro=("#define PORT_RGDS_NATIVE 1\n#define _LANGUAGE_C 1\n#define F3DEX_GBI_2 1\n"
           "#define GBI_DOWHILE 1\n#include <stddef.h>\n#include <stdint.h>\n#include <string.h>\n"
           + ("#define F3DEX_GBI_PL 1\n" if header.startswith("include/PR/") else "")
           + "#include \""+types+"\"\n#include \""+header+"\"\nuintptr_t gSegments[16];\n")
    if profile=="address-gbi":
        return (intro+r'''
_Static_assert(sizeof(Gfx)==8,"GBI stride");
int main(int argc,char** argv) {
    Gfx commands[12]; Gfx* p=commands;
    if(argc>1) {
        if(strcmp(argv[1],"high")==0) gSPMatrix(p,(void*)(uintptr_t)UINT64_C(0x123456789a),G_MTX_LOAD);
        else gSPSegment(p,2,(void*)(uintptr_t)0x08000000u);
        return 0;
    }
    gSPMatrix(p++,0x01000004u,G_MTX_LOAD);
    gSPVertex(p++,0x30000004u,1,0);
    gSPDisplayList(p++,0x30000008u);
    gDPSetTextureImage(p++,G_IM_FMT_RGBA,G_IM_SIZ_16b,4,0x06000010u);
    gSPSegment(p++,2,0x30000000u);
    gMoveWd(p++,G_MW_NUMLIGHT,0,0xf1234567u);
    gSPPopMatrixN(p++,G_MTX_MODELVIEW,2);
    gSPBranchLessZraw(p++,0x30000008u,0,0);
    gDPPipeSync(p++);
    const uint32_t expected[]={0x01000004u,0x30000004u,0x30000008u,0x06000010u,
        0x30000000u,0xf1234567u,128u,0x30000008u,0u,0u};
    if(p!=commands+10)return 1;
    for(unsigned i=0;i<10;i++)if(commands[i].words.w1!=expected[i])return 2;
    return 0;
}
''').encode()
    if profile=="address-renderer":
        s=(tree/row["path"]).read_text()
        resolver=exact_region(s,"static inline void *seg_addr(uintptr_t w1) {","\n}")
        matrix=exact_region(s,"static inline void *seg_addr_mtx(uintptr_t w1) {","\n}")
        return (intro+"uintptr_t gfx_port_segments[16];\n"+resolver+"\n"+matrix+"\n"+r'''
int main(int argc,char** argv) {
    (void)argv;
    if(argc>1) { (void)seg_addr(0x02000004u); return 0; }
    gSegments[1]=0x30000000u;gfx_port_segments[1]=0x40000000u;
    Gfx cmd;
    gSPMatrix(&cmd,0x01000004u,G_MTX_LOAD);
    if((uintptr_t)seg_addr_mtx(cmd.words.w1)!=0x40000004u)return 1;
    if((uintptr_t)PortSegmentedToVirtual(cmd.words.w1)!=0x30000004u)return 2;
    gSPDisplayList(&cmd,0x50000008u);
    if((uintptr_t)seg_addr(cmd.words.w1)!=0x50000008u)return 3;
    return seg_addr(0)!=NULL;
}
''').encode()
    return (intro+'#define RGDS_NATIVE_ARENA_BYTES (2u*1024u*1024u)\n#include "port/src/arena_shim.c"\n'+r'''
int main(void) {
    uint32_t largest,free_before,used,free_after;
    SystemArena_Init(NULL,0);
    if(!SystemArena_IsInitialized())return 1;
    SystemArena_GetSizes(&largest,&free_before,&used);
    if(!largest||used)return 2;
    unsigned char* a=SystemArena_Malloc(123);
    unsigned char* b=SystemArena_Calloc(19,3);
    if(!a||!b||((uintptr_t)a%_Alignof(max_align_t))||
       ((uintptr_t)b%_Alignof(max_align_t)))return 3;
    for(unsigned i=0;i<57;i++)if(b[i])return 4;
    memset(a,0x5a,123);
    SystemArena_CheckPointer(a+10,113,"fixture","read");
    Gfx cmd;gSPDisplayList(&cmd,a);
    uintptr_t resolved;
    if(!PortResolveAddressWord(cmd.words.w1,&resolved)||resolved!=(uintptr_t)a)return 5;
    unsigned char* bigger=SystemArena_Realloc(a,4096);
    if(!bigger)return 6;
    for(unsigned i=0;i<123;i++)if(bigger[i]!=0x5a)return 7;
    if(SystemArena_Realloc(bigger,UINT32_MAX)!=NULL||bigger[0]!=0x5a)return 8;
    if(SystemArena_Calloc(UINT32_MAX,2)!=NULL)return 9;
    SystemArena_Free(b);SystemArena_Free(bigger);SystemArena_Free(bigger);
    int foreign=0;SystemArena_Free(&foreign);
    SystemArena_GetSizes(&largest,&free_after,&used);
    if(free_after!=free_before||largest!=free_before||used)return 10;
    void* all=SystemArena_Malloc(largest);
    if(!all||SystemArena_Malloc(1)!=NULL)return 11;
    SystemArena_Free(all);SystemArena_Cleanup();
    return SystemArena_IsInitialized()!=0;
}
''').encode()

def integrated_address_test(scratch,tree,row):
    text=integrated_address_fixture(tree,row)
    p=scratch/"integrated-address.c";exe=scratch/"integrated-address"
    p.write_bytes(text)
    flags=["-std=gnu11","-Wall","-Wextra","-Werror","-Wno-missing-braces","-O1",
           "-fsanitize=undefined","-fno-sanitize-recover=undefined",
           "-I",str(tree),"-I",str(tree/"include")]
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    for arg in (("high","segment") if row["test_profile"]=="address-gbi" else
                ("unset",) if row["test_profile"]=="address-renderer" else ()):
        bad=subprocess.run([str(exe),arg],capture_output=True)
        require(bad.returncode<0,"invalid address did not trap: "+arg)
    return {"host_lp64":"PASS","ubsan":"PASS","address_rejection":"PASS",
            "negative_original":"NOT RUN","scope":"real converted native address producers, resolver or arena fixture"},text

def bridge_fixture(tree,row):
    profile=row["test_profile"]
    header=row["gbi_header"]
    types=header.replace("gbi.h","ultratypes.h")
    # Deliberately test root header selection before GBI is included.
    intro=("#define PORT_RGDS_NATIVE 1\n#define _LANGUAGE_C 1\n#define F3DEX_GBI_2 1\n"
           "#define GBI_DOWHILE 1\n#include <stddef.h>\n#include <stdint.h>\n#include <string.h>\n"
           + ("#define F3DEX_GBI_PL 1\n" if header.startswith("include/PR/") else "")
           + "#include \""+types+"\"\n")
    if profile=="address-root":
        return (intro+'#include "include/segmented_address.h"\n#include "'+header+'"\n'+r'''
uintptr_t gSegments[16];
static unsigned count;
static uintptr_t operand(void) { count++; return 0x01000004u; }
int main(void) {
    gSegments[1]=0x30000000u;
    return (uintptr_t)SEGMENTED_TO_VIRTUAL(operand())!=0x30000004u||count!=2;
}
''').encode()
    if profile=="address-room-bg":
        s=(tree/row["path"]).read_text()
        statement=exact_region(s,"#if defined(PORT_RGDS_NATIVE) && defined(__LP64__)\n    bg->b.imagePtr = PortMixedAddressWord(","\n#else").split("\n")[1]
        return (intro+'#include "'+header+'"\n#include "include/ultra64/gs2dex.h"\nuintptr_t gSegments[16];\n'
                +"static void store_bg(uObjBg* bg,void* tex) {"+statement+"}\n"+r'''
int main(int argc,char**argv) {
    (void)argv;
    uObjBg bg={0};
    if(argc>1){store_bg(&bg,(void*)(uintptr_t)UINT64_C(0x123456789a));return 0;}
    gSegments[6]=0x30000000u;
    store_bg(&bg,(void*)(uintptr_t)0x06000008u);
    uintptr_t out;
    if(!PortResolveAddressWord(bg.b.imagePtr,&out)||out!=0x30000008u)return 1;
    store_bg(&bg,(void*)(uintptr_t)0x40000008u);
    return bg.b.imagePtr!=0x40000008u;
}
''').encode()
    if profile=="address-s2dex":
        return (intro+'#include "'+header+'"\n#include "'+row["path"]+'"\n'+r'''
uintptr_t gSegments[16];
_Static_assert(sizeof(uObjBg_t)==40 && sizeof(uObjScaleBg_t)==40 &&
               sizeof(uObjBg)==40 && offsetof(uObjBg_t,imagePtr)==16 &&
               offsetof(uObjBg_t,imageLoad)==20,"S2DEX background wire layout");
_Static_assert(sizeof(uObjTxtrBlock_t)==24 && sizeof(uObjTxtrTile_t)==24 &&
               sizeof(uObjTxtrTLUT_t)==24 && sizeof(uObjTxtr)==24 &&
               offsetof(uObjTxtrBlock_t,image)==4 &&
               offsetof(uObjTxtrTile_t,image)==4 &&
               offsetof(uObjTxtrTLUT_t,image)==4,"S2DEX texture wire layout");
_Static_assert(sizeof(uObjSprite)==24 && sizeof(uObjTxSprite)==48 &&
               sizeof(uObjMtx)==24 && sizeof(uObjSubMtx)==8,"S2DEX object wire layout");
int main(void) {
    uObjBg bg={0};
    bg.b.imagePtr=0x06000008u;
    gSegments[6]=0x40000000u;
    Gfx cmd;
    gSPBgRectCopy(&cmd,0x30000000u);
    uintptr_t resolved;
    return cmd.words.w1!=0x30000000u ||
           !PortResolveAddressWord(bg.b.imagePtr,&resolved) ||
           resolved!=0x40000008u;
}
''').encode()
    inc=row["path"] if profile=="address-physical" else row["convert_header"]
    intro+='#include "'+inc+'"\nuintptr_t gSegments[16];\n'
    if profile=="address-physical-shim":
        s=(tree/row["path"]).read_text()
        signature=row["return_type"]+" osVirtualToPhysical(void* addr) {"
        # OoT native and legacy signatures are identical; select only native branch.
        guard=s.index("#if defined(PORT_RGDS_NATIVE) && defined(__LP64__)\n"+signature)
        function=s[guard:s.index("\n#else",guard)].split("\n",1)[1]
        intro+=function+"\n"
        intro+='_Static_assert(__builtin_types_compatible_p(__typeof__(&osVirtualToPhysical), '+row["return_type"]+'(*)(void*)),"physical return ABI");\n'
        return (intro+r'''
int main(int argc,char**argv) {
    (void)argv;
    if(argc>1){(void)osVirtualToPhysical((void*)(uintptr_t)UINT64_C(0x123456789a));return 0;}
    return osVirtualToPhysical((void*)(uintptr_t)0x30000004u)!=0x30000004u ||
           osVirtualToPhysical(NULL)!=0;
}
''').encode()
    return (intro+r'''
static unsigned count;
static uintptr_t operand(void){count++;return 0x30000004u;}
int main(int argc,char**argv){
    if(argc>1){
        if(strcmp(argv[1],"high")==0)(void)OS_K0_TO_PHYSICAL(UINT64_C(0x123456789a));
        else (void)OS_PHYSICAL_TO_K0(0x01000000u);
        return 0;
    }
    if(OS_K0_TO_PHYSICAL(operand())!=0x30000004u||count!=1)return 1;
    if(OS_K1_TO_PHYSICAL(0x7fffffffu)!=0x7fffffffu)return 2;
    if((uintptr_t)OS_PHYSICAL_TO_K0(0x30000004u)!=0x30000004u)return 3;
    if((uintptr_t)OS_PHYSICAL_TO_K1(0x30000004u)!=0x30000004u)return 4;
    return OS_PHYSICAL_TO_K0(0)!=NULL;
}
''').encode()

def bridge_test(scratch,tree,source,row):
    profile=row["test_profile"]
    text=bridge_fixture(tree,row)
    p=scratch/"bridge.c"; exe=scratch/"bridge"
    p.write_bytes(text)
    flags=["-std=gnu11","-Wall","-Wextra","-Werror","-Wno-missing-braces","-O1",
           "-fsanitize=undefined","-fno-sanitize-recover=undefined",
           "-I",str(tree),"-I",str(tree/"include")]
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    for arg in (("high","guest") if profile=="address-physical" else
                ("high",) if profile in ("address-physical-shim","address-room-bg") else ()):
        bad=subprocess.run([str(exe),arg],capture_output=True)
        require(bad.returncode<0,"invalid physical operand did not trap: "+arg)
    if profile=="address-s2dex":
        # Compile the real original header against the converted types and
        # require the specific wire-size assertion to reject LP64 pointers.
        old=(source/row["path"]).read_text()
        h=scratch/"old-s2dex.h"
        types=(tree/row["gbi_header"].replace("gbi.h","ultratypes.h")).resolve()
        h.write_text(old.replace('#include "ultratypes.h"','#include "'+str(types)+'"'))
        p.write_bytes(text.replace(('#include "'+row["path"]+'"').encode(),('#include "'+str(h)+'"').encode()))
        bad=subprocess.run(["cc",*flags,"-c",str(p),"-o",str(scratch/"bad-s2dex.o")],capture_output=True,text=True)
        require(bad.returncode!=0 and "S2DEX background wire layout" in bad.stderr,
                "original S2DEX header did not fail wire layout")
    return {"host_lp64":"PASS","ubsan":"PASS","address_rejection":"PASS",
            "negative_original":"PASS" if profile=="address-s2dex" else "NOT RUN",
            "scope":"actual guest/native header or extracted physical shim ABI; no hardware"},text

def static_address_fixture(row):
    header=row["gbi_header"]
    types=header.replace("gbi.h","ultratypes.h")
    return ("#define PORT_RGDS_NATIVE 1\n#define _LANGUAGE_C 1\n#define F3DEX_GBI_2 1\n#define GBI_DOWHILE 1\n"
            "#include <stddef.h>\n#include <stdint.h>\n#include <string.h>\n"
            + ("#define F3DEX_GBI_PL 1\n" if header.startswith("include/PR/") else "")
            + "#include \""+types+"\"\n#include \""+header+"\"\n#include \""+row["convert_header"]+"\"\n"+r'''
#ifndef SP_UCODE_DATA_SIZE
#define SP_UCODE_DATA_SIZE 2048
#endif
uintptr_t gSegments[16];
Mtx matrix;
uint64_t rgdsTestTextStart,rgdsTestDataStart;
Vtx vertices[2];
uint64_t pixels[4];
Gfx child[]={gsSPEndDisplayList()};
Gfx display[]={
    gsSPMatrix(&matrix,G_MTX_LOAD),
    gsSPVertex(vertices,2,0),
    gsSPDisplayList(child),
    gsDPSetTextureImage(G_IM_FMT_RGBA,G_IM_SIZ_16b,4,pixels),
    gsSPSegment(2,pixels),
    gsMoveWd(G_MW_NUMLIGHT,0,0xf1234567u),
    gsSPMatrix(0x01000004u,G_MTX_LOAD),
    gsSPBranchLessZraw(child,0,0),
    gsSPLoadUcodeL(rgdsTest),
    gsDPPipeSync()
};
_Static_assert(sizeof(Gfx)==8,"GBI stride");
int main(void) {
    Gfx dynamic[12];Gfx* p=dynamic;
    gSPMatrix(p++,&matrix,G_MTX_LOAD);
    gSPVertex(p++,vertices,2,0);
    gSPDisplayList(p++,child);
    gDPSetTextureImage(p++,G_IM_FMT_RGBA,G_IM_SIZ_16b,4,pixels);
    gSPSegment(p++,2,pixels);
    gMoveWd(p++,G_MW_NUMLIGHT,0,0xf1234567u);
    gSPMatrix(p++,0x01000004u,G_MTX_LOAD);
    gSPBranchLessZraw(p++,child,0,0);
    gSPLoadUcodeL(p++,rgdsTest);
    gDPPipeSync(p++);
    if(p!=dynamic+12||sizeof(display)!=sizeof(dynamic))return 1;
    const volatile Gfx* linked=display;
    for(unsigned i=0;i<12;i++)if(linked[i].words.w0!=dynamic[i].words.w0||
                                 linked[i].words.w1!=dynamic[i].words.w1)return 2;
    return 0;
}
''').encode()

def static_address_test(scratch,tree,row):
    import source_static as st
    text=static_address_fixture(row)
    p=scratch/"static-address.c"; exe=scratch/"static-address"
    p.write_bytes(text)
    flags=["-std=gnu11","-Wall","-Wextra","-Werror","-Wno-missing-braces",
           "-fsanitize=undefined","-fno-sanitize-recover=undefined",
           "-I",str(tree),"-I",str(tree/"include")]
    receipt=st.build_probe("cc",flags,p,exe,scratch,62)
    require(receipt["records"]==10,"static address fixture record count differs")
    subprocess.run([str(exe)],check=True)
    for invalid in ("int x=rgds_static_word_record(1,0);",
                    "Gfx a[]={{rgds_static_word_record(1,0),0}};",
                    "const Gfx a[]={{0,rgds_static_word_record(1,0)}};",
                    "Gfx a[]={[2]={0,rgds_static_word_record(1,0)}};"):
        try:st.lower(invalid)
        except ValueError:pass
        else:raise ValueError("unsupported static initializer accepted")
    try:st.patch_bytes(exe.read_bytes(),62,10)
    except ValueError:pass
    else:raise ValueError("already patched static ELF accepted")
    try:st.patch_bytes(exe.read_bytes(),62,11)
    except ValueError:pass
    else:raise ValueError("incorrect static record count accepted")
    return {"host_lp64":"PASS","ubsan":"PASS","address_rejection":"PASS",
            "static_records":receipt["records"],"negative_original":"NOT RUN",
            "scope":"actual static donor macros, compiled link symbols and checked low ELF word fixups"},text

def dma_bounds_fixture(tree, row, original_tree=None):
    s=((original_tree or tree)/row["path"]).read_text()
    original=original_tree is not None
    typ=row["gbi_header"].replace("gbi.h","ultratypes.h")
    intro=("#define PORT_RGDS_NATIVE 1\n#define _LANGUAGE_C 1\n"
           "#include <stddef.h>\n#include <stdint.h>\n#include <stdio.h>\n"
           "#include <stdlib.h>\n#include <string.h>\n"
           '#include "'+typ+'"\n')
    read=exact_region(s,"static void ReadRom(void* dst, uintptr_t vrom, u32 n) {\n    memcpy(","\n}")
    entry="typedef struct { void* romStart; void* romEnd; void* native; } VromMapEntry;"
    require(s.count(entry)==1,"VROM map declaration changed")
    preamble=r'''
static u8 rom[32], asset[8], dst[8];
static u8 *sRomImage=rom;
static u32 sRomSize=sizeof(rom);
#define ROM_READY() (sRomImage != NULL)
'''
    store=r'''
VromMapEntry gVromMap[2];
u32 gVromMapCount=1;
static unsigned invalidations;
void gfx_texture_cache_invalidate_range(const void* start,u32 size) {
    (void)start;(void)size;++invalidations;
}
'''
    raw=exact_region(s,"void PortDma_ReadRomRaw(void* dst, u32 offset, u32 n) {","\n}")
    impl=exact_region(s,"static void Dma_Copy_Impl(void* ram, uintptr_t vrom, u32 size) {","\n}")
    copy=exact_region(s,"static void Dma_Copy(void* ram, uintptr_t vrom, u32 size) {","\n}")
    init=r'''
static void reset(void) {
    for(unsigned i=0;i<sizeof(rom);++i) rom[i]=(u8)i;
    for(unsigned i=0;i<sizeof(asset);++i) asset[i]=(u8)(0xa0+i);
    memset(dst,0x55,sizeof(dst));
    gVromMap[0]=(VromMapEntry){(void*)(uintptr_t)8,(void*)(uintptr_t)16,asset};
}
'''
    if original:
        return (intro+preamble+read+"\n"+entry+store+r'''
static void PortDbgX(const char* label,unsigned val) {(void)label;(void)val;}
'''+impl+"\n"+copy+init+r'''
int main(void) {
    reset();
    Dma_Copy(dst,14,4);
    return !(dst[0]==0xa6 && dst[1]==0xa7 && dst[2]==16 && dst[3]==17 && invalidations==1);
}
''').encode()
    checks=exact_region(s,"static int PortDma_RangeValid(uintptr_t offset, size_t count) {","\n#endif")
    checks=checks.rsplit("\n#endif",1)[0]
    return (intro+preamble+read+"\n"+entry+store+checks+"\n"+raw+"\n"+impl+"\n"+copy+init+r'''
int main(int argc,char** argv) {
    reset();
    if(argc>1) {
        if(strcmp(argv[1],"mixed")==0) Dma_Copy(dst,14,4);
        else PortDma_ReadRomRaw(dst,31,2);
        return 0;
    }
    Dma_Copy(dst,9,3);
    if(dst[0]!=0xa1||dst[1]!=0xa2||dst[2]!=0xa3||dst[3]!=0x55||invalidations!=1)return 1;
    Dma_Copy(dst,24,4);
    if(memcmp(dst,rom+24,4)||invalidations!=2)return 2;
    PortDma_ReadRomRaw(dst,8,4);
    if(memcmp(dst,rom+8,4)||invalidations!=2)return 3;
    memset(dst,0x55,sizeof(dst));
    if(!PortDma_TryCopy(NULL,32,0)||!PortDma_TryRaw(NULL,32,0))return 4;
    Dma_Copy(NULL,32,0);
    if(invalidations!=2)return 5;
    if(PortDma_TryCopy(dst,14,4)||PortDma_TryCopy(dst,6,4)||
       PortDma_TryCopy(dst,31,2)||PortDma_TryRaw(dst,31,2)||
       PortDma_TryCopy(dst,UINTPTR_MAX,1)||PortDma_TryRaw(dst,0,UINT64_C(1)<<32)||
       PortDma_TryCopy(dst,0,UINT64_C(1)<<32)||PortDma_TryCopy(NULL,1,1)||
       PortDma_TryRaw((void*)(uintptr_t)UINTPTR_MAX,0,2))return 6;
    gVromMapCount=2;
    gVromMap[1]=gVromMap[0];
    if(PortDma_TryCopy(dst,9,2))return 7;
    gVromMapCount=1;
    gVromMap[0].native=NULL;
    if(PortDma_TryCopy(dst,9,2))return 8;
    gVromMap[0].native=asset;
    gVromMap[0].romEnd=(void*)(uintptr_t)7;
    if(PortDma_TryCopy(dst,9,2))return 9;
    sRomImage=NULL;
    if(PortDma_TryCopy(dst,0,1)||PortDma_TryRaw(dst,0,1))return 10;
    for(unsigned i=0;i<sizeof(dst);++i)if(dst[i]!=0x55)return 11;
    return invalidations!=2;
}
''').encode()


def dma_bounds_test(scratch,tree,source,row):
    text=dma_bounds_fixture(tree,row)
    p=scratch/"dma-bounds.c";exe=scratch/"dma-bounds"
    flags=["-std=gnu11","-Wall","-Wextra","-Werror","-O1",
           "-fsanitize=undefined","-fno-sanitize-recover=undefined",
           "-I",str(tree),"-I",str(tree/"include")]
    p.write_bytes(text)
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    for arg in ("mixed","raw"):
        bad=subprocess.run([str(exe),arg],capture_output=True,text=True)
        require(bad.returncode==1 and "[rgds-dma]" in bad.stderr,"invalid DMA did not fail closed")
    p.write_bytes(dma_bounds_fixture(tree,row,original_tree=source))
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    return {"host_lp64":"PASS","ubsan":"PASS","negative_original":"PASS",
            "dma_bounds":"PASS","scope":"real extracted donor copy path and PC raw read, synthetic backing stores"},text


def host_libc_copy_fixture(row):
    return (r'''
#define PORT_RGDS_NATIVE 1
#include <stddef.h>
#include <strings.h>
#include "'''+row["path"]+r'''"
_Static_assert(__builtin_types_compatible_p(__typeof__(&bzero),void (*)(void*,size_t)),"bzero ABI");
_Static_assert(__builtin_types_compatible_p(__typeof__(&bcmp),int (*)(const void*,const void*,size_t)),"bcmp ABI");
_Static_assert(__builtin_types_compatible_p(__typeof__(&bcopy),void (*)(const void*,void*,size_t)),"bcopy ABI");
int main(void) {
    char a[4]={1,2,3,4}, b[4]={0};
    bcopy(a,b,sizeof(a));
    if(bcmp(a,b,sizeof(a)))return 1;
    bzero(b,sizeof(b));
    return b[0]||b[1]||b[2]||b[3];
}
''').encode()


def host_libc_copy_test(scratch,tree,source,row):
    text=host_libc_copy_fixture(row)
    p=scratch/"host-libc-copy.c"; exe=scratch/"host-libc-copy"
    p.write_bytes(text)
    flags=["-std=gnu11","-Wall","-Wextra","-Werror","-fsanitize=undefined","-fno-sanitize-recover=undefined"]
    subprocess.run(["cc",*flags,"-I",str(tree),"-I",str(tree/"include"),str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    bad=subprocess.run(["cc",*flags,"-I",str(source),"-I",str(source/"include"),str(p),"-o",str(exe)],
                       capture_output=True,text=True)
    require(bad.returncode!=0 and ("bzero" in bad.stderr or "bcopy" in bad.stderr),"legacy libc ABI negative control")
    return {"host_lp64":"PASS","ubsan":"PASS","negative_original":"PASS","scope":"actual copy declarations and hosted libc"},text


def dma_request_fixture(row):
    return (r'''
#define PORT_RGDS_NATIVE 1
#define _LANGUAGE_C 1
#define F3DEX_GBI_2 1
#define GBI_DOWHILE 1
'''+("#define F3DEX_GBI_PL 1\n" if row["gbi_header"].startswith("include/PR/") else "")+r'''
#include "port/src/dma_shim.c"
VromMapEntry gVromMap[1];
u32 gVromMapCount=0;
static unsigned invalidations, notifications;
static int queue_result;
static DmaRequest* observed;
static void* observed_dst;
static size_t observed_size;
static OSMesg observed_msg;
void gfx_texture_cache_invalidate_range(const void* start,u32 size) {
    (void)start;(void)size;++invalidations;
}
s32 osSendMesg(OSMesgQueue* q,OSMesg msg,s32 flags) {
    if(!q||flags!=OS_MESG_NOBLOCK)abort();
    if(observed && (observed->dramAddr!=observed_dst||observed->size!=observed_size||
                    observed->notifyQueue!=q||observed->notifyMsg!=msg||msg!=observed_msg))abort();
    ++notifications;
    return queue_result;
}
_Static_assert(sizeof(((DmaRequest*)0)->size)==sizeof(size_t),"public DMA size_t");
_Static_assert(sizeof(((OSIoMesg*)0)->size)==sizeof(size_t),"audio DMA size_t");
int main(int argc,char**argv) {
    unsigned char rom[32],dst[8];
    for(unsigned i=0;i<32;++i)rom[i]=(unsigned char)i;
    if(argc>1 && strcmp(argv[1],"file")==0) {
        if(argc!=3)return 99;
        PortDma_Init(argv[2]);
        PortDma_ReadRomRaw(dst,0,8);
        int ok=sRomSize==32 && memcmp(dst,rom,8)==0;
        free(sRomImage);
        return !ok;
    }
    sRomImage=rom;sRomSize=sizeof(rom);
    memset(dst,0x55,sizeof(dst));
    struct { DmaRequest req; uint64_t canary; } box={0};
    box.canary=UINT64_C(0xaabbccddeeff1234);
    OSMesgQueue q={0};
    OSIoMesg mb={0};
    if(argc>1) {
        if(strcmp(argv[1],"audio-wide")==0) {
            mb.dramAddr=dst; mb.size=UINT64_C(1)<<32;
            DmaMgr_AudioDmaHandler(NULL,&mb,OS_READ);
        } else if(strcmp(argv[1],"async-wide")==0) {
            DmaMgr_RequestAsync(&box.req,dst,0,UINT64_C(1)<<32,0,&q,NULL);
        } else DmaMgr_RequestSync(dst,0,UINT64_C(1)<<32);
        return 0;
    }
    observed=&box.req;observed_dst=dst;observed_size=4;observed_msg=dst+1;
    if(DmaMgr_RequestAsync(&box.req,dst,2,4,0,&q,observed_msg)!=0)return 1;
    if(box.req.vromAddr!=2||memcmp(dst,rom+2,4)||dst[4]!=0x55||
       box.canary!=UINT64_C(0xaabbccddeeff1234)||notifications!=1||invalidations!=1)return 2;
    queue_result=-1;
    if(DmaMgr_RequestAsync(&box.req,dst,3,4,0,&q,observed_msg)!=-1||notifications!=2)return 3;
    observed=NULL;
    queue_result=0;
    if(DmaMgr_RequestSync(dst,4,4)||memcmp(dst,rom+4,4))return 4;
    mb.dramAddr=dst;mb.devAddr=5;mb.size=4;mb.hdr.retQueue=&q;
    if(DmaMgr_AudioDmaHandler(NULL,&mb,OS_READ)||memcmp(dst,rom+5,4)||notifications!=3)return 5;
    if(DmaMgr_AudioDmaHandler(NULL,&mb,OS_WRITE)!=-1||DmaMgr_AudioDmaHandler(NULL,NULL,OS_READ)!=-1||notifications!=3)return 6;
    return invalidations!=4;
}
''').encode()


def dma_request_test(scratch,tree,source,row):
    text=dma_request_fixture(row)
    p=scratch/"dma-request.c";exe=scratch/"dma-request"
    p.write_bytes(text)
    flags=["-std=gnu11","-Werror","-O1","-fsanitize=undefined","-fno-sanitize-recover=undefined",
           "-I",str(tree),"-I",str(tree/"include")]
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    for arg in ("sync-wide","async-wide","audio-wide"):
        bad=subprocess.run([str(exe),arg],capture_output=True,text=True)
        require(bad.returncode==1 and "[rgds-dma] oversized" in bad.stderr,"wide DMA reached a narrow interface")
    image=scratch/"rom-fixture.bin";image.write_bytes(bytes(range(32)))
    subprocess.run([str(exe),"file",str(image)],check=True)
    image.write_bytes(b"")
    bad=subprocess.run([str(exe),"file",str(image)],capture_output=True,text=True)
    require(bad.returncode==1 and "[rgds-dma] invalid ROM" in bad.stderr,"empty file accepted")
    bad=subprocess.run([str(exe),"file",str(scratch/"missing-rom")],capture_output=True,text=True)
    require(bad.returncode==1 and "[rgds-dma] cannot open ROM" in bad.stderr,"missing file accepted")
    # Compile the unmodified shim with the real converted headers forcibly included:
    # its local request declaration and size_t signatures cannot agree.
    header="z64dma.h" if row["gbi_header"].startswith("include/PR/") else "dma.h"
    negative=scratch/"dma-request-original.c"
    prefix=("#define PORT_RGDS_NATIVE 1\n#define _LANGUAGE_C 1\n#define F3DEX_GBI_2 1\n#define GBI_DOWHILE 1\n"+
            ("#define F3DEX_GBI_PL 1\n" if header=="z64dma.h" else "")+'#include "'+header+'"\n')
    negative.write_text(prefix+(source/row["path"]).read_text())
    failed=subprocess.run(["cc",*flags,"-c",str(negative),"-o",str(scratch/"bad-dma.o")],
                          capture_output=True,text=True)
    require(failed.returncode!=0 and ("DmaRequest" in failed.stderr or "DmaMgr_RequestSync" in failed.stderr),
            "original DMA ABI mismatch not detected")
    return {"host_lp64":"PASS","ubsan":"PASS","negative_original":"PASS",
            "dma_request_abi":"PASS","scope":"full native donor DMA translation unit with real game headers and synthetic ROM/queue"},text


def audit_vrom_source(map_text, constants_text, expected_count, include_rows=False):
    """Strict parser for the reviewed generated Zelda3DS table shapes.
    Numeric declarations are not proof of the linked native storage extent.
    """
    constant_re=re.compile(r"^#define (\w+) \(\(u8\*\)0x([0-9a-fA-F]+)u\)$",re.M)
    constants={}
    for m in constant_re.finditer(constants_text):
        key,value=m.groups()
        require(key not in constants,"duplicate segment constant")
        constants[key]=int(value,16)
    require(constants,"missing numeric segment constants")
    marker="VromMapEntry gVromMap[] = {"
    require(map_text.count(marker)==1,"missing or ambiguous VROM map")
    body=map_text.split(marker,1)[1].split("};",1)
    require(len(body)==2,"unterminated VROM map")
    body=re.sub(r"/\*.*?\*/|//[^\n]*","",body[0],flags=re.S)
    pattern=re.compile(r"\s*\{\s*(\w+)\s*,\s*(\w+)\s*,\s*(?:(?:\(char\*\)\s*(\w+)\s*-\s*0x([0-9a-fA-F]+))|(\w+))\s*\}\s*,")
    rows=[];names=set();symbols=set();pos=0
    while body[pos:].strip():
        m=pattern.match(body,pos)
        require(m is not None,"unsupported VROM initializer at offset "+str(pos))
        first,last,adjusted,bias,plain=m.groups()
        pos=m.end()
        require(first.endswith("SegmentRomStart"),"not a VROM start symbol")
        stem=first[:-len("RomStart")]
        require(last==stem+"RomEnd","mismatched VROM start/end symbols")
        require(all(k in constants for k in (first,last,stem+"RomSize")),"missing VROM constant")
        start,end=constants[first],constants[last]
        symbol=adjusted or plain
        displacement=int(bias or "0",16)
        require(0<=start<end<=0xffffffff,"invalid VROM interval")
        require(end-start==constants[stem+"RomSize"],"VROM length disagrees with declared size")
        require(0<=displacement<end-start,"invalid native base adjustment")
        require(stem not in names and symbol not in symbols,"duplicate VROM row or native symbol")
        require(re.search(r"\bextern\s+char\s+"+re.escape(symbol)+r"\s*\[\s*\]\s*;",map_text) is not None,
                "native symbol lacks reviewed declaration")
        names.add(stem);symbols.add(symbol)
        rows.append({"segment":stem,"start":start,"end":end,"native_symbol":symbol,"base_subtract":displacement})
    require(len(rows)==expected_count,"VROM source row count differs")
    ordered=sorted(rows,key=lambda x:x["start"])
    require(all(a["end"]<=b["start"] for a,b in zip(ordered,ordered[1:])),"overlapping VROM ranges")
    return {"rows":len(rows),"max_end":max(x["end"] for x in rows),
            "mapped_bytes":sum(x["end"]-x["start"] for x in rows),
            "adjusted_bases":[x for x in rows if x["base_subtract"]],
            "map_metadata_sha256":digest(canonical(rows)),
            "intervals":"PASS","linked_native_extent":"NOT RUN",
            **({"entries":rows} if include_rows else {})}


def vrom_map_fixture(row,tree,original=False):
    s=(tree/row["path"]).read_text()
    mm=row["gbi_header"].startswith("include/PR/")
    ctype="u32" if mm else "unsigned int"
    if original:
        decl=exact_region(s,ctype+" gVromMapCount =",";")
    else:
        expected=ctype+" gVromMapCount = sizeof(gVromMap) / sizeof(gVromMap[0]);"
        require(expected in s,"native map count not derived from array")
        decl=expected
    entry="typedef struct { void* romStart; void* romEnd; void* native; } VromMapEntry;"
    require(s.count(entry)==1,"VROM map entry layout changed")
    return (r'''
#include <stddef.h>
#include <stdint.h>
#define _LANGUAGE_C 1
#include "'''+row["gbi_header"].replace("gbi.h","ultratypes.h")+r'''"
'''+entry+r'''
VromMapEntry gVromMap[3];
'''+decl+r'''
_Static_assert(sizeof(gVromMap[0])==24,"native map entry");
_Static_assert(offsetof(VromMapEntry,native)==16,"native map field");
_Static_assert(sizeof(gVromMapCount)==4,"map count ABI");
int main(void) { return gVromMapCount!=3; }
''').encode()


def vrom_map_test(scratch,tree,source,row):
    header=tree/"port/include/3ds_segment_consts.h"
    require(blob(header.read_bytes())==row["segment_constants_blob"],"VROM constants blob mismatch")
    constants=header.read_text()
    actual=(tree/row["path"]).read_text()
    count=row["map_entry_count"]
    audit=audit_vrom_source(actual,constants,count)
    first=re.search(r"\{\s*(\w+SegmentRomStart)\s*,\s*(\w+SegmentRomEnd)\s*,\s*(\w+)\s*\}\s*,",actual)
    require(first is not None,"no simple map row for negative control")
    line=first.group(0)
    for invalid_map,invalid_constants,invalid_count in (
        (actual.replace(line,"",1),constants,count),
        (actual.replace(line,line+line,1),constants,count+1),
        (actual,constants.replace("#define "+first.group(1)+" ","#define UNKNOWN_"+first.group(1)+" ",1),count),
        (actual.replace(line,line.replace(first.group(3),"0"),1),constants,count),
        (actual.replace(line,line.replace(first.group(3),first.group(3)+" + 1"),1),constants,count),
    ):
        try:audit_vrom_source(invalid_map,invalid_constants,invalid_count)
        except ValueError:pass
        else:raise ValueError("invalid VROM map accepted")
    # Force overlapping numeric ranges without changing the declared size.
    simple=re.findall(r"\{\s*(\w+SegmentRomStart)\s*,\s*(\w+SegmentRomEnd)\s*,\s*(\w+)\s*\}\s*,",actual)
    require(len(simple)>1,"not enough simple map rows")
    def value(key):
        m=re.search(r"^#define "+re.escape(key)+r" \(\(u8\*\)0x([0-9a-fA-F]+)u\)$",constants,re.M)
        require(m is not None,"missing negative control constant")
        return int(m.group(1),16)
    a,b=simple[:2]
    second_length=value(b[1])-value(b[0])
    overlap_start=value(a[0])
    tampered=constants
    for key,v in ((b[0],overlap_start),(b[1],overlap_start+second_length)):
        tampered,n=re.subn(r"(^#define "+re.escape(key)+r" \(\(u8\*\)0x)[0-9a-fA-F]+(u\)$)",
                            lambda m:m.group(1)+format(v,"08x")+m.group(2),tampered,flags=re.M)
        require(n==1,"ambiguous negative control constant")
    try:audit_vrom_source(actual,tampered,count)
    except ValueError as exc:require("overlapping" in str(exc),"wrong overlap rejection")
    else:raise ValueError("overlapping VROM map accepted")
    flags=["-std=gnu11","-Werror","-I",str(tree),"-I",str(tree/"include"),"-I",str(tree/"port/include")]
    subprocess.run(["cc",*flags,"-DPORT_RGDS_NATIVE","-D_LANGUAGE_C","-c",str(tree/row["path"]),
                    "-o",str(scratch/"vrom-map.o")],check=True)
    text=vrom_map_fixture(row,tree)
    p=scratch/"vrom-count.c";exe=scratch/"vrom-count"
    p.write_bytes(text)
    subprocess.run(["cc",*flags,"-fsanitize=undefined","-fno-sanitize-recover=undefined",str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    old="NOT APPLICABLE: original MM already derived count"
    if not row["gbi_header"].startswith("include/PR/"):
        p.write_bytes(vrom_map_fixture(row,source,original=True))
        subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
        require(subprocess.run([str(exe)]).returncode==1,"original fixed map count accepted resized array")
        old="PASS"
    return {"host_lp64":"PASS","ubsan":"PASS","negative_original":old,
            "map_rejection":"PASS","map_translation_unit":"PASS","source_map":audit,
            "scope":"actual complete VROM source metadata, relocatable TU and native count probe"},text


def overlay_fixture(row, load=False, original=False):
    # Explicit linker aliases to synthetic section bytes, not a fake overlay
    # implementation. All other real table entries retain their weak symbols.
    intro=(r'''
#define PORT_RGDS_NATIVE 1
#define _LANGUAGE_C 1
#define F3DEX_GBI_2 1
#define GBI_DOWHILE 1
'''+("#define F3DEX_GBI_PL 1\n" if row["gbi_header"].startswith("include/PR/") else "")+r'''
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
unsigned char rgds_fixture_data[8] __attribute__((used))={1,2,3,4,5,6,7,8};
unsigned char rgds_fixture_bss[8] __attribute__((used));
__asm__(".globl __start_ovld_ovl_Arms_Hook\n"
        ".set __start_ovld_ovl_Arms_Hook, rgds_fixture_data\n"
#ifndef RGDS_BAD_OVERLAY
        ".globl __stop_ovld_ovl_Arms_Hook\n"
        ".set __stop_ovld_ovl_Arms_Hook, rgds_fixture_data+8\n"
#endif
        ".globl __start_ovlb_ovl_Arms_Hook\n"
        ".set __start_ovlb_ovl_Arms_Hook, rgds_fixture_bss\n"
        ".globl __stop_ovlb_ovl_Arms_Hook\n"
        ".set __stop_ovlb_ovl_Arms_Hook, rgds_fixture_bss+8\n");
static unsigned hook_calls;
void Cutscene_ForgetNormalizedRange(void* first,void* last) {
    if((uintptr_t)first!=(uintptr_t)rgds_fixture_data ||
       (uintptr_t)last!=(uintptr_t)rgds_fixture_data+8)abort();
    ++hook_calls;
}
#define KEY '''+row["overlay_key"]+r'''u
#include "port/src/overlay_statics.c"
''')
    if original:
        return (intro+r'''
int main(void) {
    memset(rgds_fixture_bss,0x77,8);
    PortOverlayStatics_Reset(KEY);
    return rgds_fixture_bss[0]!=0;
}
''').encode()
    if load:
        return (intro+r'''
#include "port/src/loadfragment_shim.c"
_Static_assert(__builtin_types_compatible_p(__typeof__(&Overlay_Load),
    size_t (*)(uintptr_t,uintptr_t,void*,void*,void*)),"native overlay load ABI");
int main(int argc,char**argv) {
    PortOverlayStatics_Init();
    if(argc>1) {
        if(strcmp(argv[1],"relocate")==0)Overlay_Relocate(NULL,NULL,NULL);
        else if(strcmp(argv[1],"vrom")==0)Overlay_Load(KEY+1,KEY,(void*)1,(void*)2,NULL);
        else Overlay_AllocateAndLoad(KEY,KEY+1,(void*)2,(void*)1);
        return 0;
    }
    memset(rgds_fixture_data,0xaa,8);memset(rgds_fixture_bss,0x77,8);
    uintptr_t start=UINT64_C(0x100000000),end=start+UINT64_C(0x100000008);
    if(Overlay_Load(KEY,KEY+1,(void*)start,(void*)end,NULL)!=UINT64_C(0x100000008))return 1;
    if(rgds_fixture_data[0]!=1||rgds_fixture_bss[0]!=0)return 2;
    memset(rgds_fixture_data,0xaa,8);
    if(Overlay_AllocateAndLoad(KEY,KEY+1,(void*)start,(void*)end)!=(void*)start)return 3;
    return rgds_fixture_data[7]!=8;
}
''').encode()
    return (intro+r'''
int main(int argc,char**argv) {
    if(argc>1 && strcmp(argv[1],"uninitialized")==0) {
        PortOverlayStatics_Reset(KEY);return 0;
    }
    PortOverlayStatics_Init();
    if(argc>1) {
        PortOverlayStatics_Reset(strcmp(argv[1],"wide")==0?UINT64_C(0x100000000):UINT32_MAX);
        return 0;
    }
    memset(rgds_fixture_data,0x55,8);memset(rgds_fixture_bss,0x77,8);
    PortOverlayStatics_Init(); /* must not capture the mutated data */
    PortOverlayStatics_Reset(KEY);
    for(unsigned i=0;i<8;++i)
        if(rgds_fixture_data[i]!=i+1||rgds_fixture_bss[i]!=0)return 1;
    memset(rgds_fixture_data,0x22,8);memset(rgds_fixture_bss,0x33,8);
    PortOverlayStatics_Reset(KEY);
    for(unsigned i=0;i<8;++i)
        if(rgds_fixture_data[i]!=i+1||rgds_fixture_bss[i]!=0)return 2;
    return hook_calls!='''+("0" if row["gbi_header"].startswith("include/PR/") else "2")+r''';
}
''').encode()


def overlay_native_test(scratch,tree,source,row):
    load=row["test_profile"]=="overlay-native-load"
    if not load:
        table=tree/"port/src_gen/overlay_statics_table.inc"
        require(blob(table.read_bytes())==row["overlay_table_blob"],"overlay table changed")
        content=table.read_text()
        marker="static const OverlayStatics sOverlayStatics[] = {"
        require(content.count(marker)==1,"overlay table marker changed")
        body=content.split(marker,1)[1].split("};",1)[0]
        pat=re.compile(r"\s*\{\s*(0x[0-9a-fA-F]+),\s*__start_ovld_(\w+),\s*__stop_ovld_(\w+),\s*__start_ovlb_(\w+),\s*__stop_ovlb_(\w+)\s*\},")
        pos=0;keys=set();names=set()
        while body[pos:].strip():
            m=pat.match(body,pos)
            require(m is not None,"unsupported overlay table row")
            key,*parts=m.groups()
            require(len(set(parts))==1,"overlay section names disagree")
            require(int(key,16) not in keys and parts[0] not in names,"duplicate overlay row")
            keys.add(int(key,16));names.add(parts[0]);pos=m.end()
        require(len(keys)==row["overlay_count"] and int(row["overlay_key"],16) in keys,"overlay table census differs")
    text=overlay_fixture(row,load)
    p=scratch/"overlay-native.c";exe=scratch/"overlay-native"
    flags=["-std=gnu11","-Werror","-O1","-fsanitize=undefined","-fno-sanitize-recover=undefined",
           "-I",str(tree),"-I",str(tree/"include")]
    p.write_bytes(text)
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    for arg in (("relocate","vrom","vram") if load else ("uninitialized","wide","unknown")):
        bad=subprocess.run([str(exe),arg],capture_output=True,text=True)
        require(bad.returncode==1 and "[rgds-overlay]" in bad.stderr,"invalid overlay accepted")
    if load:
        header="libu64/loadfragment.h" if row["gbi_header"].startswith("include/PR/") else "libu64/overlay.h"
        prefix=("#define PORT_RGDS_NATIVE 1\n#define _LANGUAGE_C 1\n#define F3DEX_GBI_2 1\n#define GBI_DOWHILE 1\n"+
                ("#define F3DEX_GBI_PL 1\n" if header.endswith("loadfragment.h") else "")+'#include "'+header+'"\n')
        p.write_text(prefix+(source/row["path"]).read_text())
        bad=subprocess.run(["cc",*flags,"-c",str(p),"-o",str(scratch/"bad-overlay.o")],
                           capture_output=True,text=True)
        require(bad.returncode!=0 and "Overlay_Load" in bad.stderr,"old narrow Overlay_Load negative control")
    else:
        subprocess.run(["cc",*flags,"-DRGDS_BAD_OVERLAY",str(p),"-o",str(exe)],check=True)
        bad=subprocess.run([str(exe)],capture_output=True,text=True)
        require(bad.returncode==1 and "invalid linker span" in bad.stderr,"partial weak pair accepted")
        p.write_bytes(overlay_fixture(row,original=True))
        # Use original real overlay implementation while retaining the actual pinned table.
        subprocess.run(["cc","-std=gnu11","-Werror","-I",str(source),"-I",str(source/"include"),
                        str(p),"-o",str(exe)],check=True)
        subprocess.run([str(exe)],check=True)
    result={"host_lp64":"PASS","ubsan":"PASS","negative_original":"PASS",
            "overlay_rejection":"PASS","scope":"actual native overlay source with synthetic linked section bounds"}
    if not load:result.update(overlay_rows=len(keys),final_link_sections="NOT RUN")
    return result,text


def native_consumer_fixture(tree,row,original=False):
    s=(tree/row["path"]).read_text()
    if row["test_profile"]=="overlay-native-profile":
        matches=list(re.finditer(r"#if[^\n]*__3DS__[^\n]*\n(?:(?!#(?:if|else|endif))[\s\S])*?profile = overlayEntry->profile;[\s\S]*?#endif",s))
        require(len(matches)==1,"profile selection not unique")
        return (r'''
#define PORT_RGDS_NATIVE 1
#include <stdint.h>
#include <stddef.h>
struct Entry { void* profile; void* vramStart; void* loadedRamAddr; };
int main(void) {
    struct Entry e={(void*)(uintptr_t)UINT64_C(0x100000050),(void*)0x80800000,(void*)0x20000000};
    struct Entry* overlayEntry=&e;
    void* profile=NULL;
'''+matches[0].group(0)+r'''
    return profile''' + ("==" if original else "!=")+r'''e.profile;
}
''').encode()
    load=exact_region(s,"void KaleidoManager_LoadOvl(KaleidoMgrOverlay* ovl) {","\n}")
    clear=exact_region(s,"void KaleidoManager_ClearOvl(KaleidoMgrOverlay* ovl) {","\n}")
    address=exact_region(s,"void* KaleidoManager_GetRamAddr(void* vram) {","\n}")
    return (r'''
#define PORT_RGDS_NATIVE 1
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
typedef struct { uintptr_t vromStart; } File;
typedef struct { void* loadedRamAddr; File file; void* vramStart; uintptr_t offset; } KaleidoMgrOverlay;
static KaleidoMgrOverlay* gKaleidoMgrCurOvl;
static KaleidoMgrOverlay* target;
static unsigned resets;
void PortOverlayStatics_Reset(uintptr_t key) {
    if(key!=0x1234||target->loadedRamAddr!=NULL||gKaleidoMgrCurOvl!=NULL)abort();
    ++resets;
}
'''+load+"\n"+clear+"\n"+address+r'''
int main(void) {
    KaleidoMgrOverlay entry={0};target=&entry;entry.file.vromStart=0x1234;
    entry.vramStart=(void*)(uintptr_t)UINT64_C(0x100000123);
    KaleidoManager_LoadOvl(&entry);
    if(entry.loadedRamAddr!=entry.vramStart||entry.offset||gKaleidoMgrCurOvl!=&entry)return 1;
    if(KaleidoManager_GetRamAddr(entry.vramStart)!=entry.vramStart)return 2;
    KaleidoManager_ClearOvl(&entry);
    if(entry.loadedRamAddr||gKaleidoMgrCurOvl)return 3;
    KaleidoManager_LoadOvl(&entry);
    return resets!='''+("0" if original else "2")+r''';
}
''').encode()


def yaz0_native_fixture(row):
    return r'''
#define PORT_RGDS_NATIVE 1
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "src/boot/yaz0.c"
int main(void) {
    uint8_t buffer[64]={0},storage[32];
    uint8_t *src=buffer+1;
    memcpy(src,"Yaz0",4);src[7]=6;src[16]=0xe0;
    src[17]='A';src[18]='B';src[19]='C';src[20]=0x10;src[21]=2;
    memset(storage,0x5a,sizeof(storage));size_t n=999;
    if(!PortYaz0_DecodeBounded(src,22,storage+1,6,&n)||n!=6||
       memcmp(storage+1,"ABCABC",6)||storage[0]!=0x5a||storage[7]!=0x5a)return 1;
    memset(storage,0x5a,sizeof(storage));n=999;
    for(size_t shortSize=0;shortSize<22;++shortSize)
        if(PortYaz0_DecodeBounded(src,shortSize,storage+1,6,&n))return 2;
    if(PortYaz0_DecodeBounded(src,22,storage+1,5,&n)||
       PortYaz0_DecodeBounded(src,22,src+1,6,&n))return 3;
    src[21]=7;
    if(PortYaz0_DecodeBounded(src,22,storage+1,6,&n))return 4;
    src[21]=2;src[7]=5;
    if(PortYaz0_DecodeBounded(src,22,storage+1,6,&n))return 5;
    src[0]='X';
    if(PortYaz0_DecodeBounded(src,22,storage+1,6,&n))return 6;
    if(n!=999)return 7;
    for(size_t i=0;i<sizeof(storage);++i)if(storage[i]!=0x5a)return 8;
    memset(src,0,32);memcpy(src,"Yaz0",4);src[7]=19;src[16]=0x80;src[17]='Z';
    if(!PortYaz0_DecodeBounded(src,21,storage+1,19,&n)||n!=19)return 9;
    for(size_t i=1;i<=19;++i)if(storage[i]!='Z')return 10;
    if(storage[0]!=0x5a||storage[20]!=0x5a)return 11;
    src[7]=0;
    if(!PortYaz0_DecodeBounded(src,16,NULL,0,&n)||n)return 12;
    return 0;
}
'''.encode()


def native_consumer_test(scratch,tree,source,row):
    yaz=row["test_profile"]=="wire-yaz0-bounded"
    text=yaz0_native_fixture(row) if yaz else native_consumer_fixture(tree,row)
    p=scratch/"native-consumer.c";exe=scratch/"native-consumer"
    flags=["-std=gnu11","-Wall","-Wextra","-Werror","-O1","-fsanitize=undefined","-fno-sanitize-recover=undefined",
           "-I",str(tree),"-I",str(tree/"include")]
    p.write_bytes(text)
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    if not yaz:
        p.write_bytes(native_consumer_fixture(source,row,original=True))
        subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
        subprocess.run([str(exe)],check=True)
    return {"host_lp64":"PASS","ubsan":"PASS","negative_original":"NOT APPLICABLE: new bounded API" if yaz else "PASS",
            "consumer_rejection":"PASS","scope":"bounded wire decoder" if yaz else "actual donor consumer region"},text


def platform_fixture(tree,row,original=False):
    s=(tree/row["path"]).read_text()
    mm=row["gbi_header"].startswith("include/PR/")
    types=row["gbi_header"].replace("gbi.h","ultratypes.h")
    header="include/PR/os_message.h" if mm else "include/ultra64/message.h"
    time_header="include/PR/os_time.h" if mm else "include/ultra64/time.h"
    intro=("#define PORT_RGDS_NATIVE 1\n#define _LANGUAGE_C 1\n"
           "#include <stddef.h>\n#include <stdint.h>\n#include <stdio.h>\n#include <stdlib.h>\n"
           "#include <string.h>\n#include <time.h>\n"
           '#include "'+types+'"\n#include "'+header+'"\n')
    if row["test_profile"]=="platform-cooperative-mesg":
        if original:
            start=s.index("void osCreateMesgQueue(")
            end=s.index("/* ------------------------------------------------------------------ */",start)
            region=s[start:end]
        else:
            region=exact_region(s,"/* RGDS native cooperative message queue.","\n#else").rsplit("\n#else",1)[0]
        mt="mtQueue" if mm else "mtqueue"
        full="fullQueue" if mm else "fullqueue"
        setup=r'''
_Static_assert(sizeof(OSMesg)==8,"native message width");
_Static_assert(sizeof(OSMesgQueue)==40,"native queue ABI");
int main(void) {
    OSMesgQueue q={0};
    OSMesg slots[3]={0};
    OSMesg a=(void*)(uintptr_t)UINT64_C(0x100000011);
    OSMesg b=(void*)(uintptr_t)UINT64_C(0x200000022);
    OSMesg c=(void*)(uintptr_t)UINT64_C(0x300000033);
    OSMesg value=(void*)1;
    q.'''+mt+r'''=(OSThread*)(uintptr_t)8;
    q.'''+full+r'''=(OSThread*)(uintptr_t)16;
    osCreateMesgQueue(&q,slots,3);
'''
        if original:
            body=r'''
    (void)b;(void)c;(void)value;
    if(q.'''+mt+r'''==NULL||q.'''+full+r'''==NULL)return 1;
    if(osSendMesg(&q,a,99)!=0)return 2;
    return q.validCount!=1;
}
'''
        else:
            body=r'''
    if(q.'''+mt+r'''||q.'''+full+r'''||q.validCount||q.first||q.msgCount!=3||q.msg!=slots)return 1;
    if(osRecvMesg(&q,&value,OS_MESG_BLOCK)!=-1||value!=(void*)1)return 2;
    if(osSendMesg(&q,a,99)!=-1||q.validCount)return 3;
    if(osSendMesg(&q,a,OS_MESG_NOBLOCK)||osSendMesg(&q,b,OS_MESG_BLOCK))return 4;
    if(osRecvMesg(&q,&value,OS_MESG_NOBLOCK)||value!=a)return 5;
    if(osSendMesg(&q,c,OS_MESG_NOBLOCK)||osJamMesg(&q,a,OS_MESG_NOBLOCK))return 6;
    if(osSendMesg(&q,c,OS_MESG_BLOCK)!=-1||osJamMesg(&q,c,OS_MESG_BLOCK)!=-1||q.validCount!=3)return 7;
    if(osRecvMesg(&q,&value,OS_MESG_NOBLOCK)||value!=a||
       osRecvMesg(&q,&value,OS_MESG_NOBLOCK)||value!=b||
       osRecvMesg(&q,&value,OS_MESG_NOBLOCK)||value!=c)return 8;
    if(osSendMesg(&q,NULL,OS_MESG_NOBLOCK)||osRecvMesg(&q,NULL,OS_MESG_NOBLOCK))return 9;
    if(q.validCount)return 10;
    osCreateMesgQueue(NULL,slots,3);
    osCreateMesgQueue(&q,NULL,3);
    if(q.msgCount||q.msg||osSendMesg(&q,a,0)!=-1)return 11;
    osCreateMesgQueue(&q,slots,-1);
    if(q.msgCount||osRecvMesg(&q,&value,0)!=-1)return 12;
    osCreateMesgQueue(&q,slots,3);
    q.first=3;
    if(osSendMesg(&q,a,0)!=-1||osJamMesg(&q,a,0)!=-1)return 13;
    q.first=0;q.validCount=-1;
    if(osRecvMesg(&q,&value,0)!=-1||osSendMesg(&q,a,0)!=-1)return 14;
    return osSendMesg(NULL,a,0)!=-1;
}
'''
        return (intro+region+"\n"+setup+body).encode()
    intro+='#include "'+time_header+'"\n'
    if original:
        # Preserve the original implementation and fake declaration layout
        # only within this probe; bind the same libc clock using an adapter.
        i=s.index("#ifdef __3DS__\nextern u64 svcGetSystemTick(void);")
        j=s.index("\n\n",s.index("u32 osGetCount(void)",i))
        region=s[i:j]
        adapter=r'''
struct PortTimespec { long tv_sec; long tv_nsec; };
static int PortClock_Legacy(int clk,struct PortTimespec* ts) {
    struct timespec value;
    int rc=clock_gettime(clk,&value);
    if(!rc){ts->tv_sec=value.tv_sec;ts->tv_nsec=value.tv_nsec;}
    return rc;
}
#define clock_gettime PortClock_Legacy
#define PORT_CLOCK_MONOTONIC CLOCK_MONOTONIC
'''
        body=r'''
int main(void) {
    OSTime target=osGetTime()+UINT64_C(0x4000000000000000);
    osSetTime(target);
    return (osGetTime()-target)<UINT64_C(468750000);
}
'''
        return (intro+adapter+region+"\n"+body).encode()
    region=exact_region(s,"/* RGDS native clock:","\n#else").rsplit("\n#else",1)[0]
    body=r'''
_Static_assert(sizeof(OSTime)==8,"native tick ABI");
int main(void) {
    u64 ticks=0;
    struct timespec ts={1,500000000};
    if(!PortClock_FromTimespec(&ts,&ticks)||ticks!=70312500ULL)return 1;
    ts.tv_sec=0;ts.tv_nsec=999999999;
    if(!PortClock_FromTimespec(&ts,&ticks)||ticks!=46874999ULL)return 2;
    ts.tv_nsec=1000000000L;
    if(PortClock_FromTimespec(&ts,&ticks)||PortClock_FromTimespec(NULL,&ticks))return 3;
    ts.tv_nsec=0;ts.tv_sec=-1;
    if(PortClock_FromTimespec(&ts,&ticks)||PortClock_FromTimespec(&ts,NULL))return 4;
    OSTime before=osGetTime();
    u32 raw=osGetCount();
    OSTime target=before+UINT64_C(0x4000000000000000);
    osSetTime(target);
    if(osGetTime()-target>=UINT64_C(468750000))return 5;
    if((u32)(osGetCount()-raw)>=468750000u)return 6;
    osSetTime(UINT64_MAX-100);
    if(osGetTime()-(UINT64_MAX-100)>=UINT64_C(468750000))return 7;
    return 0;
}
'''
    return (intro+region+"\n"+body).encode()


def platform_test(scratch,tree,source,row):
    text=platform_fixture(tree,row)
    p=scratch/"platform.c";exe=scratch/"platform"
    flags=["-std=gnu11","-Wall","-Wextra","-Werror","-O1",
           "-fsanitize=undefined","-fno-sanitize-recover=undefined",
           "-I",str(tree),"-I",str(tree/"include")]
    p.write_bytes(text)
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    # Extract original source, but use converted header ABI for the comparison.
    p.write_bytes(platform_fixture(source,row,original=True))
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    return {"host_lp64":"PASS","ubsan":"PASS","negative_original":"PASS",
            "platform_contract":"PASS","runtime_scheduler":"NOT RUN",
            "scope":"real donor queue or clock region with real native headers"},text


def platform_timer_fixture(tree,row,original=False):
    s=(tree/row["path"]).read_text()
    mm=row["gbi_header"].startswith("include/PR/")
    types=row["gbi_header"].replace("gbi.h","ultratypes.h")
    msg="include/PR/os_message.h" if mm else "include/ultra64/message.h"
    timer="include/PR/os_time.h" if mm else "include/ultra64/time.h"
    intro=("#define PORT_RGDS_NATIVE 1\n#define _LANGUAGE_C 1\n"
           "#include <stdint.h>\n#include <stddef.h>\n#include <stdio.h>\n#include <stdlib.h>\n"
           '#include "'+types+'"\n#include "'+msg+'"\n#include "'+timer+'"\n')
    if original:
        typ="int" if mm else "s32"
        i=s.index(typ+" osSetTimer(")
        j=s.index("\n\n",s.index(typ+" osStopTimer(",i))
        return (intro+s[i:j]+r'''
int main(void) {
    OSTimer timer={0};OSMesgQueue q={0};q.msgCount=1;
    return osSetTimer(&timer,10,0,&q,NULL)!=0 || timer.value!=0 ||
           osStopTimer(&timer)!=0;
}
''').encode()
    queue=exact_region(s,"/* RGDS native cooperative message queue.","\n#else").rsplit("\n#else",1)[0]
    events=exact_region(s,"/* Native event delivery reports queue failures","\n#else").rsplit("\n#else",1)[0]
    timers=exact_region(s,"/* RGDS cooperative timers use the raw monotonic tick domain","\n#else").rsplit("\n#else",1)[0]
    clock=r'''
static u64 fake_ticks;
static u64 TicksNow(void) { return fake_ticks; }
'''
    body=r'''
static int pop(OSMesgQueue* q,OSMesg expected) {
    OSMesg value=NULL;
    return osRecvMesg(q,&value,OS_MESG_NOBLOCK)==0 && value==expected;
}
int main(void) {
    OSTimer timers[PORT_TIMER_CAPACITY+1]={0};
    OSMesgQueue q={0};OSMesg slots[2]={0};
    OSMesg msg=(void*)(uintptr_t)UINT64_C(0x1000000a5);
    osCreateMesgQueue(&q,slots,2);
    fake_ticks=100;
    if(osSetTimer(&timers[0],10,0,&q,msg)||timers[0].value!=10||
       timers[0].mq!=&q||timers[0].msg!=msg)return 1;
    fake_ticks=109;PortShim_PumpTimers();if(q.validCount)return 2;
    fake_ticks=110;PortShim_PumpTimers();if(!pop(&q,msg)||osStopTimer(&timers[0])!=-1)return 3;
    if(osSetTimer(&timers[0],0,5,&q,msg))return 4;
    fake_ticks=126;PortShim_PumpTimers();
    if(!pop(&q,msg)||PortShim_TimerCoalesced()!=2||q.validCount)return 5;
    fake_ticks=129;PortShim_PumpTimers();if(q.validCount)return 6;
    fake_ticks=130;PortShim_PumpTimers();if(!pop(&q,msg))return 7;
    if(osSetTimer(&timers[0],20,0,&q,msg))return 8;
    fake_ticks=135;PortShim_PumpTimers();if(q.validCount)return 9;
    if(osStopTimer(&timers[0])||osStopTimer(&timers[0])!=-1)return 10;
    fake_ticks=UINT64_MAX-3;
    if(osSetTimer(&timers[1],5,0,&q,msg))return 11;
    fake_ticks=0;PortShim_PumpTimers();if(q.validCount)return 12;
    fake_ticks=1;PortShim_PumpTimers();if(!pop(&q,msg))return 13;
    osSetEventMesg(OS_EVENT_VI,&q,msg);
    if(PortShim_TryRaiseEvent(OS_EVENT_VI)||PortShim_TryRaiseEvent(OS_EVENT_VI)||
       PortShim_TryRaiseEvent(OS_EVENT_VI)!=-1||PortShim_EventDrops()!=1)return 14;
    if(osSetTimer(&timers[0],0,0,&q,msg))return 15;
    PortShim_PumpTimers();
    if(PortShim_TimerDrops()!=1||osStopTimer(&timers[0])!=-1||
       !pop(&q,msg)||!pop(&q,msg))return 16;
    osSetEventMesg(OS_EVENT_VI,NULL,NULL);
    if(PortShim_TryRaiseEvent(OS_EVENT_VI)!=-1||PortShim_TryRaiseEvent(OS_NUM_EVENTS)!=-1)return 17;
    if(osSetTimer(NULL,1,0,&q,msg)!=-1||osSetTimer(&timers[0],1,0,NULL,msg)!=-1||
       osSetTimer(&timers[0],UINT64_C(1)<<63,0,&q,msg)!=-1||
       osSetTimer(&timers[0],1,UINT64_C(1)<<63,&q,msg)!=-1)return 18;
    for(size_t i=0;i<PORT_TIMER_CAPACITY;++i)
        if(osSetTimer(&timers[i],100,0,&q,msg))return 19;
    if(osSetTimer(&timers[PORT_TIMER_CAPACITY],100,0,&q,msg)!=-1)return 20;
    if(osSetTimer(&timers[0],200,0,&q,msg)||osStopTimer(&timers[0])||
       osSetTimer(&timers[PORT_TIMER_CAPACITY],100,0,&q,msg))return 21;
    for(size_t i=1;i<=PORT_TIMER_CAPACITY;++i)
        if(osStopTimer(&timers[i]))return 22;
    fake_ticks=1000;PortShim_PumpTimers();
    return q.validCount!=0;
}
'''
    return (intro+queue+"\n"+events+"\n"+clock+timers+"\n"+body).encode()


def platform_timer_test(scratch,tree,source,row):
    text=platform_timer_fixture(tree,row)
    p=scratch/"platform-timers.c";exe=scratch/"platform-timers"
    flags=["-std=gnu11","-Wall","-Wextra","-Werror","-O1",
           "-fsanitize=undefined","-fno-sanitize-recover=undefined",
           "-I",str(tree),"-I",str(tree/"include")]
    p.write_bytes(text)
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    p.write_bytes(platform_timer_fixture(source,row,original=True))
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    return {"host_lp64":"PASS","ubsan":"PASS","negative_original":"PASS",
            "platform_contract":"PASS","runtime_scheduler":"NOT RUN",
            "timer_policy":"one shot; phase-preserving coalesced periodic; nonblocking drop counters",
            "scope":"real timer/event/queue regions with deterministic raw-clock injection"},text


def platform_sleep_fixture(tree,row,original=False):
    mm=row["gbi_header"].startswith("include/PR/")
    if original:
        old=(tree/"port/src/sleep_shim.c").read_text()
        return (r'''
#include <stdint.h>
typedef uint64_t u64;
typedef uint32_t u32;
static u32 last;
static int legacy_sleep(u32 us){last=us;return 0;}
#define usleep legacy_sleep
'''+old.replace('#include "ultra64.h"',"") + r'''
int main(void) {
    Sleep_Msec(UINT32_MAX);
    if(last!=(uint32_t)(UINT32_MAX*1000u))return 1;
    Sleep_Nsec(1);
    return last!=0;
}
''').encode()
    prefix=r'''
#define PORT_RGDS_NATIVE 1
#define _LANGUAGE_C 1
#define F3DEX_GBI_2 1
#define GBI_DOWHILE 1
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <errno.h>
static struct timespec fake_now;
static unsigned waits,pumps,interrupt_once;
static int fake_gettime(clockid_t clk,struct timespec* ts) {
    if(clk!=CLOCK_MONOTONIC)return -1;
    *ts=fake_now;return 0;
}
static int fake_nanosleep(clockid_t clk,int flags,const struct timespec* end,struct timespec* rem) {
    if(clk!=CLOCK_MONOTONIC||flags!=TIMER_ABSTIME||rem!=NULL)abort();
    ++waits;
    if(interrupt_once){interrupt_once=0;return EINTR;}
    fake_now=*end;return 0;
}
void PortShim_PumpTimers(void){++pumps;}
#define clock_gettime fake_gettime
#define clock_nanosleep fake_nanosleep
#include "port/src/sleep_shim.c"
#undef clock_gettime
#undef clock_nanosleep
'''
    if mm:prefix=prefix.replace("#define GBI_DOWHILE 1","#define GBI_DOWHILE 1\n#define F3DEX_GBI_PL 1")
    if mm:prefix+='#include "libc64/sleep.h"\n'
    if row["test_profile"]=="platform-mm-sleep-stubs":
        s=(tree/row["path"]).read_text()
        marker="#if !defined(PORT_RGDS_NATIVE) || !defined(__LP64__) || defined(__3DS__)\n/* usleep: the C library's"
        prefix+=exact_region(s,marker,"\n#endif")+"\n"
    body=r'''
int main(void) {
    uint64_t sec,ns;
    PortSleep_CycleParts(UINT64_MAX,&sec,&ns);
    if(sec!=UINT64_MAX/46875000ULL||ns>=1000000000ULL)return 1;
    PortSleep_CycleParts(46875001,&sec,&ns);
    if(sec!=1||ns!=22)return 2;
    struct timespec wide=PortSleep_Add((struct timespec){1,999999999},0,(uint64_t)UINT32_MAX*1000000u);
    if(wide.tv_sec!=4294969||wide.tv_nsec!=294999999)return 3;
    fake_now=(struct timespec){10,999000000};interrupt_once=1;
    Sleep_Msec(5);
    if(fake_now.tv_sec!=11||fake_now.tv_nsec!=4000000||waits!=4||pumps!=5)return 4;
    Sleep_Nsec(1);
    if(fake_now.tv_nsec!=4000001)return 5;
    Sleep_Cycles(1);
    if(fake_now.tv_nsec!=4000023)return 6;
    Sleep_Usec(0);
    if(fake_now.tv_nsec!=4000023)return 7;
'''
    if mm:body+=r'''
    csleep(1);nsleep(1);usleep(1);msleep(1);sleep(0);
    if(fake_now.tv_nsec!=5001046)return 8;
'''
    return (prefix+body+"    return 0;\n}\n").encode()


def platform_sleep_test(scratch,tree,source,row):
    text=platform_sleep_fixture(tree,row)
    p=scratch/"platform-sleep.c";exe=scratch/"platform-sleep"
    flags=["-std=gnu11","-Werror","-O1","-fsanitize=undefined","-fno-sanitize-recover=undefined",
           "-I",str(tree),"-I",str(tree/"include")]
    p.write_bytes(text)
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    if row["test_profile"]=="platform-mm-sleep-header":
        s=(source/row["path"]).read_text()
        old=exact_region(s,"void csleep(OSTime time);","void sleep(u32 sec);")
        p.write_text("#include <unistd.h>\n#include <stdint.h>\ntypedef uint64_t OSTime;typedef uint32_t u32;\n"+old)
        bad=subprocess.run(["cc",*flags,"-c",str(p),"-o",str(scratch/"old-sleep.o")],
                           capture_output=True,text=True)
        require(bad.returncode!=0 and "conflicting types" in bad.stderr,"original MM sleep ABI conflict not detected")
    elif row["test_profile"]=="platform-mm-sleep-stubs":
        old=(source/row["path"]).read_text()
        old=old[old.index("/* usleep: the C library's"):old.index("\n\nArena malloc_arena;")]
        original=text.decode().replace("int main(void) {",old+"\nint main(void) {",1)
        p.write_text(original)
        bad=subprocess.run(["cc",*flags,str(p),"-o",str(exe)],capture_output=True,text=True)
        require(bad.returncode!=0 and "redefinition" in bad.stderr,"duplicate MM sleep implementations not rejected")
    else:
        p.write_bytes(platform_sleep_fixture(source,row,original=True))
        subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
        subprocess.run([str(exe)],check=True)
    return {"host_lp64":"PASS","ubsan":"PASS","negative_original":"PASS",
            "platform_contract":"PASS","runtime_scheduler":"NOT RUN",
            "scope":"actual sleep API, wide duration arithmetic and deterministic monotonic/EINTR controls"},text


def platform_scheduler_fixture(tree,row,original=False):
    mm=row["gbi_header"].startswith("include/PR/")
    field="msgQ" if mm else "msgQueue"
    prefix=("#define PORT_RGDS_NATIVE 1\n#define _LANGUAGE_C 1\n#define F3DEX_GBI_2 1\n#define GBI_DOWHILE 1\n"+
            ("#define F3DEX_GBI_PL 1\n" if mm else "#define OOT_VERSION 1\n")+
            "#include <stddef.h>\n#include <stdint.h>\n#include <stdlib.h>\n#include <stdio.h>\n")
    if original:
        s=(tree/row["path"]).read_text()
        assertion=exact_region(s,'_Static_assert(sizeof(OSTask) == 64,',';')
        return (prefix+'#include "'+row["gbi_header"].replace("gbi.h","sptask.h")+'"\n'+assertion+"\n").encode()
    s=(tree/"port/src/ultra_shims.c").read_text()
    queue=exact_region(s,"/* RGDS native cooperative message queue.","\n#else").rsplit("\n#else",1)[0]
    return (prefix+r'''
#include "port/src/sched_shim.c"
'''+queue+r'''
Scheduler gScheduler;
static unsigned gfx,audio,swaps,pumps;
static int fail_backend;
static OSTask* expected;
static OSMesgQueue* completion;
static void* expected_frame;
s32 PortRgds_RunGraphicsTask(OSTask* t) {
    if(t!=expected||completion->validCount!=0||
       (uintptr_t)t->t.data_ptr!=UINT64_C(0x100000050))abort();
    ++gfx;
    return fail_backend?-1:0;
}
s32 PortRgds_RunAudioTask(OSTask* t) {
    if(t!=expected||completion->validCount!=0||
       (uintptr_t)t->t.data_ptr!=UINT64_C(0x100000050))abort();
    ++audio;
    return fail_backend?-1:0;
}
void osViSwapBuffer(void* frame) {
    if(frame!=expected_frame||!gfx||completion->validCount)abort();
    ++swaps;
}
void PortShim_PumpTimers(void){++pumps;}
_Static_assert(sizeof(OSTask)>64,"native OSTask must not use 32-bit opaque copy");
_Static_assert(sizeof(((OSTask*)0)->t.data_ptr)==8,"native pointer width");
int main(void) {
    OSMesgQueue q={0};OSMesg slot[1];OSMesg m=NULL;
    completion=&q;osCreateMesgQueue(&q,slot,1);
    Sched_Init(&gScheduler,NULL,0,0,0,NULL);
    if(gScheduler.cmdQueue.msgCount!=8||
       gScheduler.interruptQueue.msgCount!=(s32)(sizeof(gScheduler.interruptMsgBuf)/sizeof(OSMesg)))return 1;
    OSScTask task={0};CfbInfo cfb={0};u16 pixel=0;
    cfb.swapBuffer=&pixel;expected_frame=&pixel;
    task.framebuffer=&cfb;task.flags=OS_SC_SWAPBUFFER;
    task.list.t.type=M_GFXTASK;
    task.list.t.data_ptr=(u64*)(uintptr_t)UINT64_C(0x100000050);
    expected=&task.list;task.'''+field+r'''=&q;task.msg=(void*)(uintptr_t)UINT64_C(0x100000123);
    if(osSendMesg(&gScheduler.cmdQueue,&task,OS_MESG_NOBLOCK))return 2;
    Sched_FlushTaskQueue();
    if(gfx!=1||swaps!=1||audio||pumps!=2||gScheduler.cmdQueue.validCount||
       osRecvMesg(&q,&m,OS_MESG_NOBLOCK)||m!=task.msg)return 3;
    task.flags=0;task.list.t.type=M_AUDTASK;
    if(PortSched_RunTask(&task)||audio!=1||
       osRecvMesg(&q,&m,OS_MESG_NOBLOCK)||m!=task.msg)return 4;
    if(osSendMesg(&q,NULL,0)||PortSched_RunTask(&task)!=-1||audio!=1||
       osRecvMesg(&q,NULL,0))return 5;
    fail_backend=1;
    if(PortSched_RunTask(&task)!=-1||audio!=2||q.validCount)return 6;
    task.list.t.type=99;
    if(PortSched_RunTask(&task)!=-1||PortSched_RunTask(NULL)!=-1||q.validCount)return 7;
    task.list.t.type=M_NULTASK;
    if(PortSched_RunTask(&task)||osRecvMesg(&q,&m,0)||m!=task.msg)return 8;
    task.list.t.type=M_GFXTASK;task.flags=OS_SC_SWAPBUFFER;task.framebuffer=NULL;
    if(PortSched_RunTask(&task)!=-1||gfx!=1||swaps!=1||q.validCount)return 9;
    return 0;
}
''').encode()


def platform_scheduler_test(scratch,tree,source,row):
    text=platform_scheduler_fixture(tree,row)
    p=scratch/"platform-scheduler.c";exe=scratch/"platform-scheduler"
    flags=["-std=gnu11","-Werror","-O1","-fsanitize=undefined","-fno-sanitize-recover=undefined",
           "-I",str(tree),"-I",str(tree/"include")]
    p.write_bytes(text)
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    p.write_bytes(platform_scheduler_fixture(source,row,original=True))
    bad=subprocess.run(["cc",*flags,"-c",str(p),"-o",str(scratch/"old-sched.o")],
                       capture_output=True,text=True)
    require(bad.returncode!=0 and "audio_3ds.c copies OSTask" in bad.stderr,"original task width constraint not detected")
    return {"host_lp64":"PASS","ubsan":"PASS","negative_original":"PASS",
            "platform_contract":"PASS","runtime_scheduler":"NOT RUN",
            "scope":"actual typed scheduler TU, synthetic synchronous backend hooks and real queue functions"},text


def platform_pi_fixture(tree,row,original=False):
    mm=row["gbi_header"].startswith("include/PR/")
    types=row["gbi_header"].replace("gbi.h","ultratypes.h")
    pi="include/PR/os_pi.h" if mm else "include/ultra64/pi.h"
    msg="include/PR/os_message.h" if mm else "include/ultra64/message.h"
    intro=("#define PORT_RGDS_NATIVE 1\n#define _LANGUAGE_C 1\n"
           "#include <stdint.h>\n#include <stddef.h>\n#include <stdlib.h>\n#include <stdio.h>\n#include <string.h>\n"
           '#include "'+types+'"\n#include "'+msg+'"\n#include "'+pi+'"\n')
    s=(tree/row["path"]).read_text()
    if original:
        region=exact_region(s,"s32 osEPiWriteIo(","\n").strip()
        # The old write uses u32 even on MM. Test the original function's
        # behavior under its original signature rather than masking it.
        if mm:
            return (intro+region+"\n").encode()
        return (intro+region+r'''
int main(void) { return osEPiWriteIo(NULL,0,0)!=0; }
''').encode()
    queue=exact_region((tree/"port/src/ultra_shims.c").read_text(),
                        "/* RGDS native cooperative message queue.","\n#else").rsplit("\n#else",1)[0]
    region=exact_region(s,"/* Native PI/AI: separate raw ROM offsets","\n#else").rsplit("\n#else",1)[0]
    body=r'''
static unsigned reads,dmas,saves,rates,fail;
static uintptr_t last;
void PortDma_ReadRomRaw(void* dst,u32 off,u32 size) {
    if(size!=4)abort();
    unsigned char bytes[4]={0x12,0x34,0x45,0x67};memcpy(dst,bytes,4);
    last=off;++reads;
}
s32 DmaMgr_AudioDmaHandler(OSPiHandle* h,OSIoMesg* m,s32 dir) {
    (void)h;if(dir!=OS_READ)abort();++dmas;last=(uintptr_t)m->devAddr;
    if(fail)return -1;
    return m->hdr.retQueue?osSendMesg(m->hdr.retQueue,NULL,0):0;
}
s32 PortRgds_SramTransfer(OSIoMesg* m,s32 dir) {
    if((dir!=OS_READ&&dir!=OS_WRITE)||m->hdr.retQueue->validCount)abort();
    ++saves;last=(uintptr_t)m->devAddr;return fail?-1:0;
}
s32 PortRgds_AudioSetRate(u32 rate) { ++rates;return fail?-1:(s32)(rate-1); }
s32 PortRgds_AudioQueuedFrames(u32* frames) { *frames=fail?UINT32_MAX:123;return 0; }
int main(void) {
    u32 data=0;
    if(osEPiReadIo(NULL,0x1000003c,&data)||last!=0x3c||
       memcmp(&data,"\x12\x34\x45\x67",4))return 1;
    if(osEPiReadIo(NULL,0x3c,&data)||last!=0x3c||reads!=2)return 2;
    if(osEPiReadIo(NULL,0x07fffffd,&data)!=-1||
       osEPiReadIo(NULL,0x08000000,&data)!=-1||
       osEPiReadIo(NULL,0,NULL)!=-1||reads!=2||
       osEPiWriteIo(NULL,0,0)!=-1)return 3;
    OSMesgQueue q={0};OSMesg slot[1];osCreateMesgQueue(&q,slot,1);
    OSIoMesg m={0};m.dramAddr=&data;m.size=4;m.devAddr=0x40;m.hdr.retQueue=&q;
    if(osEPiStartDma(NULL,&m,OS_READ)||last!=0x40||dmas!=1||q.validCount!=1)return 4;
    if(osEPiStartDma(NULL,&m,OS_READ)!=-1||dmas!=1||osRecvMesg(&q,NULL,0))return 5;
    if(osEPiStartDma(NULL,&m,OS_WRITE)!=-1||dmas!=1)return 6;
    m.devAddr=0x08007ffc;
    if(osEPiStartDma(NULL,&m,OS_WRITE)||saves!=1||last!=0x08007ffc||osRecvMesg(&q,NULL,0))return 7;
    m.size=5;
    if(osEPiStartDma(NULL,&m,OS_READ)!=-1||saves!=1||q.validCount)return 8;
    m.size=4;fail=1;
    if(osEPiStartDma(NULL,&m,OS_READ)!=-1||saves!=2||q.validCount)return 9;
    fail=0;m.devAddr=0x10000000;
    if(osEPiStartDma(NULL,&m,OS_READ)!=-1||dmas!=1)return 10;
    m.devAddr=0;m.size=SIZE_MAX;
    if(osEPiStartDma(NULL,&m,OS_READ)!=-1||dmas!=1)return 11;
    if(osAiSetFrequency(32000)!=31999||rates!=1||osAiGetLength()!=492)return 12;
    if(osAiSetFrequency(0)!=-1||osAiSetFrequency(UINT32_MAX)!=-1||rates!=1)return 13;
    fail=1;
    if(osAiSetFrequency(32000)!=-1||rates!=2)return 14;
'''
    if mm:body+=r'''
    if(osEPiReadIo(NULL,UINT64_C(0x10000003c),&data)!=-1||reads!=2)return 15;
    m.devAddr=UINT64_C(0x100000040);m.size=4;
    if(osEPiStartDma(NULL,&m,OS_READ)!=-1||dmas!=1)return 16;
'''
    return (intro+queue+"\n"+region+"\n"+body+"    return 0;\n}\n").encode()


def platform_ai_fixture(tree,row,original=False):
    s=(tree/row["path"]).read_text()
    types=row["gbi_header"].replace("gbi.h","ultratypes.h")
    intro=("#define PORT_RGDS_NATIVE 1\n#define _LANGUAGE_C 1\n"
           "#include <stdint.h>\n#include <stddef.h>\n"
           '#include "'+types+'"\n')
    if original:
        i=s.index("s32 osAiSetNextBuffer(void* buf, u32 size) {")
        region=s[i:s.index("\n}",i)+2]
        # Original N64 register path is compiled against a controlled MMIO
        # recorder, never executed against real addresses.
        adapter=r'''
static unsigned reads,writes;
#define AI_STATUS_REG 1
#define AI_STATUS_FIFO_FULL 1
#define AI_DRAM_ADDR_REG 2
#define AI_LEN_REG 3
#define IO_READ(reg) (++reads,0)
#define IO_WRITE(reg,value) ((void)(value),++writes)
#define OS_K0_TO_PHYSICAL(value) (value)
#define false 0
#define true 1
'''
        body=r'''
int main(void) {
    if(osAiSetNextBuffer((void*)(uintptr_t)0x100000050ULL,16)!=0)return 1;
    return reads!=1||writes!=2;
}
'''
        return (intro+adapter+region+"\n"+body).encode()
    region=exact_region(s,"s32 osAiSetNextBuffer(void* buf,u32 size) {","\n}")
    body=r'''
static unsigned calls;
static s32 result;
s32 PortRgds_AudioSubmit(const s16* pcm,u32 frames) {
    if((uintptr_t)pcm!=UINT64_C(0x100000050)||frames!=4)return -1;
    ++calls;return result;
}
int main(void) {
    void* ptr=(void*)(uintptr_t)UINT64_C(0x100000050);
    if(osAiSetNextBuffer(ptr,16)||calls!=1)return 1;
    result=-1;
    if(osAiSetNextBuffer(ptr,16)!=-1||calls!=2)return 2;
    if(osAiSetNextBuffer(NULL,16)!=-1||osAiSetNextBuffer(ptr,0)!=-1||
       osAiSetNextBuffer((void*)((uintptr_t)ptr+2),16)!=-1||
       osAiSetNextBuffer(ptr,12)!=-1||osAiSetNextBuffer(ptr,0x40008)!=-1||
       osAiSetNextBuffer((void*)(UINTPTR_MAX-7),16)!=-1||calls!=2)return 3;
    return 0;
}
'''
    return (intro+region+"\n"+body).encode()


def platform_pi_ai_test(scratch,tree,source,row):
    pi=row["test_profile"]=="platform-pi-ai-boundary"
    build=platform_pi_fixture if pi else platform_ai_fixture
    text=build(tree,row)
    p=scratch/"platform-pi-ai.c";exe=scratch/"platform-pi-ai"
    flags=["-std=gnu11","-Werror","-O1","-fsanitize=undefined","-fno-sanitize-recover=undefined",
           "-I",str(tree),"-I",str(tree/"include")]
    p.write_bytes(text)
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    p.write_bytes(build(source,row,original=True))
    if pi and row["gbi_header"].startswith("include/PR/"):
        bad=subprocess.run(["cc",*flags,"-c",str(p),"-o",str(scratch/"old-pi.o")],
                           capture_output=True,text=True)
        require(bad.returncode!=0 and "conflicting types" in bad.stderr,"MM original narrow PI signature accepted")
    else:
        # Pointer narrowing is intentionally retained ONLY for old AI control.
        subprocess.run(["cc",*flags,*(["-Wno-error=pointer-to-int-cast"] if not pi else []),
                        str(p),"-o",str(exe)],check=True)
        subprocess.run([str(exe)],check=True)
    return {"host_lp64":"PASS","ubsan":"PASS","negative_original":"PASS",
            "platform_contract":"PASS","runtime_scheduler":"NOT RUN",
            "scope":"actual PI/AI source with typed synthetic backend callbacks; not real PCM or save persistence"},text


def platform_thread_fixture(tree,row,original=False):
    mm=row["gbi_header"].startswith("include/PR/")
    types=row["gbi_header"].replace("gbi.h","ultratypes.h")
    thread="include/PR/os_thread.h" if mm else "include/ultra64/thread.h"
    intro=("#define PORT_RGDS_NATIVE 1\n#define _LANGUAGE_C 1\n"
           "#include <stdint.h>\n#include <stddef.h>\n#include <stdio.h>\n#include <stdlib.h>\n"
           '#include "'+types+'"\n#include "'+thread+'"\n')
    s=(tree/row["path"]).read_text()
    if original:
        a=s.index("static OSThread* sThreads[32];")
        b=s.index("/* ------------------------------------------------------------------ */",a)
        return (intro+s[a:b]+r'''
static void entry(void* p){(void)p;}
int main(void){
    OSThread t={0};t.state=OS_STATE_STOPPED;
    osCreateThread(&t,3,entry,NULL,NULL,10);
    osStartThread(&t);
    return t.state!=OS_STATE_STOPPED;
}
''').encode()
    region=exact_region(s,"/* Native thread ownership boundary.","\n#else").rsplit("\n#else",1)[0]
    body=r'''
static OSThread* owner;
static unsigned seen[7];
static void* arg=(void*)(uintptr_t)UINT64_C(0x100000001);
static void* stack=(void*)(uintptr_t)UINT64_C(0x200000008);
static void entry(void* p){(void)p;abort();}
static void rejected(void* p){(void)p;abort();}
OSThread* PortRgds_CurrentThread(void){return owner;}
s32 PortRgds_ThreadTransition(u32 op,OSThread* t,PortThreadEntry fn,
                              void* p,void* sp,OSId id,OSPri pri) {
    if(op<1||op>6||t==NULL||fn!=entry||p!=arg||sp!=stack||id!=3||pri<0)return -1;
    ++seen[op];return 0;
}
int main(void){
    OSThread t[PORT_THREAD_CAPACITY+1]={0};owner=&t[0];
    if(PortThread_TryCreate(NULL,3,entry,arg,stack,10)!=-1||
       PortThread_TryCreate(owner,3,rejected,arg,stack,10)!=-1||
       owner->state||seen[PORT_THREAD_CREATE])return 1;
    osCreateThread(owner,3,entry,arg,stack,10);
    if(owner->state!=OS_STATE_STOPPED||osGetThreadId(NULL)!=3||
       osGetThreadPri(NULL)!=10||seen[PORT_THREAD_CREATE]!=1)return 2;
    if(PortThread_TryCreate(owner,3,entry,arg,stack,10)!=-1)return 3;
    osStartThread(owner);
    if(owner->state!=OS_STATE_RUNNABLE||seen[PORT_THREAD_START]!=1)return 4;
    osSetThreadPri(NULL,11);osYieldThread();
    if(owner->priority!=11||osGetThreadPri(owner)!=11||
       seen[PORT_THREAD_PRIORITY]!=1||seen[PORT_THREAD_YIELD]!=1)return 5;
    osStopThread(NULL);osStopThread(owner);
    if(owner->state!=OS_STATE_STOPPED||seen[PORT_THREAD_STOP]!=1)return 6;
    for(size_t i=1;i<PORT_THREAD_CAPACITY;++i)
        if(PortThread_TryCreate(&t[i],3,entry,arg,stack,10))return 7;
    if(PortThread_TryCreate(&t[PORT_THREAD_CAPACITY],3,entry,arg,stack,10)!=-1)return 8;
    osDestroyThread(NULL);
    if(PortThread_Find(owner)!=NULL||seen[PORT_THREAD_DESTROY]!=1||
       PortThread_TryCreate(&t[PORT_THREAD_CAPACITY],3,entry,arg,stack,10))return 9;
    for(size_t i=1;i<=PORT_THREAD_CAPACITY;++i)osDestroyThread(&t[i]);
    return seen[PORT_THREAD_DESTROY]!=PORT_THREAD_CAPACITY+1;
}
'''
    return (intro+region+"\n"+body).encode()


def platform_flash_fixture(tree,row,original=False):
    prefix=r'''
#define PORT_RGDS_NATIVE 1
#define _LANGUAGE_C 1
#define F3DEX_GBI_2 1
#define F3DEX_GBI_PL 1
#define GBI_DOWHILE 1
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
'''
    if original:
        s=(tree/row["path"]).read_text()
        region=exact_region(s,"s32 SysFlashrom_Read(void* addr, u32 pageNum, u32 pageCount) {","\n}")
        return (prefix+r'''
#include "sys_flashrom.h"
#include "PR/os_internal_flash.h"
OSMesgQueue sFlashromMesgQueue;
s32 SysFlashrom_IsInit(void){return 1;}
void osInvalDCache(void* p,size_t n){(void)p;(void)n;}
s32 osFlashReadArray(OSIoMesg* m,s32 pri,u32 p,void* a,u32 n,OSMesgQueue* q){
    (void)m;(void)pri;(void)p;(void)a;(void)n;(void)q;return -1;
}
s32 osRecvMesg(OSMesgQueue* q,OSMesg* m,s32 f){(void)q;(void)m;(void)f;return -1;}
'''+region+r'''
int main(void){unsigned char b[128]={0};return SysFlashrom_Read(b,0,1)!=0;}
''').encode()
    return (prefix+r'''
#include "src/code/sys_flashrom.c"
static unsigned char image[FLASH_SIZE];
static unsigned reads,writes,erases,opens,fail;
s32 PortRgds_FlashOpen(void){++opens;return fail?-1:0;}
s32 PortRgds_FlashRead(u32 offset,void* dst,size_t bytes){
    ++reads;if(fail)return -1;
    if(offset>sizeof(image)||bytes>sizeof(image)-offset)abort();
    memcpy(dst,image+offset,bytes);return 0;
}
s32 PortRgds_FlashWriteAtomic(u32 offset,const void* src,size_t bytes){
    ++writes;if(fail)return -1;
    if(offset>sizeof(image)||bytes>sizeof(image)-offset)abort();
    memcpy(image+offset,src,bytes);return 0;
}
s32 PortRgds_FlashErase(u32 offset,size_t bytes){
    ++erases;if(fail)return -1;
    if(offset>sizeof(image)||bytes>sizeof(image)-offset)abort();
    memset(image+offset,0xff,bytes);return 0;
}
s32 osSendMesg(OSMesgQueue* q,OSMesg m,s32 f){(void)q;(void)m;(void)f;return -1;}
int main(void){
    unsigned char b[256],out[256];memset(b,0x35,sizeof(b));memset(out,0xa7,sizeof(out));
    if(SysFlashrom_Read(out,0,1)!=-1||reads||SysFlashrom_AwaitResult()!=-1)return 1;
    fail=1;
    if(SysFlashrom_InitFlash()!=-1||SysFlashrom_IsInit())return 2;
    fail=0;
    if(SysFlashrom_InitFlash()||!SysFlashrom_IsInit()||opens!=2)return 3;
    if(SysFlashrom_Read(out,1023,2)!=-1||SysFlashrom_Read(out,0,0)!=-1||
       SysFlashrom_Read(NULL,0,1)!=-1||reads)return 4;
    if(SysFlashrom_Write(b,1,1)!=-1||SysFlashrom_Write(b,896,129)!=-1||writes)return 5;
    SysFlashrom_WriteAsync(b,128,2);
    if(!SysFlashrom_IsBusy()||writes!=1||SysFlashrom_InitFlash()!=-1||
       SysFlashrom_AwaitResult()||SysFlashrom_IsBusy()||SysFlashrom_AwaitResult()!=-1)return 6;
    if(SysFlashrom_Read(out,128,2)||memcmp(b,out,sizeof(b)))return 7;
    fail=1;memset(out,0xa7,sizeof(out));
    if(SysFlashrom_Read(out,128,2)!=-1||out[0]!=0xa7)return 8;
    SysFlashrom_WriteAsync(out,128,2);
    if(!SysFlashrom_IsBusy()||SysFlashrom_AwaitResult()!=-1||image[128*128]!=0x35)return 9;
    fail=0;
    if(SysFlashrom_EraseSector(1)!=-1||SysFlashrom_EraseSector(1024)!=-1||erases)return 10;
    if(SysFlashrom_EraseSector(128)||erases!=1||image[128*128]!=0xff)return 11;
    SysFlashrom_WriteSync(b,128,2);
    if(SysFlashrom_Read(out,128,2)||memcmp(b,out,sizeof(b)))return 12;
    memset(out,0,128);memset(b,0xff,128);
    if(!SysFlashrom_NeedsToErase(out,b,1)||SysFlashrom_NeedsToErase(b,out,1))return 13;
    return 0;
}
''').encode()


def platform_thread_flash_test(scratch,tree,source,row):
    build=platform_thread_fixture if row["test_profile"]=="platform-thread-boundary" else platform_flash_fixture
    text=build(tree,row)
    p=scratch/"platform-thread-flash.c";exe=scratch/"platform-thread-flash"
    flags=["-std=gnu11","-Werror","-O1","-fsanitize=undefined","-fno-sanitize-recover=undefined",
           "-I",str(tree),"-I",str(tree/"include")]
    p.write_bytes(text)
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    p.write_bytes(build(source,row,original=True))
    subprocess.run(["cc",*flags,str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    return {"host_lp64":"PASS","ubsan":"PASS","negative_original":"PASS",
            "platform_contract":"PASS","runtime_scheduler":"NOT RUN",
            "scope":"actual donor API, native header and synthetic backend; no hardware/runtime acceptance"},text


def rule_test(typedef, scratch, tree, source, row):
    if row["test_profile"] in ("title-mm-math","title-oot-channel") or row["test_profile"].startswith("title-native-"):
        import source_native_decls
        return source_native_decls.check(scratch,tree,source,row)
    if row["test_profile"] in ("title-mm-message-types","title-mm-message-consumer") or row["test_profile"].startswith("title-subs-"):
        import source_message
        return source_message.check(scratch,tree,source,row)
    if row["test_profile"] in ("title-oot-constants","title-oot-icon-vrom","title-mm-segments") or row["test_profile"].startswith("title-abi-"):
        import source_title_abi
        return source_title_abi.check(scratch,tree,source,row)
    if row["test_profile"] in ("platform-thread-boundary","platform-flashrom-boundary"):
        return platform_thread_flash_test(scratch,tree,source,row)
    if row["test_profile"] in ("platform-pi-ai-boundary","platform-ai-native-submit"):
        return platform_pi_ai_test(scratch,tree,source,row)
    if row["test_profile"] in ("platform-native-sleep","platform-mm-sleep-header","platform-mm-sleep-stubs"):
        return platform_sleep_test(scratch,tree,source,row)
    if row["test_profile"]=="platform-typed-scheduler":
        return platform_scheduler_test(scratch,tree,source,row)
    if row["test_profile"]=="platform-cooperative-timers":
        return platform_timer_test(scratch,tree,source,row)
    if row["test_profile"] in ("platform-cooperative-mesg","platform-monotonic-clock"):
        return platform_test(scratch,tree,source,row)
    if row["test_profile"] in ("overlay-native-profile","overlay-kaleido-reset","wire-yaz0-bounded"):
        return native_consumer_test(scratch,tree,source,row)
    if row["test_profile"] in ("overlay-native-statics","overlay-native-load"):
        return overlay_native_test(scratch,tree,source,row)
    if row["test_profile"]=="vrom-map-count":
        return vrom_map_test(scratch,tree,source,row)
    if row["test_profile"]=="host-libc-copy":
        return host_libc_copy_test(scratch,tree,source,row)
    if row["test_profile"]=="dma-request-abi":
        return dma_request_test(scratch,tree,source,row)
    if row["test_profile"]=="dma-vrom-bounds":
        return dma_bounds_test(scratch,tree,source,row)
    if row["test_profile"]=="address-static":
        return static_address_test(scratch,tree,row)
    if row["test_profile"] in ("address-root","address-physical","address-physical-shim","address-s2dex","address-room-bg"):
        return bridge_test(scratch,tree,source,row)
    if row["test_profile"] in ("address-gbi","address-renderer","address-arena"):
        return integrated_address_test(scratch,tree,row)
    if row["test_profile"] in ("host-stdint","address-segmented"):
        return address_rule_test(scratch,tree,source,row)
    if row["test_profile"] in ("matrix-skin","matrix-mm-fast"):
        return extra_matrix_test(scratch,tree,source,row)
    if row["test_profile"] in ("matrix-decode","matrix-game"):
        return pipeline_matrix_test(scratch,tree,source,row)
    if row["test_profile"]=="matrix-gu":
        return matrix_rule_test(scratch,tree,source,row)
    p=scratch/"fixture.c"
    full=row["test_profile"]=="full-gbi"
    scalar=row["test_profile"]=="n64-scalars"
    text=scalar_fixture(row["path"]) if scalar else full_fixture(row["path"],row.get("static_matrix",False)) if full else fixture(typedef)
    p.write_bytes(text)
    exe=scratch/"fixture"
    flags=["-std=gnu11","-Wall","-Wextra","-Werror"]
    if full or scalar:
        flags+=["-Wno-unused-parameter","-Wno-missing-braces"]
        if row.get("static_matrix"):
            flags+=["-fsanitize=undefined","-fno-sanitize-recover=undefined"]
        # The negative control must fail on scalar width, not libc include order.
        negative_flags=["-DRGDS_PROBE_LIBC_FIRST"] if scalar else []
        bad=subprocess.run(["cc",*flags,*negative_flags,"-I",str(source),"-I",str(source/"include"),"-c",str(p),"-o",str(scratch/"bad.o")],
                           text=True,capture_output=True)
        marker="N64 scalar width" if scalar else "Gfx packet stride"
        require(bad.returncode!=0 and marker in bad.stderr,
                "original donor must fail "+marker+"; compiler exit %d:\n%s" % (bad.returncode,bad.stderr))
        p.write_bytes(text)
    subprocess.run(["cc",*flags,"-I",str(tree),"-I",str(tree/"include"),str(p),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
    if scalar:
        subprocess.run(["cc",*flags,"-DRGDS_PROBE_LIBC_FIRST","-I",str(tree),"-I",str(tree/"include"),str(p),"-o",str(exe)],check=True)
        subprocess.run([str(exe)],check=True)
    return {"host_lp64":"PASS","negative_original":"PASS" if full or scalar else "NOT RUN",
            "libc_include_orders":"PASS" if scalar else "NOT APPLICABLE",
            "static_matrix":"PASS" if row.get("static_matrix") else "NOT APPLICABLE",
            "scope":"actual N64 scalar header with hosted LP64 types" if scalar else
            "actual complete GBI header and selected command macros" if full else
            "extracted actual converted TexRect declaration only"},text

def convert(game,workspace,dry_run=False):
    r,rules,lock,source=checked(game,workspace)
    report,changes=plan(r,rules,lock,source)
    require(lock["detected"]["family"]==r["family_hint"], "source family unknown or differs from recipe")
    if dry_run:
        return report
    require(all(x["status"]!="blocked" for x in report["rules"]),"blocked rules: "+json.dumps(report["rules"]))
    dest=workspace/"conversion"
    with tempfile.TemporaryDirectory(prefix=".rgds-convert-",dir=workspace) as td:
        scratch=Path(td)
        stage=scratch/"publish"
        stage.mkdir()
        tree=stage/"tree"
        shutil.copytree(source,tree,symlinks=True)
        diff=[]
        fixture_text=None
        probes={}
        for p,(original,after,typedef) in changes.items():
            (tree/p).write_bytes(after)
            diff.extend(difflib.unified_diff(original.decode().splitlines(True),after.decode().splitlines(True),
                       "a/"+p,"b/"+p))
        # Test the final tree, not a succession of partially converted trees.
        for row in report["rules"]:
            _,_,typedef=changes[row["path"]]
            row["tests"],probe=rule_test(typedef,scratch,tree,source,row)
            name=row["rule"].replace("@","-")+".c"
            probes[name]=probe
            row["probe_source_sha256"]=digest(probe)
            if fixture_text is None:
                fixture_text=probe
        (stage/"probes").mkdir()
        for name,probe in probes.items():
            (stage/"probes"/name).write_bytes(probe)
        report["rule_probes"]={name:digest(probe) for name,probe in probes.items()}
        if "platform.thread-boundary@1" in report["rule_order"]:
            import source_platform
            report["platform_audit"]=source_platform.audit(tree,report["rule_order"])
        require(snapshot(source)==lock["source_manifest"],"original mutated during conversion")
        expected=dict(lock["source_manifest"])
        for path,(_,after,_) in changes.items():
            expected[path]=dict(expected[path],blob=blob(after))
        require(snapshot(tree)==expected,"converted tree contains unexpected changes")
        report["converted_tree"]=tree_oid(expected)
        if "source_graph" in r:
            import source_graph
            report["source_graph"]=source_graph.make_graph(tree,expected,r,report["rules"])
        report["conversion_status"]="converted"
        report["diff_sha256"]=digest("".join(diff).encode())
        report["probe_source_sha256"]=digest(fixture_text) if fixture_text is not None else None
        (stage/"report.json").write_bytes(canonical(report))
        (stage/"conversion.diff").write_text("".join(diff))
        if fixture_text is not None:
            (stage/"probe.c").write_bytes(fixture_text)
        if dest.exists():
            require(dest.is_dir() and not dest.is_symlink() and snapshot(dest/"tree")==expected,
                    "existing converted tree differs")
            require((dest/"probes").is_dir() and not (dest/"probes").is_symlink()
                    and set(p.name for p in (dest/"probes").iterdir())==set(probes),
                    "existing rule probes differ")
            for name in ("report.json","conversion.diff","probe.c",*("probes/"+n for n in sorted(probes))):
                expected_file=stage/name
                actual_file=dest/name
                require(expected_file.exists()==actual_file.exists() and
                        (not expected_file.exists() or (actual_file.is_file() and not actual_file.is_symlink()
                        and actual_file.read_bytes()==expected_file.read_bytes())),
                        "existing output differs: "+name)
        else:
            stage.rename(dest)
    return report

def add_commands(sub):
    p=sub.add_parser("import",help="import pinned source into a new isolated workspace")
    p.add_argument("game")
    p.add_argument("--workspace",required=True,type=Path)
    p.add_argument("--donor",type=Path,help="use an existing local Git object store; verify origin and exact revision")
    p=sub.add_parser("convert",help="convert only reviewed source capabilities")
    p.add_argument("game")
    p.add_argument("--workspace",required=True,type=Path)
    p.add_argument("--dry-run",action="store_true")

def execute(args):
    if args.command=="import":
        return import_source(args.game,args.workspace,args.donor)
    if args.command=="convert":
        return convert(args.game,args.workspace,args.dry_run)
    r,rules,lock,source=checked(args.game,args.workspace)
    return plan(r,rules,lock,source)[0]
