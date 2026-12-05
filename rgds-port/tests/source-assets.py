"""Independent synthetic fixtures and negative controls for P1.7.3 source_assets.py."""
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import source_assets as sa

SYNTHETIC_OBJECT_XML = b"""<Root>
  <File Name="synth_obj" Segment="6">
    <Texture Name="gSynthTlut" Format="rgba16" Width="4" Height="4" Offset="0x0"/>
    <Texture Name="gSynthCiTex" Format="ci4" Width="8" Height="4" Offset="0x20" Tlut="gSynthTlut"/>
    <Array Name="gSynthVtx" Count="2" Offset="0x30"><Vtx/></Array>
    <DList Name="gSynthDl" Offset="0x50"/>
    <Mtx Name="gSynthMtx" Offset="0x80"/>
    <Collision Name="gSynthCol" Offset="0xC0"/>
    <Skeleton Name="gSynthSkel" Type="Flex" LimbType="Standard" Offset="0xF0"/>
    <Limb Name="gSynthLimb0" LimbType="Standard" Offset="0x100"/>
    <LimbTable Name="gSynthLimbTable" LimbType="Standard" Count="2" Offset="0x110"/>
    <Animation Name="gSynthAnim" Offset="0x120"/>
    <PlayerAnimation Name="gSynthPlayerAnim" Offset="0x130"/>
  </File>
</Root>"""

SYNTHETIC_SCENE_XML = b"""<Root>
  <File Name="synth_scene" Segment="2">
    <Scene Name="gSynthScene" Offset="0x0"/>
    <Path Name="gSynthPath" Offset="0x20" NumPaths="2"/>
  </File>
</Root>"""

SYNTHETIC_AUDIO_XML = b"""<SoundFont Name="SynthSoundfont_0" Index="0"/>"""

# 1. Classification & 4-stage preparation across all 10 categories
obj_rows = sa.parse_public_xml(SYNTHETIC_OBJECT_XML, "synth_obj")
scene_rows = sa.parse_public_xml(SYNTHETIC_SCENE_XML, "synth_scene")
audio_rows = sa.parse_public_xml(SYNTHETIC_AUDIO_XML, "SynthSoundfont_0")

msg_table_decl = sa._build_decl(
    "gSynthMsgTable", "MessageTableEntry", sa.LAYOUT_CONTRACTS["MessageTableEntry"],
    0x0, 16, 32, 4, 8, segment_name="synth_msg", extra={"count": 2},
)
msg_payload_decl = sa._build_decl(
    "gSynthMsg0", "MessagePayload", sa.LAYOUT_CONTRACTS["MessagePayload"],
    0x10, None, None, 1, 4, segment_name="synth_msg",
)
audio_table_decl = sa._build_decl(
    "gSynthSeqTable", "AudioTable", sa.LAYOUT_CONTRACTS["AudioTable"],
    0x0, 32, 32, 4, 8, segment_name="synth_audio",
)

all_decls = obj_rows + scene_rows + audio_rows + [msg_table_decl, msg_payload_decl, audio_table_decl]
entries = {d["symbol"]: sa.prepare_asset_entry(d, storage_strategy="vrom-section-reservation") for d in all_decls}

observed_categories = {e["declaration"]["category"] for e in entries.values()}
assert observed_categories == set(sa.ASSET_CATEGORIES), f"missing categories: {set(sa.ASSET_CATEGORIES) - observed_categories}"

# Verify DList length is never guessed before reconstruction
dl_entry = entries["gSynthDl"]
assert dl_entry["declaration"]["wire_bytes"] is None
assert dl_entry["declaration"]["native_bytes"] is None
assert dl_entry["storage_reservation"]["reserved_bytes"] is None
assert dl_entry["final_validation"]["validation_status"] == "PENDING_FIRST_BOOT"
assert dl_entry["final_validation"]["distributable_clean"] is True

