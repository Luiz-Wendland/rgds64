"""Cross-compile diagnostic graph: all present candidate source units.

Never run donor Makefiles, generators, target executables or fake stubs.
Compile only in temporary storage and retain reports, not title objects.
A successful object is evidence for its own TU, never for whole-game link.
"""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import os
from pathlib import Path
import re
import shlex
import struct
import subprocess
import tempfile

import source_static

def digest(b):return hashlib.sha256(b).hexdigest()
def invoke(argv,cwd,timeout=90):
    try:
        p=subprocess.run([str(a) for a in argv],cwd=cwd,stdout=subprocess.PIPE,
                         stderr=subprocess.PIPE,timeout=timeout,env=dict(os.environ,LC_ALL="C"))
        return p.returncode,p.stdout,p.stderr
    except subprocess.TimeoutExpired as e:
        return 124,e.stdout or b"", (e.stderr or b"")+b"\nrgds-port: compiler timeout\n"
def symbols(data):
    result=[]
    # readelf -Ws --wide, single relocatable object symbol table. Only
    # external/global/weak definitions and references participate.
    for line in data.decode(errors="replace").splitlines():
        row=line.strip().split(None,7)
        if len(row)!=8 or not re.fullmatch(r"\d+:",row[0]):continue
        _,value,size,typ,bind,vis,ndx,name=row
        if bind not in ("GLOBAL","WEAK","UNIQUE","GNU_UNIQUE") or typ in ("FILE","SECTION"):continue
        if not name or any(c.isspace() for c in name):continue
        if ndx=="UND":role="undefined"
        elif ndx=="COM":role="common"
        elif ndx=="ABS" or ndx.isdigit():role="definition"
        else:continue
        result.append({"name":name,"binding":bind,"role":role,"type":typ})
    return sorted(result,key=lambda x:(x["name"],x["role"],x["binding"],x["type"]))
def dependency_paths(dep,tree):
    text=dep.read_text().replace("\\\n"," ")
    if not text.startswith("unit:"):raise ValueError("unexpected compiler dependency target")
    local=[];outside=[]
    for item in shlex.split(text[5:]):
        p=Path(item)
        if not p.is_absolute():p=tree/p
        try:local.append(p.resolve().relative_to(tree.resolve()).as_posix())
        except ValueError:outside.append(item)
    return sorted(set(local)),sorted(set(outside))
def reason(log,phase,rc):
    if rc==124:return "timeout"
    if re.search(r"fatal error: .*: No such file or directory",log):return "missing-header"
    if phase=="lower":return "static-marker-unsupported"
    if re.search(r"pointer-to-int-cast|int-to-pointer-cast|cast from pointer to integer of different size|cast to pointer from integer of different size",log):
        return "pointer-width"
    if re.search(r"incompatible pointer|conflicting types|implicit declaration|int-conversion|incompatible-pointer-types",log):
        return "abi-or-declaration"
    if re.search(r"unknown type name|undeclared|has no member named",log):return "type-or-symbol-declaration"
    if re.search(r"unknown mnemonic|unknown register|invalid operands|unrecognized instruction",log):return "assembly"
    return "compiler-diagnostic"
def analyze_unit(cc,tree,stage,path,row,flags):
    report={"source_blob":row["source_blob"],"origin":row["origin"],"status":"BLOCKED",
            "preprocess":"NOT RUN","static_markers":"UNKNOWN","marker_lowering":"NOT RUN",
            "compile":"NOT RUN","dependencies":[],"outside_dependencies":[],"symbols":[]}
    with tempfile.TemporaryDirectory(prefix="tu-",dir=stage) as td:
        w=Path(td);dep=w/"unit.d";obj=w/"unit.o";src=tree/path
        all_logs=[]
        def log(phase,err):
            if err:
                # Never publish the preprocessed source or an object. Keep
                # diagnostic text bounded; bind all bytes by digest.
                all_logs.append((phase,err))
        def done(phase,rc):
            data=b"\n".join(p.encode()+b":\n"+v for p,v in all_logs)
            message=data.decode(errors="replace").replace(str(tree)+"/","").replace(str(w)+"/","<scratch>/")
            report["diagnostic_sha256"]=digest(data)
            report["diagnostic_truncated"]=len(message)>24000
            report["diagnostic"]=message[:20000]+("\n... truncated ...\n"+message[-4000:] if len(message)>24000 else message[20000:])
            report["phase"]=phase;report["compiler_exit"]=rc
            report["reason"]=reason(message,phase,rc) if rc else None
            if rc:
                report["missing_headers"]=sorted(set(re.findall(r"fatal error: ([^:\n]+): No such file or directory",message)))
            return report
        if src.is_symlink() or not src.is_file():raise ValueError("candidate source missing: "+path)
        rc,pre,err=invoke([cc,*flags,"-E","-MMD","-MF",dep,"-MT","unit",path],tree)
        log("preprocess",err)
        if rc:
            report["preprocess"]="BLOCKED"
            return done("preprocess",rc)
        report["preprocess"]="PASS"
        report["dependencies"],report["outside_dependencies"]=dependency_paths(dep,tree)
        count=len(re.findall(rb"\brgds_static_word_record\s*\(",pre))
        report["static_markers"]=count
        if count:
            # A clean preprocessed token stream is needed for static lowering;
            # line directives in initializers cannot be safely reinterpreted.
            rc,pre,err=invoke([cc,*flags,"-E","-P",path],tree)
            log("marker-preprocess",err)
            if rc:return done("marker-preprocess",rc)
            try:
                lowered,records=source_static.lower(pre.decode())
                if records!=count:raise ValueError("marker count differs between preprocessing and lowering")
            except (ValueError,UnicodeError) as exc:
                log("lower",str(exc).encode())
                report["marker_lowering"]="BLOCKED"
                return done("lower",1)
            report["marker_lowering"]="PASS"
            report["lowered_records"]=records
            unit=w/"lowered.i";unit.write_text(lowered)
            compile_input=unit
        else:
            report["marker_lowering"]="NOT NEEDED"
            unit=w/"unit.i";unit.write_bytes(pre)
            compile_input=unit
        # No Makefile compile options copied blindly: use the controlled
        # native diagnostic flags and preserve real compiler failures.
        rc,_,err=invoke([cc,*flags,"-c",compile_input,"-o",obj],tree)
        log("compile",err)
        if rc:
            report["compile"]="BLOCKED"
            return done("compile",rc)
        with obj.open("rb") as f:hdr=f.read(64)
        if len(hdr)!=64 or hdr[:7]!=b"\x7fELF\x02\x01\x01" or struct.unpack_from("<HH",hdr,16)!=(1,183):
            raise ValueError("compiler did not produce AArch64 ET_REL: "+path)
        rc,raw,err=invoke(["readelf","-Ws","--wide",obj],tree)
        if rc:raise ValueError("readelf symbol census failed: "+path)
        report["symbols"]=symbols(raw)
        report["compile"]="PASS";report["status"]="PASS"
        return done("compile",0)
