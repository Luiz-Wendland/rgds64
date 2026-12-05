#!/usr/bin/env python3
"""Exercise actual pinned public donor source, not an invented stand-in."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT))
import source_flow as flow

def cli(*args,ok=True):
    p=subprocess.run([sys.executable,str(ROOT/"rgds-port.py"),*map(str,args)],text=True,capture_output=True)
    assert (p.returncode==0)==ok,(p.returncode,p.stdout,p.stderr,args)
    return json.loads(p.stdout) if ok else p.stderr

def main():
    p=argparse.ArgumentParser()
    p.add_argument("--mm",required=True,type=Path)
    p.add_argument("--oot",required=True,type=Path)
    p.add_argument("--sdk",type=Path)
    p.add_argument("--runtime-sdk",type=Path,action="append",default=[])
    p.add_argument("--downloads",type=Path)
    p.add_argument("--report-dir",required=True,type=Path)
    args=p.parse_args()
    args.report_dir.mkdir(parents=True,exist_ok=True)
    subprocess.run([sys.executable,str(ROOT/"tests/platform-census.py")],check=True)
    subprocess.run([sys.executable,str(ROOT/"tests/source-graph.py")],check=True)
    subprocess.run([sys.executable,str(ROOT/"tests/source-prepare.py")],check=True)
    subprocess.run([sys.executable,str(ROOT/"tests/source-link.py")],check=True)
    subprocess.run([sys.executable,str(ROOT/"tests/source-asset-headers.py")],check=True)
    subprocess.run([sys.executable,str(ROOT/"tests/source-geometry-headers.py")],check=True)
    subprocess.run([sys.executable,str(ROOT/"tests/source-selection.py")],check=True)
    with tempfile.TemporaryDirectory(prefix="rgds-conversion-") as td:
        base=Path(td)
        for game,donor in (("mm",args.mm),("oot-reference",args.oot)):
            work=base/game
            r,rh=flow.read_recipe(game)
            _,rule,_=flow.read_rules(r)[0]
            ctx=next(x for x in rule["contexts"] if x["commit"]==r["source"]["commit"])
            original=cli("import",game,"--workspace",work,"--donor",donor)
            assert original["detected"]["family"]=="zelda3ds"
            caps=original["detected"]["capabilities"]
            assert {"citro3d","fast3d.api","dma.vrom"}.issubset(caps),caps
            if game=="mm":
                assert "sdl2" in caps, caps
                assert "gbi.positional-lighting" in caps
            else:
                assert "sdl2" not in caps, caps
            if game=="mm":
                assert "save.flash" in original["detected"]["capabilities"]
            check=cli("check",game,"--workspace",work)
            assert check["rules"][0]["status"]=="applicable"
            assert check["conversion_status"]=="ready" and check["family_status"]=="matched"
            assert check["engine"]==flow.engine_identity()
            locked=work/"lock.json"
            baseline=locked.read_bytes()
            for field in ("engine","target","dependencies","rule_order"):
                modified=json.loads(baseline)
                modified[field]={} if field!="rule_order" else []
                locked.write_text(json.dumps(modified))
                assert "lock mismatch" in cli("check",game,"--workspace",work,ok=False)
            locked.write_bytes(baseline)
            # A valid context for one revision is not transferable by family name alone.
            _,rules,lock,source_dir=flow.checked(game,work)
            wrong=dict(r,source=dict(r["source"],commit="0"*40))
            blocked,_=flow.plan(wrong,rules,lock,source_dir)
            assert blocked["conversion_status"]=="blocked"
            assert blocked["rules"][0]["status"]=="blocked"
            assert "revision" in blocked["rules"][0]["reason"]
            assert check["manual"] and not check["release_allowed"]
            assert cli("convert",game,"--workspace",work,"--dry-run")==check
            assert not (work/"conversion").exists()
            source=work/"source"/ctx["path"]
            before=source.read_bytes()
            status,after,typedef=flow.texrect(before,ctx)
            assert status=="applicable"
            assert flow.texrect(after,ctx)[0]=="already-adapted"
            for bad in (before+b"\n/* changed context */\n",before.replace(b"unsigned long w3;",b"unsigned long x3;",1)):
                try:
                    flow.texrect(bad,ctx)
                except ValueError:
                    pass
                else:
                    raise AssertionError("accepted unsupported source blob")
            bad_fixture=base/(game+"-bad.c")
            bad_fixture.write_bytes(flow.fixture(typedef.replace(b"unsigned int w",b"unsigned long w")))
            failed=subprocess.run(["cc","-std=c11","-c",str(bad_fixture),"-o",str(base/"bad.o")],
                                  capture_output=True,text=True)
            assert failed.returncode!=0 and "wire width" in failed.stderr
            result=cli("convert",game,"--workspace",work)
            assert result["rules"][0]["tests"]["host_lp64"]=="PASS"
            assert result["conversion_status"]=="converted"
            assert result["diff_sha256"]==flow.digest((work/"conversion/conversion.diff").read_bytes())
            assert result["probe_source_sha256"]==flow.digest((work/"conversion/probe.c").read_bytes())
            assert result["rules"][0]["tests"]["negative_original"]=="PASS"
            assert "actual complete GBI header" in result["rules"][0]["tests"]["scope"]
            scalar_row=next(x for x in result["rules"] if x["rule"]=="abi.n64-scalars@1")
            assert scalar_row["tests"]["host_lp64"]=="PASS" and scalar_row["tests"]["negative_original"]=="PASS"
            assert scalar_row["tests"]["libc_include_orders"]=="PASS"
            _,scalar_rule,_=flow.read_rules(r)[1]
            sc=next(x for x in scalar_rule["contexts"] if x["commit"]==r["source"]["commit"])
            sc_before=(work/"source"/sc["path"]).read_bytes()
            status,sc_after,_=flow.contextual(sc_before,sc)
            assert status=="applicable" and flow.contextual(sc_after,sc)[0]=="already-adapted"
            assert (work/"conversion/tree"/sc["path"]).read_bytes()==sc_after
            try:
                flow.contextual(sc_before+b"\n/* divergence */\n",sc)
            except ValueError:
                pass
            else:
                raise AssertionError("accepted divergent scalar header")
            matrix_row=next(x for x in result["rules"] if x["rule"]=="matrix.gu-fixed16@3")
            assert matrix_row["tests"]["host_lp64"]=="PASS"
            assert matrix_row["tests"]["ubsan"]=="PASS" and matrix_row["tests"]["negative_original"]=="PASS"
            _,matrix_rule,_=flow.read_rules(r)[2]
            mc=next(x for x in matrix_rule["contexts"] if x["commit"]==r["source"]["commit"])
            matrix_before=(work/"source"/mc["path"]).read_bytes()
            status,matrix_after,_=flow.contextual(matrix_before,mc)
            assert status=="applicable" and flow.contextual(matrix_after,mc)[0]=="already-adapted"
            assert (work/"conversion/tree"/mc["path"]).read_bytes()==matrix_after
            try:
                flow.contextual(matrix_before+b"\n/* divergence */\n",mc)
            except ValueError:
                pass
            else:
                raise AssertionError("accepted divergent matrix source")
            without_scalar=[rules[0],rules[2]]
            blocked,_=flow.plan(r,without_scalar,lock,source_dir)
            assert blocked["rules"][-1]["status"]=="blocked"
            assert "dependency" in blocked["rules"][-1]["reason"]
            for index, name in ((3,"matrix.renderer-decode@2"),(4,"matrix.game-pack@2")):
                row=next(x for x in result["rules"] if x["rule"]==name)
                assert row["tests"]["host_lp64"]=="PASS" and row["tests"]["ubsan"]=="PASS"
                assert row["tests"]["negative_original"]=="PASS"
                _,rule,_=flow.read_rules(r)[index]
                context=next(x for x in rule["contexts"] if x["commit"]==r["source"]["commit"])
                prior=(work/"source"/context["path"]).read_bytes()
                status,converted,_=flow.contextual(prior,context)
                assert status=="applicable" and flow.contextual(converted,context)[0]=="already-adapted"
                assert flow.blob(converted)==row["after_blob"]
                try:
                    flow.contextual(prior+b"\n/* divergence */\n",context)
                except ValueError:
                    pass
                else:
                    raise AssertionError("accepted divergent matrix source: "+name)
            for index,name in enumerate(r["rules"][5:],5):
                row=next(x for x in result["rules"] if x["rule"]==name)
                profile=row["test_profile"]
                if profile in ("title-oot-constants","title-oot-icon-vrom","title-mm-segments"):
                    assert row["tests"]["host_lp64"]=="PASS" and row["tests"]["negative_original"]=="PASS"
                elif profile in ("title-mm-message-types","title-mm-message-consumer"):
                    assert all(row["tests"][key]=="PASS" for key in ("host_lp64","ubsan","negative_original","message_dependency","missing_payload_rejected"))
                else:
                    assert all(row["tests"][key]=="PASS" for key in ("host_lp64","ubsan"))
                if profile.startswith("title-"):
                    assert row["tests"]["negative_original"]=="PASS"
                elif name.startswith("platform."):
                    assert row["tests"]["platform_contract"]=="PASS"
                    assert row["tests"]["negative_original"]=="PASS"
                    assert row["tests"]["runtime_scheduler"]=="NOT RUN"
                elif name in ("overlay.actor-profile@1","overlay.effect-profile@1","overlay.kaleido-reset@1","wire.yaz0-bounded@1"):
                    assert row["tests"]["consumer_rejection"]=="PASS"
                    if name!="wire.yaz0-bounded@1":
                        assert row["tests"]["negative_original"]=="PASS"
                elif name.startswith("overlay."):
                    assert row["tests"]["overlay_rejection"]=="PASS" and row["tests"]["negative_original"]=="PASS"
                    if name=="overlay.native-statics@1":
                        assert row["tests"]["overlay_rows"]==(617 if game=="mm" else 469)
                        assert row["tests"]["final_link_sections"]=="NOT RUN"
                elif name=="dma.vrom-map-count@1":
                    assert row["tests"]["map_rejection"]=="PASS"
                    assert row["tests"]["map_translation_unit"]=="PASS"
                    audit=row["tests"]["source_map"]
                    assert audit["rows"]==(901 if game=="mm" else 1004)
                    assert audit["intervals"]=="PASS" and audit["linked_native_extent"]=="NOT RUN"
                    assert len(audit["adjusted_bases"])==(0 if game=="mm" else 2)
                elif name.startswith(("abi.host-stdint","address.")):
                    assert row["tests"]["address_rejection"]=="PASS"
                else:
                    assert row["tests"]["negative_original"]=="PASS"
                _,rule,_=flow.read_rules(r)[index]
                context=next(x for x in rule["contexts"] if x["commit"]==r["source"]["commit"])
                prior=(work/"source"/context["path"]).read_bytes()
                active_context=context
                if "after_rule" in context:
                    assert row["after_rule"]==context["after_rule"]
                    _,prefix=flow.plan(r,rules[:index],lock,source_dir)
                    prior=prefix[context["path"]][1]
                    active_context=dict(context,blob=flow.blob(prior))
                    assert row["before_blob"]==flow.blob(prior)
                    blocked,_=flow.plan(r,[x for x in rules[:index+1] if x[0]!=context["after_rule"]],lock,source_dir)
                    assert blocked["rules"][-1]["status"]=="blocked"
                status,converted,_=flow.contextual(prior,active_context)
                assert status=="applicable" and flow.contextual(converted,active_context)[0]=="already-adapted"
                assert flow.blob(converted)==row["after_blob"]
                try:
                    flow.contextual(prior+b"\n/* divergence */\n",active_context)
                except ValueError:
                    pass
                else:
                    raise AssertionError("accepted divergent matrix source: "+name)
            assert result["rules"][0]["tests"]["static_matrix"]=="PASS"
            static_row=next(x for x in result["rules"] if x["rule"]=="address.gbi-static@2")
            assert static_row["tests"]["static_records"]==10
            assert len(result["rule_probes"])==len(r["rules"])
            audit=result["platform_audit"]
            assert audit["source_census"]=="PASS" and audit["hook_source_presence"]=="PASS"
            assert audit["source_files_scanned"]>0 and audit["full_build_selection"]=="NOT RUN"
            assert not audit["release_allowed"] and audit["counts"]["blocking-queue"]["native-candidate"]+audit["counts"]["blocking-queue"]["native-possible"]>0
            assert len(audit["required_native_hooks"])==(12 if game=="mm" else 8)
            graph=result["source_graph"]
            assert graph["source_selection"]=="PASS" and graph["counts"]["candidate"]>100
            assert graph["counts"]["missing-generated"]>100 and graph["counts"]["excluded-native"]>=3
            assert graph["units"]["port/src/3ds_main.c"]["state"]=="excluded-native"
            assert graph["units"]["port/src/dma_shim.c"]["state"]=="candidate"
            assert "-D__3DS__" not in graph["defines"] and "-DPORT_RGDS_NATIVE" in graph["defines"]
            assert graph["linker_symbol_candidates"] and not graph["release_allowed"]
            assert graph["asset_wire_metadata"]["row_count"]==(10 if game=="mm" else 86)
            import source_asset_headers
            header_root, header_receipts = source_asset_headers.generate(work/"conversion/tree",work,graph)
            assert len(header_receipts)==(0 if game=="mm" else 12)
            if game!="mm":
                assert sum(len(x["rows"]) for x in header_receipts.values())==630
                assert sum(r["kind"]=="DList" and r["count"] is None for x in header_receipts.values() for r in x["rows"] if "kind" in r)==92
                assert all(x["payload"]=="BLOCKED" and flow.digest((header_root/path).read_bytes())==x["header_sha256"] for path,x in header_receipts.items())
            assert any(x["id"]=="raw-flash-driver-selection" for x in audit["obligations"])==(game=="mm")
            assert source.read_bytes()==before
            assert result["rules"][0]["after_blob"]==flow.blob(after)
            _,final_changes=flow.plan(r,rules,lock,source_dir)
            assert all((work/"conversion/tree"/path).read_bytes()==value[1] for path,value in final_changes.items())
            assert cli("convert",game,"--workspace",work)==result
            again=base/(game+"-second")
            cli("import",game,"--workspace",again,"--donor",donor)
            assert cli("convert",game,"--workspace",again)==result
            assert (work/"conversion/conversion.diff").read_bytes()==(again/"conversion/conversion.diff").read_bytes()
            source.write_bytes(before+b"\n")
            assert "original source changed" in cli("check",game,"--workspace",work,ok=False)
            source.write_bytes(before)
            if args.sdk:
                sdk=args.sdk.resolve()
                sys.path.insert(0,str(ROOT/"tools"))
                from rgds_sdk import sdk_paths, sdk_release
                cc=sdk_paths(sdk,("CMAKE_C_COMPILER",))["CMAKE_C_COMPILER"]
                elf=base/(game+"-probe")
                subprocess.run([str(cc),"-mcpu=cortex-a55","-std=c11","-Werror",
                                "-I",str(work/"conversion/tree"),"-I",str(work/"conversion/tree/include"),str(work/"conversion/probe.c"),"-o",str(elf)],check=True)
                report=cli("check",game,"--sdk",sdk,"--elf",elf,"--kind","probe",
                           *(["--downloads",args.downloads] if args.downloads else []))
                assert report["build_kind"]=="probe" and not report["rom_free_proven"]
                (args.report_dir/(game+"-probe-abi.json")).write_text(json.dumps(report,indent=2)+"\n")
                built=cli("build",game,"--workspace",work,"--sdk",sdk,"--probe",
                          *(["--downloads",args.downloads] if args.downloads else []))
                assert built["kind"]=="probe" and built["full_game_link"] is False
                assert set(built["rule_probes"])==set(result["rule_probes"])
                assert built["rule_probes"]["address.gbi-static-2.c"]["static_fixups"]["records"]==10
                assert built["renderer_translation_unit"]["status"]=="PASS", (built, (work/"build-probe"/sdk_release(sdk)/"renderer.log").read_text())
                if "dma.vrom-map-count@1" in r["rules"]:
                    assert built["vrom_map_translation_unit"]["status"]=="PASS"
                units=built["platform_translation_units"]
                assert units and all(x["status"]=="PASS" for x in units.values() if x["required"])
                assert units["port/src/sleep_shim.c"]["required"] and units["port/src/sched_shim.c"]["required"]
                if game=="mm":assert units["src/code/sys_flashrom.c"]["required"]
                release=sdk_release(sdk)
                built_dir=work/"build-probe"/release
                assert built["sdk"]["release"]==release and built["sdk"]["selection"]=="registered"
                assert built["probe_elf"]["sha256"]==flow.digest((built_dir/"abi-probe").read_bytes())
                compat_args=["compat",game,"--elf",built_dir/"abi-probe"]
                for runtime_sdk in [sdk,*args.runtime_sdk]:
                    compat_args.extend(["--sdk",runtime_sdk])
                if args.downloads:
                    compat_args.extend(["--downloads",args.downloads])
                compat=cli(*compat_args)
                assert compat["elf_sha256"]==built["probe_elf"]["sha256"]
                assert set(compat["firmware_results"])=={sdk_release(x) for x in [sdk,*args.runtime_sdk]}
                assert all(x["static_abi"]=="PASS" and x["hardware"]=="NOT RUN"
                           and x["elf"]["sha256"]==compat["elf_sha256"] for x in compat["firmware_results"].values())
                assert not compat["release_allowed"]
                (args.report_dir/(game+"-compat.json")).write_text(json.dumps(compat,indent=2)+"\n")
                diag=built["source_graph_diagnostic"]
                detail=json.loads((built_dir/"source-build-graph.json").read_bytes())
                assert diag["status"]=="PASS" and diag["report_sha256"]==flow.digest((built_dir/"source-build-graph.json").read_bytes())
                assert set(detail["units"])=={p for p,v in graph["units"].items() if v["state"]=="candidate"}
                assert diag["candidate_units"]==graph["counts"]["candidate"]==sum(detail["counts"].values())
                assert detail["counts"].get("PASS",0)>0 and detail["symbols"] and not detail["full_game_link"]
                assert diag["asset_table_native_abi"]=="PASS" and diag["firmware_export_libraries"]>=4
                assert detail["asset_wire_receipt"]["rows"]==graph["asset_wire_metadata"]["row_count"]
                assert detail["public_declaration_headers"]==header_receipts
                assert diag["public_declaration_headers"]==len(header_receipts)
                preparation=args.report_dir/(game+"-title-preparation.json")
                subprocess.run([sys.executable,str(ROOT/"source_prepare.py"),
                                "--conversion",str(work/"conversion/report.json"),
                                "--build",str(built_dir/"build-report.json"),
                                "--diagnostic",str(built_dir/"source-build-graph.json"),
                                "--output",str(preparation)],check=True)
                prepared=json.loads(preparation.read_bytes())
                assert prepared["title_link"]=="BLOCKED" and not prepared["release_allowed"]
                assert set(prepared["included"])==set(detail["units"])
                assert prepared["missing_generated"]==detail["missing_generated"]
                assert set(prepared["selection_audit"]["source_units"])==set(graph["units"])
                assert set(prepared["selection_audit"]["missing_asset_sources"])==set(detail["missing_generated"])
                assert len(prepared["selection_audit"]["known_asset_declarations"])==(0 if game=="mm" else 630)
                for name in ("build-report.json","renderer.log","vrom-map.log","source-build-graph.json",*(x["log"] for x in units.values())):
                    (args.report_dir/(game+"-"+name)).write_bytes((built_dir/name).read_bytes())
                for name in built["rule_probes"]:
                    rule_args=list(compat_args)
                    rule_args[3]=built_dir/Path(name).stem
                    rule_compat=cli(*rule_args)
                    assert rule_compat["elf_sha256"]==built["rule_probes"][name]["elf"]["sha256"]
                    assert rule_compat["all_static_abi_passed"]
                    (args.report_dir/(game+"-"+Path(name).stem+"-compat.json")).write_text(json.dumps(rule_compat,indent=2)+"\n")
                alt_args=list(compat_args)
                alt_args[3]=built_dir/"abi.n64-scalars-1-libc-first"
                alt=cli(*alt_args)
                assert alt["elf_sha256"]==built["rule_probes"]["abi.n64-scalars-1.c"]["libc_first_elf"]["sha256"]
                assert alt["all_static_abi_passed"]
                (args.report_dir/(game+"-scalar-libc-first-compat.json")).write_text(json.dumps(alt,indent=2)+"\n")
                print(game+": all scalar widths, native libc include orders and separate ARM64 probes verified")
                print(game+": same ELF ABI checked across "+", ".join(sorted(compat["firmware_results"])))
                print(game+": actual gfx_pc.c compile diagnostic "+built["renderer_translation_unit"]["status"])
            # Reports only; no donor source archive, game executable or ROM data.
            for name in ("report.json","conversion.diff"):
                (args.report_dir/(game+"-"+name)).write_bytes((work/"conversion"/name).read_bytes())
            print(game+": source lock, exact rule, rejected divergent input, LP64 fixture and reproducible tree passed")
if __name__=="__main__":
    main()
