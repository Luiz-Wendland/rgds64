#!/usr/bin/env python3
"""ROM-free contract test; fake compiler only exercises path validation."""
from pathlib import Path
import sys
import tempfile
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
from rgds_sdk import sdk_paths
with tempfile.TemporaryDirectory(prefix="native-sdk-") as td:
    base=Path(td);sdk=base/"sdk";sdk.mkdir()
    cc=sdk/"aarch64-linux-gcc";cc.write_text("#!/bin/sh\necho aarch64-linux-gnu\n");cc.chmod(0o700)
    hdr=sdk/"headers";hdr.mkdir()
    toolchain=sdk/"toolchain.cmake"
    lines=f'set(CMAKE_C_COMPILER "{cc}")\nset(RG64_GRAPHICS_INCLUDE "{hdr}" CACHE PATH "" FORCE)\n'
    keys=("CMAKE_C_COMPILER","RG64_GRAPHICS_INCLUDE")
    toolchain.write_text(lines)
    assert sdk_paths(sdk,keys,make_safe=True)=={keys[0]:cc,keys[1]:hdr}
    def reject(text):
        toolchain.write_text(text)
        try:sdk_paths(sdk,keys,make_safe=True)
        except ValueError:return
        raise AssertionError("accepted invalid SDK settings")
    reject(lines+f'set(CMAKE_C_COMPILER "{cc}")\n')
    reject(lines.splitlines()[0]+"\n")
    escape=sdk/"escape";escape.symlink_to(base,target_is_directory=True)
    reject(lines.replace(str(hdr),str(escape)))
    space=sdk/"headers with spaces";space.mkdir()
    reject(lines.replace(str(hdr),str(space)))
    toolchain.write_text(lines);cc.write_text("#!/bin/sh\necho arm-linux-gnueabihf\n")
    reject(lines)
print("Shared native SDK contract: valid, duplicate, missing, escaping and wrong-architecture paths passed")
