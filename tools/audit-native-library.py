#!/usr/bin/env python3
"""Audit the portable local DSO boundary, not game boot or GPU performance."""
import argparse
from pathlib import Path
import re
import subprocess

EXPORTS={
    "rg64_oot_local_"+x for x in ("start","task","task_stats","present","sync","invalidate","depth","vi",
                                  "ui","menu","task_fi","menu_fps","touch_action","get_stats","failed","quit_requested","stop","destroy")
}
def readelf(flag,path):
    return subprocess.check_output(["readelf","-W",flag,str(path)],text=True)
def audit(path,aarch64=False):
    header=readelf("-h",path)
    if not re.search(r"Class:\s+ELF64\b",header) or not re.search(r"Type:\s+DYN\b",header):
        raise ValueError("expected ELF64 shared library")
    if aarch64 and not re.search(r"Machine:\s+AArch64\b",header):
        raise ValueError("expected AArch64 local renderer")
    exported=set()
    for line in readelf("--dyn-syms",path).splitlines():
        words=line.split()
        if len(words)<8 or not re.fullmatch(r"\d+:",words[0]):
            continue
        if words[4] not in ("GLOBAL","WEAK") or words[6]=="UND":
            continue
        name=words[7].split("@",1)[0]
        if words[6]=="ABS" and name in ("RGDS64_LOCAL_1","RGDS64_LOCAL_2","RGDS64_LOCAL_3","RGDS64_LOCAL_4"):
            continue
        version="RGDS64_LOCAL_4" if name=="rg64_oot_local_touch_action" else "RGDS64_LOCAL_3" if name in ("rg64_oot_local_task_fi","rg64_oot_local_menu_fps") else "RGDS64_LOCAL_2" if name=="rg64_oot_local_menu" else "RGDS64_LOCAL_1"
        if words[7]!=name+"@@"+version:
            raise ValueError("wrong native symbol version: "+words[7])
        exported.add(name)
    if exported!=EXPORTS:
        raise ValueError(f"unexpected ABI: missing={sorted(EXPORTS-exported)} extra={sorted(exported-EXPORTS)}")
    dynamic=readelf("-d",path)
    if re.search(r"\((?:RPATH|RUNPATH|TEXTREL)\)",dynamic):
        raise ValueError("DSO embeds a search path or text relocation")
    if not re.search(r"\(SONAME\).*\[librgds64-oot-local\.so\.1\]",dynamic):
        raise ValueError("missing stable local ABI SONAME")
    return sorted(exported)

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("library",type=Path)
    p.add_argument("--aarch64",action="store_true")
    a=p.parse_args()
    print("Local renderer DSO ABI passed:",len(audit(a.library,a.aarch64)),"exports")