# Verify N64 vs ARM64 LP64 layout contracts
assert entries["gSynthCol"]["declaration"]["wire_bytes"] == 44
assert entries["gSynthCol"]["declaration"]["native_bytes"] == 72
assert entries["gSynthSkel"]["declaration"]["wire_bytes"] == 12
assert entries["gSynthSkel"]["declaration"]["native_bytes"] == 16
assert entries["gSynthLimb0"]["declaration"]["wire_bytes"] == 12
assert entries["gSynthLimb0"]["declaration"]["native_bytes"] == 16
assert entries["gSynthLimbTable"]["declaration"]["wire_bytes"] == 8
assert entries["gSynthLimbTable"]["declaration"]["native_bytes"] == 16
assert entries["gSynthAnim"]["declaration"]["wire_bytes"] == 16
assert entries["gSynthAnim"]["declaration"]["native_bytes"] == 32
assert entries["gSynthPlayerAnim"]["declaration"]["wire_bytes"] == 8
assert entries["gSynthPlayerAnim"]["declaration"]["native_bytes"] == 16
assert entries["gSynthPath"]["declaration"]["wire_bytes"] == 16
assert entries["gSynthPath"]["declaration"]["native_bytes"] == 32
assert entries["gSynthMsgTable"]["declaration"]["wire_bytes"] == 16
assert entries["gSynthMsgTable"]["declaration"]["native_bytes"] == 32

# 2. Build synthetic big-endian N64 segment buffers (NO ROM data)
obj_buf = bytearray(0x200)
# gSynthTlut (rgba16 4x4 = 32 bytes at 0x0)
struct.pack_into(">16H", obj_buf, 0x0, *range(1, 17))
# gSynthCiTex (ci4 8x4 = 16 bytes at 0x20)
obj_buf[0x20:0x30] = bytes(range(16))
# gSynthVtx (2 vertices at 0x30)
struct.pack_into(">hhhHhhBBBB", obj_buf, 0x30, 10, -20, 30, 0, 100, 200, 255, 128, 64, 255)
struct.pack_into(">hhhHhhBBBB", obj_buf, 0x40, -5, 15, -25, 0, 300, 400, 10, 20, 30, 255)
# gSynthDl (3 Gfx commands at 0x50: G_VTX seg6, G_DL seg6, G_ENDDL)
struct.pack_into(">II", obj_buf, 0x50, 0x01002000, 0x06000030)
struct.pack_into(">II", obj_buf, 0x58, 0xDE000000, 0x06000080)
struct.pack_into(">II", obj_buf, 0x60, 0xDF000000, 0x00000000)
# gSynthMtx (64 bytes at 0x80)
struct.pack_into(">16I", obj_buf, 0x80, *[0x00010000 + i for i in range(16)])
# gSynthCol (44 bytes at 0xC0)
struct.pack_into(">hhhhhhH2xIH2xIIIH2xI", obj_buf, 0xC0,
                 -100, -100, -100, 100, 100, 100,
                 4, 0x06001000, 2, 0x06001040, 0x06001080, 0x060010C0, 1, 0x06001100)
# gSynthSkel (12 bytes at 0xF0)
struct.pack_into(">IBB2x", obj_buf, 0xF0, 0x06000110, 2, 1)
# gSynthLimb0 (12 bytes at 0x100)
struct.pack_into(">hhhBBi", obj_buf, 0x100, 1, 2, 3, 1, 0xff, 0x06000050)
# gSynthLimbTable (8 bytes at 0x110)
struct.pack_into(">2I", obj_buf, 0x110, 0x06000100, 0x0600010C)
# gSynthAnim (16 bytes at 0x120)
struct.pack_into(">h2xIIH2x", obj_buf, 0x120, 24, 0x06002000, 0x06002100, 3)
# gSynthPlayerAnim (8 bytes at 0x130)
struct.pack_into(">h2xI", obj_buf, 0x130, 16, 0x04003000)

