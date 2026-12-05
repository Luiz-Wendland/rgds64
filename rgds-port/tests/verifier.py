#!/usr/bin/env python3
"""No ROM or game payload: synthetic ARM64 tests, plus real SDK link on CI."""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("rgds_port", ROOT / "rgds-port.py")
port = importlib.util.module_from_spec(spec)
spec.loader.exec_module(port)
R = port.recipe("sm64")
PY = sys.executable

def run(*args):
    subprocess.run([str(a) for a in args], check=True)

def cli(sdk, *args, ok=True):
    result = subprocess.run([PY, str(ROOT / "rgds-port.py"), "check", "sm64",
                             "--sdk", str(sdk), *map(str, args)], text=True, capture_output=True)
    if (result.returncode == 0) != ok:
        raise AssertionError((args, result.returncode, result.stdout, result.stderr))
    return json.loads(result.stdout) if ok else result.stderr

def make_zip(dest, binary, sdk, *, legacy=False, corrupt=False, extra=None, symlink=False, duplicate=False):
    data = {p: b"fixture only\n" for p in R["files"]}
    data[R["elf"]] = binary.read_bytes()
    hashes = {p: hashlib.sha256(b).hexdigest() for p, b in data.items()}
    if corrupt:
        hashes[R["elf"]] = "0" * 64
    if legacy:
        manifest = {"schema":1, "distribution":"private-local", "files":hashes,
                    "build":{"schema":1,"game":"sm64","donor_commit":R["donor_commit"],
                             "compiler_target":"aarch64-linux-gnu","recipe_sha256":"1"*64,
                             "binary_sha256":hashes[R["elf"]],
                             "sdk_provenance_sha256":port.sha(sdk / "provenance.txt")}}
        name = ".rgds64-package.json"
    else:
        manifest = {"schema":1, "game":"sm64","build_kind":"probe",
                    "source_commit":R["source"]["commit"],"donor_commit":R["donor_commit"],
                    "recipe_sha256":R["recipe_sha256"],
                    "sdk_provenance_sha256":port.sha(sdk / "provenance.txt"),"files":hashes}
        name = "RGDS-PORT.json"
    data[name] = json.dumps(manifest).encode()
    with zipfile.ZipFile(dest, "w") as z:
        for p, content in data.items():
            info = zipfile.ZipInfo(p)
            info.create_system = 3
            mode = stat.S_IFLNK if symlink and p == R["elf"] else stat.S_IFREG
            info.external_attr = (mode | 0o755) << 16
            z.writestr(info, content)
        if extra:
            z.writestr(extra, "not allowed")
        if duplicate:
            z.writestr(R["elf"].upper(), "not allowed")

