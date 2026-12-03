"""Shared release-derived SDK path contract for native port recipes."""
import os
from pathlib import Path
import re
import subprocess

RELEASE_HASHES={
    "0.5.3.6":"b5320bcc65b3fc2726d308db8a95e544cc705f074c4e593dc1b08d1c4e2d4689",
    "0.6.0":"fcbaaff771f76364ffe3042ffdaffca75da243eccb18a5051fe58330bc0e7569",
}

def sdk_release(sdk):
    """Recognize only the two pinned release manifests, not a version substring."""
    lines=(Path(sdk)/"provenance.txt").read_text().splitlines()
    if not lines:
        raise ValueError("empty SDK provenance")
    for version, expected in RELEASE_HASHES.items():
        if lines[0] != f"BananaOS RG DS Plus v{version}; Buildroot 2026.02.3":
            continue
        archive=f"banana-rgds-plus-{version}.update.tar"
        matches=[line for line in lines[1:] if len(line.split(None,1))==2
                 and Path(line.split(None,1)[1].lstrip("*")).name==archive]
        if len(matches)!=1 or matches[0].split(None,1)[0]!=expected:
            raise ValueError("SDK release archive hash missing or mismatched")
        return version
    raise ValueError("unsupported release-derived SDK")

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
