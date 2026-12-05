"""First explicit build stage: audited ABI probe and actual renderer compile diagnostic.

No game link or installable ZIP is implied. Never runs donor code on the build host.
"""
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile
import source_flow as flow
from rgds_sdk import sdk_paths

def sha(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f,"sha256").hexdigest()

def command(argv,cwd=None):
    p=subprocess.run([str(x) for x in argv],cwd=cwd,stdout=subprocess.PIPE,
                     stderr=subprocess.STDOUT,text=True)
    return p.returncode,p.stdout

def build(game,workspace,sdk,verify_elf,verify_sdk,downloads=None):
    r,_,lock,_=flow.checked(game,workspace)
    report=flow.convert(game,workspace)
    tree=workspace/"conversion/tree"
    flow.require(report["converted_tree"]==flow.tree_oid(flow.snapshot(tree)),
                 "converted tree identity mismatch")
    gate_recipe={"sdk":{"selection":"registered"}}
    sdk_receipt=verify_sdk(sdk,gate_recipe,False,downloads)
    paths=sdk_paths(sdk,("CMAKE_C_COMPILER",),make_safe=True)
    cc=paths["CMAKE_C_COMPILER"]
    out=workspace/"build-probe"/sdk_receipt["release"]
    out.parent.mkdir(exist_ok=True)
    flow.require(not out.parent.is_symlink(),"invalid probe output directory")
    # Build in an isolated directory; publish only a complete diagnostic receipt.
    flow.require(not out.exists() and not out.is_symlink(),"probe already exists for selected SDK; use a fresh workspace")
    with tempfile.TemporaryDirectory(prefix=".rgds-build-",dir=workspace) as td:
        stage=Path(td)
        probe=stage/"abi-probe"
        flags=["-mcpu=cortex-a55","-std=gnu11","-Werror","-I",str(tree),"-I",str(tree/"include")]
        rc,log=command([cc,*flags,workspace/"conversion/probe.c","-o",probe])
        flow.require(rc==0,"ABI probe link failed:\n"+log)
        elf=verify_elf(probe,sdk,())
        rule_probes={}
        for name,expected_hash in report["rule_probes"].items():
            src=workspace/"conversion/probes"/name
            flow.require(sha(src)==expected_hash,"rule probe source changed")
            rule_elf=stage/Path(name).stem
            if name=="address.gbi-static-2.c":
                import source_static as st
                static_receipt=st.build_probe(cc,flags,src,rule_elf,stage,183)
                flow.require(static_receipt["records"]==10,"static ARM64 relocation count differs")
            else:
                rc,log=command([cc,*flags,src,"-o",rule_elf])
                flow.require(rc==0,"rule probe link failed "+name+":\n"+log)
            rule_probes[name]={"source_sha256":expected_hash,"elf":verify_elf(rule_elf,sdk,())}
            if name=="address.gbi-static-2.c":
                rule_probes[name]["static_fixups"]=static_receipt
            if name=="abi.n64-scalars-1.c":
                alternate=stage/(Path(name).stem+"-libc-first")
                rc,log=command([cc,*flags,"-DRGDS_PROBE_LIBC_FIRST",src,"-o",alternate])
                flow.require(rc==0,"scalar libc-first probe link failed:\n"+log)
                rule_probes[name]["libc_first_elf"]=verify_elf(alternate,sdk,())
        renderer="port/src/gfx/gfx_pc.c"
        target=tree/renderer
        # Select flags from detected GBI dialect; do not pretend to be 3DS.
        caps=lock["detected"]["capabilities"]
        defines=["-D_LANGUAGE_C","-DGBI_DOWHILE","-DF3DEX_GBI_2"]
        if "address.renderer-consumer@1" in report["rule_order"]:
            defines.append("-DPORT_RGDS_NATIVE")
        if "gbi.positional-lighting" in caps:
            defines.append("-DF3DEX_GBI_PL")
        includes=["port/src/gfx","port/include","port/src","include","src"]
        options=["-mcpu=cortex-a55","-std=gnu11","-O2","-fno-strict-aliasing",
                 "-Werror=implicit-function-declaration","-Werror=incompatible-pointer-types",
                 "-Werror=int-conversion","-Werror=pointer-to-int-cast"]
        for i in includes:
            options.extend(["-I",i])
        obj=stage/"gfx_pc.o"
        rc,diagnostics=command([cc,*options,*defines,"-c",renderer,"-o",obj],cwd=tree)
        # Keep compiler diagnostics, never hide blockers behind a fake object.
        (stage/"renderer.log").write_text(diagnostics)
        actual={"status":"PASS" if rc==0 else "BLOCKED","source":renderer,
                "source_blob":flow.blob(target.read_bytes()),"flags":options+defines,
                "compiler_exit":rc,"log_sha256":sha(stage/"renderer.log"),
                "scope":"one actual converted donor translation unit, not a game link"}
        if rc==0:
            header=command(["readelf","-hW",obj])
            flow.require(header[0]==0 and "AArch64" in header[1] and "REL (" in header[1],
                         "renderer object is not relocatable AArch64")
            actual["object_sha256"]=sha(obj)
        elif obj.exists():
            obj.unlink()
        vrom_actual={"status":"NOT RUN"}
        if "dma.vrom-map-count@1" in report["rule_order"]:
            vrom_source="port/src_gen/vrom_map.c"
            vrom_obj=stage/"vrom-map.o"
            vr,vl=command([cc,*options,*defines,"-c",vrom_source,"-o",vrom_obj],cwd=tree)
            (stage/"vrom-map.log").write_text(vl)
            flow.require(vr==0,"actual native VROM map compile failed:\n"+vl)
            vh=command(["readelf","-hW",vrom_obj])
            flow.require(vh[0]==0 and "AArch64" in vh[1] and "REL (" in vh[1],
                         "VROM map object is not relocatable AArch64")
            vrom_actual={"status":"PASS","source":vrom_source,"source_blob":flow.blob((tree/vrom_source).read_bytes()),
                         "object_sha256":sha(vrom_obj),"log_sha256":sha(stage/"vrom-map.log"),
                         "scope":"actual converted VROM map object; final native storage extent NOT RUN"}
        platform_units={}
        platform_logs=[]
        if "platform_audit" in report:
            # Compile actual transformed TUs separately from fixture hooks.
            # The minimal self-contained units must compile. Remaining large
            # mixed legacy units are diagnostics until their dependency
            # selection is solved; do not mask a failure with a fake object.
            must_compile={"port/src/sleep_shim.c","port/src/sched_shim.c"}
            if game=="mm":must_compile.add("src/code/sys_flashrom.c")
            unit_paths=sorted({x["path"] for x in report["rules"]
                               if x["rule"].startswith("platform.") and x["path"].endswith(".c")})
            unit_flags=flags+defines+["-DOOT_VERSION=1","-O2",
                                     "-Werror=implicit-function-declaration",
                                     "-Werror=incompatible-pointer-types","-Werror=int-conversion"]
            for n,path in enumerate(unit_paths):
                obj=stage/("platform-unit-%02d.o"%n)
                log=stage/("platform-unit-%02d.log"%n)
                rc,diagnostics=command([cc,*unit_flags,"-c",tree/path,"-o",obj])
                log.write_text(diagnostics)
                platform_logs.append(log.name)
                row={"source_blob":flow.blob((tree/path).read_bytes()),
                     "status":"PASS" if rc==0 else "BLOCKED","compiler_exit":rc,
                     "required":path in must_compile,"log":log.name,"log_sha256":sha(log),
                     "scope":"actual native TU compile; no title link or runtime proof"}
                if rc==0:
                    hdr=command(["readelf","-hW",obj])
                    flow.require(hdr[0]==0 and "AArch64" in hdr[1] and "REL (" in hdr[1],
                                 "platform unit not relocatable AArch64")
                    row["object_sha256"]=sha(obj)
                if obj.exists():obj.unlink()
                platform_units[path]=row
                flow.require(rc==0 or path not in must_compile,"required platform TU blocked "+path+":\n"+diagnostics)
        source_graph_receipt={"status":"NOT RUN"}
        if "source_graph" in report:
            import source_diagnose
            result=source_diagnose.diagnose(cc,tree,stage,report["source_graph"],report["platform_audit"]["required_native_hooks"],sdk)
            (stage/"source-build-graph.json").write_bytes(flow.canonical(result))
            source_graph_receipt={"status":result["coverage"],"candidate_units":result["candidate_units"],
                                  "counts":result["counts"],"symbol_counts":result["symbol_counts"],
                                  "missing_generated":len(result["missing_generated"]),
                                  "static_markers_observed":result["static_markers_observed"],
                                  "static_marker_unknown_candidate_units":result["static_marker_unknown_candidate_units"],
                                  "asset_table_native_abi":result["asset_wire_receipt"]["table_native_abi"],
                                  "public_declaration_headers":len(result["public_declaration_headers"]),
                                  "firmware_export_libraries":len(result["firmware_export_libraries"]),
                                  "report_sha256":sha(stage/"source-build-graph.json")}
        receipt={"schema":1,"game":game,"source":r["source"],"converted_tree":report["converted_tree"],
                 "sdk":sdk_receipt,"kind":"probe","object_class":"diagnostic-probe","probe_elf":elf,"rule_probes":rule_probes,
                 "renderer_translation_unit":actual,"vrom_map_translation_unit":vrom_actual,
                 "platform_translation_units":platform_units,"source_graph_diagnostic":source_graph_receipt,"full_game_link":False,
                 "rom_free_proven":False,"release_allowed":False}
        (stage/"build-report.json").write_bytes(flow.canonical(receipt))
        publish=stage/"publish"
        publish.mkdir()
        for name in ("abi-probe","renderer.log","gfx_pc.o","vrom-map.log","vrom-map.o","build-report.json",*(Path(n).stem for n in rule_probes),"abi.n64-scalars-1-libc-first","source-build-graph.json",*platform_logs):
            if (stage/name).exists():
                (stage/name).rename(publish/name)
        publish.rename(out)
    return receipt


