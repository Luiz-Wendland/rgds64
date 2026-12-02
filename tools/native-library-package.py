#!/usr/bin/env python3
"""Build a native renderer library from a pinned recipe and shared SDK."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
from rgds_sdk import sdk_paths

ROOT=Path(__file__).resolve().parent.parent
KEYS=("CMAKE_C_COMPILER","CMAKE_SYSROOT","RG64_GRAPHICS_INCLUDE","RG64_EGL_LIBRARY",
      "RG64_GLES_LIBRARY","RG64_SDL_INCLUDE","RG64_SDL_LIBRARY")
def git(path,*args):
    return subprocess.check_output(["git","-C",str(path),*args],text=True).strip()
def clean(path,expected=None):
    head=git(path,"rev-parse","HEAD")
    if expected and head!=expected:
        raise ValueError("unexpected donor revision: "+head)
    if git(path,"status","--porcelain","--untracked-files=no"):
        raise ValueError("tracked source changes; use a clean checkout")
    return head
def sha(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f,"sha256").hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("recipe",choices=("oot-local",))
    p.add_argument("donor",type=Path)
    p.add_argument("sdk",type=Path)
    p.add_argument("out",type=Path)
    p.add_argument("--jobs",type=int,default=4)
    p.add_argument("--check-only",action="store_true")
    a=p.parse_args()
    donor,sdk,out=(x.resolve() for x in (a.donor,a.sdk,a.out))
    if not 1<=a.jobs<=32:
        p.error("--jobs must be 1..32")
    if out.exists() or any(out==x or out.is_relative_to(x) or x.is_relative_to(out) for x in (ROOT,donor,sdk)):
        p.error("use a fresh isolated output directory")
    cfg=json.loads((ROOT/"ports/native"/(a.recipe+".json")).read_text())
    if cfg["schema"]!=1 or cfg["id"]!=a.recipe:
        raise ValueError("unknown native library recipe")
    revision=clean(ROOT);clean(donor,cfg["donor_commit"])
    values=sdk_paths(sdk,KEYS,make_safe=True)
    provenance=sdk/"provenance.txt"
    if "BananaOS RG DS Plus v0.5.3.6" not in provenance.read_text():
        raise ValueError("unsupported release SDK")
    if Path(subprocess.check_output([str(values["CMAKE_C_COMPILER"]),"-print-sysroot"],text=True).strip()).resolve()!=values["CMAKE_SYSROOT"].resolve():
        raise ValueError("SDK sysroot differs from compiler")
    for k in ("RG64_EGL_LIBRARY","RG64_GLES_LIBRARY","RG64_SDL_LIBRARY"):
        if "AArch64" not in subprocess.check_output(["readelf","-h",str(values[k])],text=True):
            raise ValueError("SDK library is not AArch64: "+k)
    for tool in ("cmake","ninja"):
        if not shutil.which(tool):
            raise ValueError("missing "+tool)
    print("Native recipe and shared BananaOS SDK verified.",flush=True)
    if a.check_only:return 0
    os.umask(0o077);out.mkdir(parents=True,exist_ok=False)
    build=out/"build"
    dirs={sdk/"rootfs/lib",sdk/"rootfs/usr/lib",*(values[k].parent for k in KEYS if k.endswith("_LIBRARY"))}
    link=" ".join("-Wl,-rpath-link,"+str(d) for d in sorted(dirs))
    # Existing prepared SDKs need no modification for the shared target.
    subprocess.run(["cmake","-S",str(ROOT),"-B",str(build),"-G","Ninja",
        "-DCMAKE_BUILD_TYPE=Release","-DCMAKE_TOOLCHAIN_FILE="+str(sdk/"toolchain.cmake"),
        "-DCMAKE_SHARED_LINKER_FLAGS="+link,"-DRG64_OOT_SOURCE="+str(donor),
        "-DRG64_BUILD_SDL2=ON"],check=True)
    subprocess.run(["cmake","--build",str(build),"--target",cfg["cmake_target"],"--parallel",str(a.jobs)],check=True)
    package=out/"package";package.mkdir()
    lib=package/cfg["soname"];shutil.copyfile(build/cfg["soname"],lib)
    subprocess.run([sys.executable,str(ROOT/"tools/audit-native-library.py"),str(lib),"--aarch64"],check=True)
    for name in cfg["headers"]:
        shutil.copyfile(ROOT/"include"/name,package/name)
    shutil.copyfile(provenance,package/"provenance.txt")
    (package/"renderer-commit.txt").write_text(revision+"\n")
    (package/"native-recipe.json").write_text(json.dumps({"recipe":cfg["id"],"renderer":revision,
        "donor":cfg["donor_commit"],"api":cfg["api"],"dobra":cfg["dobra_commit"],"sdk_sha256":sha(provenance)},indent=2)+"\n")
    (package/"SHA256SUMS").write_text("".join(sha(f)+"  "+f.name+"\n" for f in sorted(package.iterdir()) if f.is_file()))
    print("Native library package:",package)
    return 0
if __name__=="__main__":
    try:
        sys.exit(main())
    except (OSError,ValueError,KeyError,subprocess.SubprocessError) as exc:
        print("Native library build:",exc,file=sys.stderr);sys.exit(1)