def attribute(units,ld,required):
    providers={};consumers={}
    for path,row in sorted(units.items()):
        if row["status"]!="PASS":continue
        for sym in row["symbols"]:
            table=consumers if sym["role"]=="undefined" else providers
            table.setdefault(sym["name"],[]).append({"unit":path,"binding":sym["binding"],"role":sym["role"]})
    result={}
    for name,refs in sorted(consumers.items()):
        defs=providers.get(name,[])
        strong=[x for x in defs if x["binding"]!="WEAK" and x["role"]=="definition"]
        if len(strong)>1:kind="duplicate-strong-candidate"
        elif defs:kind="object-provider-candidate"
        elif name in required:kind="required-runtime-hook"
        elif name in ld:kind="donor-linker-metadata-candidate"
        elif all(x["binding"]=="WEAK" for x in refs):kind="weak-undefined"
        else:kind="unattributed-undefined"
        result[name]={"classification":kind,"consumers":refs,"object_providers":defs,
                      "linker_candidates":ld.get(name,[])}
    duplicates={name:defs for name,defs in sorted(providers.items())
                if len([x for x in defs if x["binding"]!="WEAK" and x["role"]=="definition"])>1}
    return result,duplicates
def diagnose(cc,tree,stage,graph,required):
    work=sorted((p,r) for p,r in graph["units"].items() if r["state"]=="candidate")
    if not work:raise ValueError("empty candidate build graph")
    flags=["-mcpu=cortex-a55","-std=gnu11","-O0","-fno-common","-fno-strict-aliasing",
           "-funsigned-char","-fno-pie","-fno-lto","-fmax-errors=8","-fdiagnostics-color=never",
           "-Werror=implicit-function-declaration","-Werror=incompatible-pointer-types",
           "-Werror=int-conversion","-Werror=pointer-to-int-cast","-Werror=int-to-pointer-cast"]
    flags+=graph["defines"]
    for path in graph["include_dirs"]:flags+=["-I",path]
    def task(item):
        p,r=item
        return p,analyze_unit(cc,tree,stage,p,r,flags)
    with ThreadPoolExecutor(max_workers=min(4,os.cpu_count() or 1)) as pool:
        units=dict(pool.map(task,work))
    if set(units)!=set(p for p,_ in work):raise ValueError("incomplete diagnostic coverage")
    attributed,duplicates=attribute(units,graph["linker_symbol_candidates"],set(required))
    counts={};markers=0;unknown=0
    for r in units.values():
        k="PASS" if r["status"]=="PASS" else r["reason"]
        counts[k]=counts.get(k,0)+1
        if isinstance(r["static_markers"],int):markers+=r["static_markers"]
        else:unknown+=1
    symbol_counts={}
    for r in attributed.values():
        k=r["classification"];symbol_counts[k]=symbol_counts.get(k,0)+1
    # Coverage is an acceptance gate. Failing units are not compiled
    # successes; missing generated units have UNKNOWN marker counts.
    return {"schema":1,"coverage":"PASS","candidate_units":len(work),"flags":flags,
            "counts":counts,"units":units,"missing_generated":sorted(p for p,r in graph["units"].items() if r["state"]=="missing-generated"),
            "static_markers_observed":markers,"static_marker_unknown_candidate_units":unknown,
            "symbols":attributed,"symbol_counts":symbol_counts,"duplicate_strong_candidates":duplicates,
            "full_game_link":False,"release_allowed":False,
            "scope":"actual native SDK preprocessing and compilation of all present candidate C units; no ROM generation, SDK runtime resolution, or game link"}