def synthetic(base, firmware="0.6.0", verify_legacy=True):
    sdk = base / "sdk"
    root = sdk / "rootfs"
    libs = root / "usr/lib"
    libs.mkdir(parents=True)
    (root / "lib").symlink_to("/usr/lib")
    etc = root / "etc/banana"
    etc.mkdir(parents=True)
    (etc / "version").write_text(firmware+"\n")
    (etc / "board").write_text("rgds-plus\n")
    for p in ("headers", "headers/SDL2", "sysroot"):
        (sdk / p).mkdir()
    cc = sdk / "compiler"
    cc.write_text("#!/bin/sh\ncase \"$1\" in\n-dumpmachine) echo aarch64-linux-gnu;;\n-print-sysroot) echo '" + str(sdk / "sysroot") + "';;\n*) exit 2;;\nesac\n")
    cc.chmod(0o755)
    pins = dict(port.ARCHIVES)
    pins["banana-rgds-plus-"+firmware+".update.tar"] = port.RELEASE_HASHES[firmware]
    (sdk / "provenance.txt").write_text("BananaOS RG DS Plus v"+firmware+"; Buildroot 2026.02.3\n" +
                                        "".join(h + "  " + n + "\n" for n, h in pins.items()))
    names = {"RG64_SDL_LIBRARY":"libSDL2-2.0.so.0","RG64_GLES_LIBRARY":"libGLESv2.so.2",
             "RG64_EGL_LIBRARY":"libEGL.so.1"}
    paths = {"CMAKE_C_COMPILER":cc,"CMAKE_SYSROOT":sdk/"sysroot",
             "RG64_GRAPHICS_INCLUDE":sdk/"headers","RG64_SDL_INCLUDE":sdk/"headers/SDL2"}
    paths.update({k:libs/v for k,v in names.items()})
    (sdk / "toolchain.cmake").write_text("".join('set(%s "%s")\n' % (k,v) for k,v in paths.items()))
    src = base / "lib.c"
    src.write_text("int fixture_symbol(void) { return 7; }\n")
    version = base / "versions"
    version.write_text("RGDS_1 { global: fixture_symbol; local: *; };\n")
    clang = ["clang","--target=aarch64-linux-gnu","-fuse-ld=lld","-nostdlib"]
    for name in [*names.values(), "ld-linux-aarch64.so.1"]:
        run(*clang,"-shared","-Wl,-soname,"+name,"-Wl,--version-script="+str(version),
            src,"-o",libs/name)
    prov = sdk/"provenance.txt"
    with prov.open("a") as f:
        for name in names.values():
            f.write(port.sha(libs/name)+"  "+str(libs/name)+"\n")
    main = base/"main.c"
    main.write_text("extern int fixture_symbol(void); void _start(void) { (void)fixture_symbol(); }\n")
    def link(path, *flags):
        run(*clang,main,"-Wl,-e,_start","-Wl,--dynamic-linker="+port.LOADER,"-Wl,--no-as-needed",
            libs/names["RG64_SDL_LIBRARY"],libs/names["RG64_GLES_LIBRARY"],*flags,"-o",path)
    binary = base/"probe"
    link(binary)
    if not verify_legacy:
        return sdk,binary
    old_sdk, _=synthetic(base/"old", "0.5.3.6", False)
    def compatibility(*args,ok=True):
        proc=subprocess.run([PY,str(ROOT/"rgds-port.py"),"compat","mm","--elf",str(binary),
                              *map(str,args)],text=True,capture_output=True)
        assert (proc.returncode==0)==ok,(proc.stdout,proc.stderr)
        return json.loads(proc.stdout) if proc.stdout else proc.stderr
    matrix=compatibility("--sdk",sdk,"--sdk",old_sdk)
    assert matrix["all_static_abi_passed"]
    assert set(matrix["firmware_results"])=={"0.5.3.6","0.6.0"}
    assert all(x["elf"]["sha256"]==port.sha(binary) and x["hardware"]=="NOT RUN"
               for x in matrix["firmware_results"].values())
    assert "duplicate runtime SDK" in compatibility("--sdk",sdk,"--sdk",sdk,ok=False)
    assert cli(old_sdk,"--elf",binary,"--kind","probe","--historical")["sdk"]["historical"]
    bad = base/"bad-loader"
    link(bad,"-Wl,--dynamic-linker=/lib/wrong.so")
    assert "PT_INTERP" in cli(sdk,"--elf",bad,"--kind","probe",ok=False)
    bad = base/"bad-rpath"
    link(bad,"-Wl,-rpath,/tmp/host")
    assert "RPATH" in cli(sdk,"--elf",bad,"--kind","probe",ok=False)
    good = cli(sdk,"--elf",binary,"--kind","probe")
    assert good["elf"]["version_requirements_checked"] >= 1
    old = libs/names["RG64_SDL_LIBRARY"]
    data = old.read_bytes()
    initial_prov = prov.read_text()
    initial_hash = port.sha(old)
    version.write_text("RGDS_2 { global: fixture_symbol; local: *; };\n")
    run(*clang,"-shared","-Wl,-soname,"+old.name,"-Wl,--version-script="+str(version),src,"-o",old)
    assert "SDK DSO digest mismatch" in cli(sdk,"--elf",binary,"--kind","probe",ok=False)
    prov.write_text(initial_prov.replace(initial_hash,port.sha(old)))
    assert "missing symbol version" in cli(sdk,"--elf",binary,"--kind","probe",ok=False)
    old.write_bytes(data)
    prov.write_text(initial_prov)
    assert "known ROM-assisted recipe" in cli(sdk,"--elf",binary,"--kind","rom-free-candidate",ok=False)
    assert "not little-endian AArch64" in cli(sdk,"--elf",Path("/bin/true"),"--kind","probe",ok=False)
    cfg = sdk/"toolchain.cmake"
    original = cfg.read_text()
    cfg.write_text(original.replace(str(sdk/"sysroot"),str(base)))
    assert "outside release environment" in cli(sdk,ok=False)
    cfg.write_text(original)
    prov = sdk/"provenance.txt"
    original = prov.read_text()
    prov.write_text(original.replace(port.ARCHIVES["mesa-25.0.7.tar.xz"],"0"*64))
    assert "provenance mismatch" in cli(sdk,ok=False)
    prov.write_text(original)
    (etc/"board").write_text("wrong-board\n")
    assert "board/release mismatch" in cli(sdk,ok=False)
    (etc/"board").write_text("rgds-plus\n")
    return sdk,binary

