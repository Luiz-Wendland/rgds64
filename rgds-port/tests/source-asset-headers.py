"""Public declaration-only texture generator controls (no ROM/SDK)."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import source_asset_headers as h

XML = b'''<Root><File Name="example" Segment="2">
<Texture Name="TexA" Format="rgba16" Width="2" Height="2" Offset="0x0"/>
<Texture Name="TexB" Format="ia8" Width="2" Height="2" Offset="0x8"/>
<Texture Name="TexC" Format="i4" Width="8" Height="1" Offset="0xC"/>
</File></Root>'''
rows = h.parse_textures(XML, "example", 3, 16)
assert [r["word_bytes"] for r in rows] == [8, 4, 4]
assert [r["bytes"] for r in rows] == [8, 4, 4]
header = h.render_header("example", rows)
assert header == h.render_header("example", rows)
assert b"extern u64 TexA[TEX_LEN" in header and b"extern u32 TexB[TEX_LEN" in header
for bad in (XML.replace(b'0xC', b'0x8'), XML.replace(b'0xC', b'0x10'),
            XML.replace(b'TexC', b'TexA'), XML.replace(b'TexC', b'TexA_WIDTH'),
            XML.replace(b'rgba16', b'ci8'), XML.replace(b'<Texture', b'<DList', 1),
            XML.replace(b'Segment="2"', b'Segment="99"'),
            b'<!DOCTYPE Root [<!ENTITY x "a">]>' + XML):
    try:
        h.parse_textures(bad, "example", 3, 16)
    except ValueError:
        pass
    else:
        raise AssertionError("unsupported descriptor accepted")
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root / "asset.h").write_bytes(header)
    # Fixture scalars only, not a donor header or game asset substitute.
    (root / "ultra64.h").write_text("typedef unsigned int u32; typedef unsigned long long u64;\n")
    (root / "tex_len.h").write_text("#define TEX_LEN(type,w,h,bpp) ((w)*(h)*(bpp)/8/sizeof(type))\n")
    source = root / "unit.c"
    source.write_text('#include "asset.h"\n_Static_assert(sizeof(TexA)==8 && sizeof(TexB)==4 && sizeof(TexC)==4, "texture spans");\nvoid *ref(void) { return TexA; }\n')
    cc = [shutil.which("clang"), "--target=aarch64-linux-gnu", "-ffreestanding", "-Werror"]
    assert cc[0] and shutil.which("readelf")
    obj = root / "unit.o"
    subprocess.run([*cc, "-c", source, "-o", obj], check=True)
    symbols = subprocess.check_output(["readelf", "-Ws", obj], text=True)
    assert any(" UND TexA" in line for line in symbols.splitlines())
    assert not any("TexA" in line and " UND " not in line for line in symbols.splitlines())
    failed = subprocess.run([*cc, "-nostdlib", "-static", "-fuse-ld=lld", "-Wl,-e,ref", obj, "-o", root / "fake.elf"], capture_output=True)
    assert failed.returncode != 0 and b"TexA" in failed.stderr
print("texture declaration metadata, ARM64 undefined symbol and missing storage rejection PASS")