def prepare_objects(game,workspace,sdk,selection_path,verify_sdk,destination=None,cache_dir=None,downloads=None,jobs=None,include_runtime=False,runtime_root=None):
    """Prepare incremental, provenance-verified AArch64 ET_REL objects from reviewed selection."""
    import source_link
    import source_object_inputs
    import source_runtime
    r,_,lock,_=flow.checked(game,workspace)
    report=flow.convert(game,workspace)
    tree=workspace/"conversion/tree"
    flow.require(report["converted_tree"]==flow.tree_oid(flow.snapshot(tree)),
                 "converted tree identity mismatch")
    sdk=sdk.resolve(strict=True)
    sdk_receipt=verify_sdk(sdk,{"sdk":{"selection":"registered"}},False,downloads)
    paths=sdk_paths(sdk,("CMAKE_C_COMPILER","RG64_GRAPHICS_INCLUDE","RG64_SDL_INCLUDE"),make_safe=True)
    cc=paths["CMAKE_C_COMPILER"]

    selection_file=Path(selection_path).resolve(strict=True)
    flow.require(selection_file.is_file() and not selection_file.is_symlink(),"invalid selection file")
    selection=json.loads(selection_file.read_bytes())
    flow.require(isinstance(selection,dict) and selection.get("schema")==1,"unsupported selection schema")
    flow.require(selection.get("converted_tree")==report["converted_tree"],"selection converted_tree mismatch")
    units=selection.get("units")
    flow.require(isinstance(units,dict) and bool(units),"selection must contain units")
    included={}
    for path,row in sorted(units.items()):
        flow.require(isinstance(row,dict) and row.get("state") in ("include","exclude"),
                     "invalid selection state for "+str(path))
        if row["state"]=="include":
            blob=row.get("source_blob")
            flow.require(isinstance(blob,str) and len(blob)==40,"missing source_blob for "+str(path))
            included[path]=blob
    flow.require(bool(included),"empty included source selection")

    out_root=(workspace/"build-objects"/sdk_receipt["release"]) if destination is None else Path(destination).absolute()
    probe_dir=(workspace/"build-probe").resolve()
    flow.require(not out_root.is_relative_to(probe_dir),
                 "approved objects must be separated from diagnostic build-probe directory")
    objects_dir=out_root/"objects"
    receipt_path=out_root/"object-preparation.json"
    flow.require(not objects_dir.exists() and not objects_dir.is_symlink(),
                 "approved objects already exist at destination")
    flow.require(not receipt_path.exists() and not receipt_path.is_symlink(),
                 "object preparation receipt already exists at destination")
    out_root.mkdir(parents=True,exist_ok=True)

    resolved_cache=(workspace/".rgds-object-cache") if cache_dir is None else Path(cache_dir)
    if "source_graph" in report:
        graph=report["source_graph"]
        flags=["-mcpu=cortex-a55","-std=gnu11","-O0","-fno-common","-fno-strict-aliasing",
               "-funsigned-char","-Werror=implicit-function-declaration",
               "-Werror=incompatible-pointer-types","-Werror=int-conversion",
               "-Werror=pointer-to-int-cast","-Werror=int-to-pointer-cast"]
        flags+=list(graph["defines"])
        for inc in graph["include_dirs"]:
            flags+=["-I",inc]
    else:
        caps=lock["detected"]["capabilities"]
        flags=["-mcpu=cortex-a55","-std=gnu11","-O2","-fno-strict-aliasing",
               "-Werror=implicit-function-declaration","-Werror=incompatible-pointer-types",
               "-Werror=int-conversion","-Werror=pointer-to-int-cast",
               "-D_LANGUAGE_C","-DGBI_DOWHILE","-DF3DEX_GBI_2"]
        if "address.renderer-consumer@1" in report["rule_order"]:
            flags.append("-DPORT_RGDS_NATIVE")
        if "gbi.positional-lighting" in caps:
            flags.append("-DF3DEX_GBI_PL")
        for inc in ("port/src/gfx","port/include","port/src","include","src"):
            flags+=["-I",inc]
    flags+=["-isystem",str(paths["RG64_GRAPHICS_INCLUDE"].resolve()),
            "-isystem",str(paths["RG64_SDL_INCLUDE"].resolve())]

    approved_inputs={"source":source_object_inputs.manifest(tree)}
    approved_inputs.update(source_object_inputs.sdk_inputs(sdk))
    stats={}
    sdk_id={"release":sdk_receipt["release"],"provenance_sha256":sdk_receipt["provenance_sha256"]}
    rules_id={"converted_tree":report["converted_tree"],"rule_order":report["rule_order"]}

    runtime_meta=None
    if include_runtime:
        flow.require(all(not name.startswith(source_runtime.RUNTIME_UNIT_PREFIX) for name in included),
                     "selection unit collides with runtime prefix")
        rt_root,rt_files,_=source_runtime.runtime_manifest(runtime_root)
        flags+=["-isystem",str((rt_root/"include").resolve())]
        approved_inputs["runtime"]=(rt_root,rt_files)

    with tempfile.TemporaryDirectory(prefix=".rgds-gen-headers-",dir=out_root) as td:
        stage=Path(td)
        header_receipts={}
        if "source_graph" in report:
            import source_asset_headers
            header_root,header_receipts=source_asset_headers.generate(tree,stage,report["source_graph"])
            if header_root is not None:
                flags+=["-I",str(header_root.resolve())]
                approved_inputs["generated"]=source_object_inputs.manifest(header_root)
        if not include_runtime:
            rows=source_link.compile_units(
                [cc],tree,included,objects_dir,flags,approved_inputs,
                cache_dir=resolved_cache,sdk_id=sdk_id,rules_id=rules_id,stats=stats,jobs=jobs,
            )
        else:
            donor_dir=stage/"donor-objects"
            rt_dir=stage/"runtime-objects"
            merged_dir=stage/"merged-objects"
            donor_rows=source_link.compile_units(
                [cc],tree,included,donor_dir,flags,approved_inputs,
                cache_dir=resolved_cache,sdk_id=sdk_id,rules_id=rules_id,stats=stats,jobs=jobs,
            )
            rt_rows,runtime_meta=source_runtime.compile_runtime(
                [cc],rt_dir,sdk,runtime_root=runtime_root,cache_dir=resolved_cache,sdk_id=sdk_id,jobs=jobs,
            )
            merged_dir.mkdir()
            combined={}
            for k,v in donor_rows.items():
                combined[k]=(donor_dir,v)
            for k,v in rt_rows.items():
                combined[source_runtime.RUNTIME_UNIT_PREFIX+k]=(rt_dir,v)
            rows={}
            for index,(unit_name,(src_dir,row)) in enumerate(sorted(combined.items())):
                new_obj="%05d.o"%index
                (src_dir/row["object"]).rename(merged_dir/new_obj)
                new_row=dict(row)
                new_row["object"]=new_obj
                rows[unit_name]=new_row
            merged_dir.rename(objects_dir)
            rt_stats=runtime_meta["cache"]
            stats={
                "donor":dict(stats),
                "runtime":dict(rt_stats),
                "hits":stats["hits"]+rt_stats["hits"],
                "misses":stats["misses"]+rt_stats["misses"],
                "total":stats["total"]+rt_stats["total"],
                "jobs":stats["jobs"],
                "reused_units":stats["reused_units"]+[source_runtime.RUNTIME_UNIT_PREFIX+u for u in rt_stats["reused_units"]],
                "compiled_units":stats["compiled_units"]+[source_runtime.RUNTIME_UNIT_PREFIX+u for u in rt_stats["compiled_units"]],
            }
            runtime_meta["providers"]=source_runtime.provider_accounting(
                included.keys(),report.get("rule_order"),include_runtime=True
            )

    receipt={
        "schema":1,
        "kind":"approved-objects",
        "object_class":"approved",
        "diagnostic_objects_separated":True,
        "game":game,
        "source":r["source"],
        "converted_tree":report["converted_tree"],
        "rule_order":report["rule_order"],
        "sdk":sdk_receipt,
        "flags":flags,
        "public_declaration_headers":header_receipts,
        "cache":stats,
        "units":rows,
        "static_records_total":sum(row["static_records"] for row in rows.values()),
        "objects_dir":str(objects_dir),
        "full_game_link":False,
        "rom_free_proven":False,
        "release_allowed":False,
    }
    if runtime_meta is not None:
        receipt["runtime"]=runtime_meta
    receipt_path.write_bytes(flow.canonical(receipt))
    return receipt


