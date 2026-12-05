"""Exact native title ABI region fixtures, not whole donor TU acceptance."""
import subprocess

START = "/* RGDS title ABI begin */"
END = "/* RGDS title ABI end */"
ORIGINAL = {
    "title-oot-constants": '#include "math.h"',
    "title-oot-icon-vrom": '''#ifndef __3DS__
extern u8 _icon_item_staticSegmentRomStart[];
extern u8 _icon_item_24_staticSegmentRomStart[];
#else
/* 3DS: these segment symbols are #defined to address constants in
 * port/include/3ds_segment_consts.h; a raw extern would be mangled by the macro. */
#endif''',
    "title-mm-segments": "u32 gSegments[NUM_SEGMENTS];",
    "title-abi-oot-maxfloat": '#include "math.h"',
    "title-abi-oot-main-buffers": "#ifndef __3DS__\nextern u8 _buffersSegmentEnd[];\n#endif",
    "title-abi-oot-game-init": "    gameState->size = (u32)(gameState->init = NULL);",
    "title-abi-oot-camera-sfx": "        Sfx_PlaySfxCentered((u32)camera->data1);",
    "title-abi-oot-skelanime": '''#ifdef __3DS__
        /* PORT: on the N64 the animation header's `segment` field is a segment-07
         * VROM offset that gets DMA'd from link_animetion. On this port the decomp's
         * asset relocation rewrites it to a *native little-endian pointer* to the
         * frame data (verified: header->segment == &gPlayerAnim_..._Data). The N64
         * LINK_ANIMATION_OFFSET math (RomStart + (addr & 0xFFFFFF)) then produced a
         * garbage VROM address, so every player animation frame loaded junk -> Link's
         * skeleton exploded. Read the frame directly from the native pointer instead. */
        {
            u32 frameSize = sizeof(Vec3s) * limbCount + 2;
            memcpy(frameTable, (void*)((uintptr_t)linkAnimHeader->segment + frameSize * frame), frameSize);
            osSendMesg(&task->data.loadPlayerFrame.msgQueue, NULL, OS_MESG_NOBLOCK);
        }
#else
        DMA_REQUEST_ASYNC(&task->data.loadPlayerFrame.req, frameTable,
                          LINK_ANIMATION_OFFSET(linkAnimHeader->segment, ((sizeof(Vec3s) * limbCount + 2) * frame)),
                          sizeof(Vec3s) * limbCount + 2, 0, &task->data.loadPlayerFrame.msgQueue, NULL,
                          "../z_skelanime.c", 2004);
#endif''',
    "title-abi-oot-ultra-shims-mesg": "          osSendMesg(gAudioCtx.audioResetQueueP, (OSMesg)(unsigned)gAudioCtx.specId, OS_MESG_NOBLOCK);",
    "title-abi-mm-dlftbls": '''            FaultDrawer_Printf("%3d %08x-%08x %3d %s\\n", actorId, overlayEntry->loadedRamAddr,
                               (u32)overlayEntry->loadedRamAddr + overlaySize, overlayEntry->numLoaded, "");''',
    "title-abi-mm-s2dex-bg": "    bg->b.imagePtr = bg2D->timg;",
    "title-abi-mm-scene": "    objectCtx->spaceEnd = (void*)((u32)objectCtx->spaceStart + spaceSize);",
}


def need(ok, message):
    if not ok:
        raise ValueError(message)


