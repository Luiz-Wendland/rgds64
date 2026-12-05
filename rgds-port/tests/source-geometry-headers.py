"""Check native geometry declaration contract without asset storage or SDK."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import source_geometry_headers as g

XML = b'''<Root><File Name="example" Segment="6">
<Array Name="Vertices" Count="2" Offset="0x0"><Vtx/></Array>
<DList Name="Display" Offset="0x20"/>
<Collision Name="Col" Offset="0x40"/>
<Texture Name="Tex" Format="rgba16" Width="2" Height="2" Offset="0x80"/>
</File></Root>'''
rows = g.parse(XML, "example", 4)
assert [r["wire_bytes"] for r in rows] == [32, None, None, 8]
header = g.render("example", rows)
assert header == g.render("example", rows)
assert b"extern Gfx Display[];" in header and b"extern CollisionHeader Col;" in header
for bad in (XML.replace(b'0x20', b'0x10'), XML.replace(b'0x40', b'0x20'),
            XML.replace(b'Vertices', b'Display'), XML.replace(b'<Vtx/>', b'<Mtx/>'),
            XML.replace(b'rgba16', b'ci4'), XML.replace(b'0x20', b'0x21'),
            XML.replace(b'<Root>', b'<Root><ExternalFile OutPath="other"/>'),
            XML.replace(b'<DList ', b'<Skeleton '), b'<!DOCTYPE Root>' + XML):
    try:
        g.parse(bad, "example", 4)
    except ValueError:
        pass
    else:
        raise AssertionError("unsupported object descriptor accepted")
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root / "asset.h").write_bytes(header)
    # Synthetic types only to test the declaration shape, no game payload.
    (root / "ultra64.h").write_text("typedef unsigned int u32; typedef unsigned long long u64; typedef struct { u64 words[2]; } Vtx; typedef struct { u32 words[2]; } Gfx;\n")
    (root / "bgcheck.h").write_text("typedef struct { void *vertices; void *polygons; } CollisionHeader;\n")
    (root / "tex_len.h").write_text("#define TEX_LEN(type,w,h,bpp) ((w)*(h)*(bpp)/8/sizeof(type))\n")
    src = root / "unit.c"
    src.write_text('#include "asset.h"\n_Static_assert(sizeof(Vertices)==32 && sizeof(Tex)==8, "known spans");\nvoid *refs[] = {Vertices, Display, &Col, Tex};\n')
    cc = [shutil.which("clang"), "--target=aarch64-linux-gnu", "-ffreestanding", "-Werror"]
    assert cc[0] and shutil.which("readelf")
    obj = root / "unit.o"
    subprocess.run([*cc, "-c", src, "-o", obj], check=True)
    syms = subprocess.check_output(["readelf", "-Ws", obj], text=True)
    for name in ("Vertices", "Display", "Col", "Tex"):
        assert any(line.endswith(" UND " + name) for line in syms.splitlines())
    link = subprocess.run([*cc, "-nostdlib", "-static", "-fuse-ld=lld", "-Wl,-e,refs", obj, "-o", root / "bad.elf"], capture_output=True)
    assert link.returncode and b"Display" in link.stderr
    src.write_text('#include "asset.h"\nunsigned size = sizeof(Display);\n')
    fail = subprocess.run([*cc, "-c", src, "-o", obj], capture_output=True)
    assert fail.returncode and b"incomplete" in fail.stderr
print("geometry declaration bounds, incomplete Gfx and missing-storage rejection PASS")