def link_candidate(game,workspace,sdk,preparation_path,verify_elf,verify_sdk,destination=None,downloads=None):
    """Link approved prepared objects into a non-PIE AArch64 ET_EXEC candidate ELF."""
    import source_link
    r,_,_,_=flow.checked(game,workspace)
    report=flow.convert(game,workspace)
    sdk=sdk.resolve(strict=True)
    sdk_receipt=verify_sdk(sdk,{"sdk":{"selection":"registered"}},False,downloads)
    paths=sdk_paths(sdk,("CMAKE_C_COMPILER",),make_safe=True)
    cc=paths["CMAKE_C_COMPILER"]

    prep_file=Path(preparation_path).resolve(strict=True)
    flow.require(prep_file.is_file() and not prep_file.is_symlink(),"invalid object preparation receipt")
    prep=json.loads(prep_file.read_bytes())
    flow.require(prep.get("schema")==1 and prep.get("kind")=="approved-objects","invalid preparation receipt kind")
    flow.require(prep.get("game")==game,"preparation game mismatch")
    flow.require(prep.get("converted_tree")==report["converted_tree"],"preparation converted_tree mismatch")
    flow.require(prep.get("sdk",{}).get("release")==sdk_receipt["release"],"preparation SDK release mismatch")
    flow.require(prep.get("sdk",{}).get("provenance_sha256")==sdk_receipt["provenance_sha256"],
                 "preparation SDK provenance mismatch")

    out_elf=(workspace/"build-objects"/sdk_receipt["release"]/"candidate.elf") if destination is None else Path(destination).absolute()
    probe_dir=(workspace/"build-probe").resolve()
    flow.require(not out_elf.is_relative_to(probe_dir),
                 "linked candidate must be separated from diagnostic build-probe directory")
    out_elf.parent.mkdir(parents=True,exist_ok=True)
    receipt_path=out_elf.parent/"link-receipt.json"
    flow.require(not receipt_path.exists() and not receipt_path.is_symlink(),
                 "link receipt already exists at destination")

    link_flags=[
        "-Wl,-Ttext-segment=0x20000000",
        "-Wl,-rpath-link,"+str((sdk/"rootfs/lib").resolve()),
        "-Wl,-rpath-link,"+str((sdk/"rootfs/usr/lib").resolve()),
    ]
    linked=source_link.link_from_preparation(
        [cc],prep_file,out_elf,link_flags,
        audit=lambda elf:verify_elf(elf,sdk,()),
    )
    receipt={
        "schema":1,
        "kind":"candidate-link",
        "game":game,
        "source":r["source"],
        "converted_tree":report["converted_tree"],
        "sdk":sdk_receipt,
        "preparation_sha256":sha(prep_file),
        "elf_path":str(out_elf),
        "link":linked,
        "full_game_link":False,
        "rom_free_proven":False,
        "release_allowed":False,
    }
    if "runtime" in prep:
        receipt["runtime"]=prep["runtime"]
    receipt_path.write_bytes(flow.canonical(receipt))
    return receipt