scene_buf = bytearray(0x60)
struct.pack_into(">II", scene_buf, 0x0, 0x01000000, 0x02000040)
struct.pack_into(">II", scene_buf, 0x8, 0x14000000, 0x00000000)  # SCENE_CMD_END
struct.pack_into(">B3xIB3xI", scene_buf, 0x20, 3, 0x02000040, 4, 0x02000050)

msg_buf = bytearray(0x40)
struct.pack_into(">HBxIHBxI", msg_buf, 0x0, 0x0001, 0x00, 0x07000010, 0x0002, 0x01, 0x07000020)
msg_buf[0x10:0x16] = b"HELLO\x02"

audio_buf = bytes(range(32))

segments = {
    "synth_obj": bytes(obj_buf),
    "synth_scene": bytes(scene_buf),
    "synth_msg": bytes(msg_buf),
    "synth_audio": audio_buf,
    "SynthSoundfont_0": b"\xAA\xBB\xCC\xDD",
}

reconstructor = sa.FirstBootReconstructor(lambda seg: segments[seg])
known = set(entries.keys())

for sym in ("gSynthTlut", "gSynthCiTex", "gSynthVtx", "gSynthDl", "gSynthMtx",
            "gSynthCol", "gSynthSkel", "gSynthLimb0", "gSynthLimbTable",
            "gSynthAnim", "gSynthPlayerAnim", "gSynthScene", "gSynthPath",
            "gSynthMsgTable", "gSynthMsg0", "gSynthSeqTable"):
    updated, native = reconstructor.reconstruct(entries[sym], known_symbols=known)
    assert updated["final_validation"]["validation_status"] == "PASS"
    assert updated["reconstructed_content"]["content_state"] == "RECONSTRUCTED"
    if sym == "gSynthDl":
        assert len(native) == 24 and len(updated["reconstructed_content"]["resolved_relocations"]) == 2
    elif sym == "gSynthCol":
        assert len(native) == 72 and len(updated["reconstructed_content"]["resolved_relocations"]) == 5
    elif sym == "gSynthScene":
        assert len(native) == 16
    elif sym == "gSynthMsg0":
        assert native == b"HELLO\x02"

# 3. Missing-generated inventory classifier
inv = sa.plan_missing_inventory([
    "extracted/ntsc-1.0/assets/textures/parameter_static/parameter_static.c",
    "extracted/ntsc-1.0/assets/objects/object_zo/object_zo.c",
    "extracted/ntsc-1.0/assets/scenes/overworld/spot00/spot00_scene.c",
    "build/ntsc-1.0/assets/text/message_data_static.c",
    "build/ntsc-1.0/assets/audio/soundfonts/Soundfont_0.c",
    "port/src_gen/sequence_font_table_data.c",
])
assert inv["total"] == 6 and inv["by_category"]["audio"] == 2 and inv["by_category"]["message"] == 1

# 4. Negative controls (must fail closed)
# 4a. Missing TLUT dependency for CI4 texture
try:
    reconstructor.reconstruct(entries["gSynthCiTex"], known_symbols=set())
except ValueError as exc:
    assert "TLUT" in str(exc)
else:
    raise AssertionError("accepted CI texture without TLUT")

# 4b. DList without G_ENDDL terminator
bad_dl_seg = dict(segments, synth_obj=b"\x01\x00\x00\x00\x06\x00\x00\x00" * 40)
try:
    sa.FirstBootReconstructor(lambda s: bad_dl_seg[s]).reconstruct(entries["gSynthDl"])
except ValueError as exc:
    assert "G_ENDDL" in str(exc)
else:
    raise AssertionError("accepted DList without G_ENDDL")

# 4c. Distributable build embedding proprietary payload must be rejected
tampered = sa.prepare_asset_entry(obj_rows[0])
tampered["storage_reservation"]["distributable_embeds_payload"] = True
try:
    sa.validate_prepared_asset(tampered)
except ValueError as exc:
    assert "embed" in str(exc)
