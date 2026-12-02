"""Shared release-derived SDK path contract for native port recipes."""
import os
from pathlib import Path
import re
import subprocess

RECORD=re.compile(r'^set\(([A-Z0-9_]+) "([^"\r\n]+)"(?:\s[^\r\n]*)?\)$')
def sdk_paths(sdk,keys,make_safe=False):
    sdk=Path(sdk).resolve(strict=True)
    result={}
    for line in (sdk/"toolchain.cmake").read_text().splitlines():
        m=RECORD.fullmatch(line)
        if not m or m[1] not in keys:
            continue
        if m[1] in result:
            raise ValueError("duplicate SDK path "+m[1])
        # Preserve compiler multicall-wrapper names.
        p=Path(os.path.abspath(m[2]))
        if not p.resolve(strict=True).is_relative_to(sdk):
            raise ValueError("SDK path outside release environment: "+str(p))
        if make_safe and not re.fullmatch(r"[/A-Za-z0-9_.+:-]+",str(p)):
            raise ValueError("SDK path incompatible with donor Makefile: "+str(p))
        result[m[1]]=p
    if set(result)!=set(keys):
        raise ValueError("incomplete release-derived SDK config")
    cc=result.get("CMAKE_C_COMPILER")
    if cc and (not os.access(cc,os.X_OK) or not subprocess.check_output([str(cc),"-dumpmachine"],text=True).startswith("aarch64")):
        raise ValueError("compiler is not AArch64")
    return result