def fixture(text, profile, original=False):
    if original:
        if profile == "title-abi-mm-s2dex-bg" and ORIGINAL[profile] not in text:
            region = "    bg->b.imagePtr = source;"
        else:
            region = ORIGINAL[profile]
        need(text.count(region) == 1, "original title region missing or ambiguous: " + profile)
    else:
        if profile == "title-abi-oot-maxfloat":
            need("#define MAXFLOAT 3.40282347e+38f" in text, "MAXFLOAT definition missing")
            region = text[text.index(START):text.index(END) + len(END)]
        else:
            need(text.count(START) == text.count(END) == 1, "native title region missing or ambiguous: " + profile)
            region = text[text.index(START):text.index(END) + len(END)]
    prefix = "#define PORT_RGDS_NATIVE 1\n#include <stdint.h>\n"
    if profile == "title-oot-constants":
        prefix += "#ifndef RGDS_TITLE_DEBUG\n#define NDEBUG 1\n#endif\n#include <assert.h>\n#include <math.h>\n"
        body = '''
int main(void) {
    int n = 0;
    ASSERT(++n == 1, "increment", "test", 1);
#ifdef RGDS_TITLE_DEBUG
    if (n != 1) return 1;
#else
    if (n != 0) return 1;
#endif
    return SHT_MAX != 32767.0f || SHT_MINV != (1.0f / 32767.0f);
}
'''
    elif profile == "title-abi-oot-maxfloat":
        prefix += "#define NDEBUG 1\n#include <assert.h>\n#include <math.h>\n#undef MAXFLOAT\n"
        body = '''
int main(void) {
    float v = MAXFLOAT;
    return v < 3.4e38f;
}
'''
    elif profile == "title-oot-icon-vrom":
        prefix += 'typedef uint8_t u8;\n#include "port/include/3ds_segment_consts.h"\n'
        body = '''
int main(void) {
    return (uintptr_t)_icon_item_staticSegmentRomStart != 0x007bd000u ||
           (uintptr_t)_icon_item_24_staticSegmentRomStart != 0x00846000u;
}
'''
    elif profile == "title-abi-oot-main-buffers":
        prefix += 'typedef uint8_t u8;\n#include "port/include/3ds_segment_consts.h"\n'
        body = '''
int main(void) {
    return (uintptr_t)_buffersSegmentEnd != 0x801c6e60u;
}
'''
    elif profile == "title-mm-segments":
        prefix += "typedef uint32_t u32;\n#define NUM_SEGMENTS 16\nextern uintptr_t gSegments[NUM_SEGMENTS];\n"
        body = '''
_Static_assert(sizeof(gSegments[0]) == sizeof(uintptr_t), "native segment slot width");
int main(void) {
    gSegments[15] = (uintptr_t)0x123456789ULL;
    return gSegments[15] != (uintptr_t)0x123456789ULL;
}
'''
    elif profile == "title-abi-oot-game-init":
        prefix += "#include <stddef.h>\ntypedef uint32_t u32;\n"
        body = '''
typedef struct { void (*init)(void*); u32 size; } GameState;
int main(void) {
    GameState gs = { (void(*)(void*))0x1, 99 };
    GameState *gameState = &gs;
''' + region + '''
    return gameState->init != 0 || gameState->size != 0;
}
'''
        return (prefix + body).encode()
    elif profile == "title-abi-oot-camera-sfx":
        prefix += "typedef uint32_t u32;\nstatic u32 s_last = 0;\nstatic void Sfx_PlaySfxCentered(u32 id) { s_last = id; }\n"
        body = '''
int main(void) {
    struct { void *data1; } cam = { (void *)(uintptr_t)0x1234u }, *camera = &cam;
''' + region + '''
    return s_last != 0x1234u;
}
'''
        return (prefix + body).encode()
    elif profile == "title-abi-oot-skelanime":
        prefix += "#include <string.h>\ntypedef uint32_t u32; typedef struct { int16_t x, y, z; } Vec3s;\n"
        prefix += "#define OS_MESG_NOBLOCK 0\nstatic int s_sent = 0;\n"
        prefix += "static void osSendMesg(int *q, void *m, int f) { (void)q; (void)m; (void)f; s_sent++; }\n"
        prefix += "#define LINK_ANIMATION_OFFSET(seg, off) ((u32)(seg) + (u32)(off))\n"
        prefix += "static __attribute__((unused)) void DMA_REQUEST_ASYNC(void *r, void *d, u32 s, u32 l, int a, int *q, void *b, const char *f, int ln) { (void)r;(void)d;(void)s;(void)l;(void)a;(void)q;(void)b;(void)f;(void)ln; }\n"
        body = '''
int main(void) {
    Vec3s src[4] = { {1, 2, 3}, {4, 5, 6}, {7, 8, 9}, {10, 11, 12} };
    Vec3s dst[2] = { {0, 0, 0}, {0, 0, 0} };
    struct { void *segment; } lah = { src }, *linkAnimHeader = &lah;
    struct { struct { struct { int req; int msgQueue; } loadPlayerFrame; } data; } t, *task = &t;
    void *frameTable = dst;
    int limbCount = 1, frame = 1;
''' + region + '''
    return s_sent != 1 || dst[0].x != 5 || dst[0].z != 7;
}
'''
        return (prefix + body).encode()
    elif profile == "title-abi-oot-ultra-shims-mesg":
        prefix += "typedef void* OSMesg;\n#define OS_MESG_NOBLOCK 0\nstatic OSMesg s_msg = 0;\n"
        prefix += "static void osSendMesg(void *q, OSMesg m, int f) { (void)q; (void)f; s_msg = m; }\n"
        prefix += "static struct { void *audioResetQueueP; unsigned specId; } gAudioCtx = { 0, 42u };\n"
        body = '''
int main(void) {
''' + region + '''
    return (uintptr_t)s_msg != 42u;
}
'''
        return (prefix + body).encode()
    elif profile == "title-abi-mm-dlftbls":
        prefix += "#include <stdio.h>\ntypedef uint32_t u32;\n"
        prefix += "static void FaultDrawer_Printf(const char *fmt, ...) { (void)fmt; }\n"
        body = '''
int main(void) {
    int actorId = 1;
    u32 overlaySize = 0x100u;
    struct { void *loadedRamAddr; int numLoaded; } ovl = { (void *)((uintptr_t)0x100000000ULL + 0x2000u), 1 }, *overlayEntry = &ovl;
''' + region + '''
    return ((uintptr_t)overlayEntry->loadedRamAddr + overlaySize) <= 0x100000000ULL;
}
'''
        return (prefix + body).encode()
    elif profile == "title-abi-mm-s2dex-bg":
        prefix += "typedef uint32_t u32;\nstatic u32 PortMixedAddressWord(uintptr_t p) { return (u32)p; }\n"
        body = '''
int main(void) {
    int buf = 0;
    struct { struct { u32 imagePtr; } b; } s_bg = { {0} }, *bg = &s_bg;
    struct { void *timg; } s_2d = { &buf }, *bg2D = &s_2d;
    void *source = &buf;
    (void)bg2D; (void)source;
''' + region + '''
    return bg->b.imagePtr == 0;
}
'''
        return (prefix + body).encode()
    elif profile == "title-abi-mm-scene":
        prefix += "typedef uint32_t u32; typedef uintptr_t size_type;\n"
        if not original:
            need("uintptr_t addr;" in text and "((uintptr_t)objectCtx->slots[slot].segment) + vromSize;" in text,
                 "func_8012F73C uintptr_t fix missing")
        body = '''
int main(void) {
    struct { void *spaceStart; void *spaceEnd; } ctx = { (void *)(uintptr_t)0x120000000ULL, 0 }, *objectCtx = &ctx;
    u32 spaceSize = 0x1000u;
''' + region + '''
    return (uintptr_t)objectCtx->spaceEnd != (uintptr_t)0x120001000ULL;
}
'''
        return (prefix + body).encode()
    else:
        raise ValueError("unknown title ABI profile: " + profile)
    return (prefix + region + "\n" + body).encode()


def check(scratch, tree, source, row):
    profile = row["test_profile"]
    original = fixture((source / row["path"]).read_text(), profile, True)
    converted = fixture((tree / row["path"]).read_text(), profile)
    p = scratch / "title-abi.c"
    exe = scratch / "title-abi"
    p.write_bytes(original)
    flags = ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Werror=pointer-to-int-cast", "-Werror=int-to-pointer-cast", "-Werror=int-conversion", "-fsanitize=undefined", "-fno-sanitize-recover=undefined"]
    bad = subprocess.run(["cc", *flags, "-I", str(source), "-I", str(source / "include"), str(p), "-o", str(exe)], capture_output=True)
    need(bad.returncode != 0, "original title ABI region must fail: " + profile)
    p.write_bytes(converted)
    for extra in ([[], ["-DRGDS_TITLE_DEBUG"]] if profile == "title-oot-constants" else [[]]):
        subprocess.run(["cc", *flags, *extra, "-I", str(tree), "-I", str(tree / "include"), str(p), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    return {"host_lp64": "PASS", "ubsan": "PASS", "negative_original": "PASS", "scope": "exact title ABI source region; not whole TU or runtime"}, converted