else:
    raise AssertionError("accepted distributable payload embedding")

# 4d. Message without 0x02 terminator
bad_msg_seg = dict(segments, synth_msg=b"\x00" * 0x40)
try:
    sa.FirstBootReconstructor(lambda s: bad_msg_seg[s]).reconstruct(entries["gSynthMsg0"])
except ValueError as exc:
    assert "0x02" in str(exc)
else:
    raise AssertionError("accepted message without END terminator")

# 4e. Unsafe XML DOCTYPE rejected
try:
    sa.parse_public_xml(b"<!DOCTYPE Root>" + SYNTHETIC_OBJECT_XML)
except ValueError:
    pass
else:
    raise AssertionError("accepted DOCTYPE XML")

# 5. Verify ARM64 LP64 struct sizes with actual AArch64 Clang compiler
import shutil, subprocess, tempfile
cc = shutil.which("clang")
assert cc, "clang required for AArch64 layout verification"
with tempfile.TemporaryDirectory() as tmp:
    c_file = Path(tmp) / "lp64_layouts.c"
    c_file.write_text("""
#include <stdint.h>
typedef int16_t s16; typedef uint16_t u16; typedef uint8_t u8; typedef uint32_t u32;
typedef struct { s16 x, y, z; } Vec3s;
typedef struct {
    Vec3s minBounds, maxBounds;
    u16 numVertices; void *vtxList;
    u16 numPolygons; void *polyList;
    void *surfaceTypeList; void *bgCamList;
    u16 numWaterBoxes; void *waterBoxes;
} CollisionHeader;
typedef struct { void **segment; u8 limbCount; } SkeletonHeader;
typedef struct { void **segment; u8 limbCount; u8 dListCount; } FlexSkeletonHeader;
typedef struct { Vec3s jointPos; u8 child; u8 sibling; void *dList; } StandardLimb;
typedef struct { s16 frameCount; s16 *frameData; void *jointIndices; u16 staticIndexMax; } AnimationHeader;
typedef struct { s16 frameCount; void *segment; } LinkAnimationHeader;
typedef struct { u16 textId; u8 typePos; const char *segment; } MessageTableEntry;
_Static_assert(sizeof(CollisionHeader) == 72, "CollisionHeader LP64");
_Static_assert(sizeof(SkeletonHeader) == 16, "SkeletonHeader LP64");
_Static_assert(sizeof(FlexSkeletonHeader) == 16, "FlexSkeletonHeader LP64");
_Static_assert(sizeof(StandardLimb) == 16, "StandardLimb LP64");
_Static_assert(sizeof(AnimationHeader) == 32, "AnimationHeader LP64");
_Static_assert(sizeof(LinkAnimationHeader) == 16, "LinkAnimationHeader LP64");
_Static_assert(sizeof(MessageTableEntry) == 16, "MessageTableEntry LP64");
""")
    subprocess.run([cc, "--target=aarch64-linux-gnu", "-ffreestanding", "-Werror", "-c", str(c_file), "-o", str(Path(tmp) / "lp64.o")], check=True)

# 6. Bridge test for plan_from_header_receipts
receipts = {
    "assets/textures/example/example.h": {
        "xml": "assets/xml/textures/example.xml",
        "xml_blob": "0" * 40,
        "header_sha256": "a" * 64,
        "missing_source": "extracted/ntsc-1.0/assets/textures/example/example.c",
        "rows": [{"symbol": "gExTex", "format": "rgba16", "width": 4, "height": 4, "offset": 0, "bytes": 32, "bpp": 16, "word_bytes": 8}],
    }
}
bridged = sa.plan_from_header_receipts(receipts)
assert len(bridged) == 1 and bridged[0]["storage_reservation"]["storage_strategy"] == "extern-declaration-only"
assert bridged[0]["final_validation"]["distributable_clean"] is True

print("P1.7.3 source_assets classification, 4-stage separation, first-boot reconstruction and negative controls PASS")