def real_sdk(base,sdk,downloads):
    paths = port.sdk_paths(sdk,port.KEYS,make_safe=True)
    source=base/"real.c"
    source.write_text("#include <SDL.h>\n#include <GLES2/gl2.h>\n#include <EGL/egl.h>\nint main(void){SDL_version v; SDL_GetVersion(&v); return glGetError()+eglGetError()+v.major;}\n")
    binary=base/"real-probe"
    run(paths["CMAKE_C_COMPILER"],"-mcpu=cortex-a55","-I"+str(paths["RG64_SDL_INCLUDE"]),
        "-I"+str(paths["RG64_GRAPHICS_INCLUDE"]),source,
        "-Wl,-rpath-link,"+str(sdk/"rootfs/lib"),"-Wl,-rpath-link,"+str(sdk/"rootfs/usr/lib"),
        paths["RG64_SDL_LIBRARY"],paths["RG64_GLES_LIBRARY"],paths["RG64_EGL_LIBRARY"],"-o",binary)
    result=cli(sdk,"--elf",binary,"--kind","probe",*(["--downloads",downloads] if downloads else []))
    assert result["elf"]["version_requirements_checked"] > 0
    return sdk,binary

def zip_cases(base,sdk,binary):
    p=base/"good.zip"
    make_zip(p,binary,sdk)
    result=cli(sdk,"--zip",p)
    assert result["zip"]["build_kind"]=="probe" and not result["zip"]["rom_free_proven"]
    run(PY,ROOT/"rgds-port.py","verify","sm64","--sdk",sdk,"--zip",p)
    p=base/"private.zip"
    make_zip(p,binary,sdk,legacy=True)
    result=cli(sdk,"--zip",p)
    assert result["zip"]["build_kind"]=="rom-assisted" and not result["zip"]["release_allowed"]
    assert result["zip"]["source_identity"]["status"]=="legacy-receipt-unbound-to-source-commit"
    for label,options in [
        ("hash",{"corrupt":True}),("rom",{"extra":"rom.z64"}),("traversal",{"extra":"../escape"}),
        ("symlink",{"symlink":True}),("duplicate",{"duplicate":True}),
        ("state",{"extra":"sm64-gles-menu-exp/state/save.bin"})]:
        p=base/(label+".zip")
        make_zip(p,binary,sdk,**options)
        cli(sdk,"--zip",p,ok=False)
    print("ZIP allowlist, legacy classification, manifest hashes and negative cases passed")

def main():
    ap=argparse.ArgumentParser()
    ap.add_argument("--sdk",type=Path)
    ap.add_argument("--downloads",type=Path)
    args=ap.parse_args()
    with tempfile.TemporaryDirectory(prefix="rgds-port-test-") as td:
        base=Path(td)
        sdk,binary=real_sdk(base,args.sdk.resolve(),args.downloads) if args.sdk else synthetic(base)
        zip_cases(base,sdk,binary)
    print("Real BananaOS SDK ARM64 fixture passed (no execution)" if args.sdk else
          "Synthetic SDK + actual ARM64 ELF fixtures passed (not firmware validation)")

if __name__=="__main__":
    main()
