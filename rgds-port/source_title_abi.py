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
    "title-abi-mm-audio-mgr": "            osSetTimer(&timer, OS_USEC_TO_CYCLES(32000), 0, &audioMgr->cmdQueue, (OSMesg)timerMsgVal);",
    "title-abi-mm-fault": '''    *(u32*)thread->context.pc = 0x0000000D; // write in a break instruction
    osWritebackDCache((void*)thread->context.pc, 4);
    osInvalICache((void*)thread->context.pc, 4);''',
    "title-abi-oot-fault": '''void Fault_DrawMemDumpPC(OSThread* thread) {
    u32* pc = (u32*)thread->context.pc;''',
    "title-abi-oot-dlf": '''        PRINTF("OVL(d):Seg:%08x-%08x Ram:%08x-%08x Off:%08x %s\\n", overlayEntry->vramStart, overlayEntry->vramEnd,
               overlayEntry->loadedRamAddr,
               (u32)overlayEntry->loadedRamAddr + (u32)overlayEntry->vramEnd - (u32)overlayEntry->vramStart,
               (u32)overlayEntry->vramStart - (u32)overlayEntry->loadedRamAddr, "");
        PRINTF_RST();

        if (overlayEntry->unk_14 != NULL) {
            overlayEntry->unk_14 = (void*)((u32)overlayEntry->unk_14 -
                                           (s32)((u32)overlayEntry->vramStart - (u32)overlayEntry->loadedRamAddr));
        } else {
            overlayEntry->unk_14 = NULL;
        }

        if (overlayEntry->init != NULL) {
            overlayEntry->init = (void*)((u32)overlayEntry->init -
                                         (s32)((u32)overlayEntry->vramStart - (u32)overlayEntry->loadedRamAddr));
        } else {
            overlayEntry->init = NULL;
        }

        if (overlayEntry->destroy != NULL) {
            overlayEntry->destroy = (void*)((u32)overlayEntry->destroy -
                                            (s32)((u32)overlayEntry->vramStart - (u32)overlayEntry->loadedRamAddr));
        } else {
            overlayEntry->destroy = NULL;
        }

        if (overlayEntry->unk_20 != NULL) {
            overlayEntry->unk_20 = (void*)((u32)overlayEntry->unk_20 -
                                           (s32)((u32)overlayEntry->vramStart - (u32)overlayEntry->loadedRamAddr));
        } else {
            overlayEntry->unk_20 = NULL;
        }

        if (overlayEntry->unk_24 != NULL) {
            overlayEntry->unk_24 = (void*)((u32)overlayEntry->unk_24 -
                                           (s32)((u32)overlayEntry->vramStart - (u32)overlayEntry->loadedRamAddr));
        } else {
            overlayEntry->unk_24 = NULL;
        }''',
    "title-abi-oot-sram": '''    if ((u32)OS_PHYSICAL_TO_K1(addr) != (*handle).baseAddress) {
        sSsSramContext.piHandle.type = handleType;
        (*handle).baseAddress = (u32)OS_PHYSICAL_TO_K1(addr);''',
    "title-abi-oot-osmalloc": "    ArenaNode* firstNode = (ArenaNode*)ALIGN16((u32)start);",
    "title-abi-mm-audio-abi": '''#define aADPCMdec(pkt, f, s)                                            \\
{                                                                       \\
        Acmd *_a = (Acmd *)pkt;                                         \\
                                                                        \\
        _a->words.w0 = _SHIFTL(A_ADPCM, 24, 8) | _SHIFTL(f, 16, 8);     \\
        _a->words.w1 = (unsigned int)(s);                               \\
}

#define aPoleFilter(pkt, f, g, s)                                       \\
{                                                                       \\
        Acmd *_a = (Acmd *)pkt;                                         \\
                                                                        \\
        _a->words.w0 = (_SHIFTL(A_POLEF, 24, 8) | _SHIFTL(f, 16, 8) |   \\
                        _SHIFTL(g, 0, 16));                             \\
        _a->words.w1 = (unsigned int)(s);                               \\
}''',
    "title-abi-oot-audio-abi": '''#define aADPCMdec(pkt, f, s)                                        \\
{                                                                   \\
        Acmd *_a = (Acmd *)pkt;                                     \\
                                                                    \\
        _a->words.w0 = _SHIFTL(A_ADPCM, 24, 8) | _SHIFTL(f, 16, 8); \\
        _a->words.w1 = (u32)(s);                                    \\
}

#define aPoleFilter(pkt, f, g, s)                                     \\
{                                                                     \\
        Acmd *_a = (Acmd *)pkt;                                       \\
                                                                      \\
        _a->words.w0 = (_SHIFTL(A_POLEF, 24, 8) | _SHIFTL(f, 16, 8) | \\
                        _SHIFTL(g, 0, 16));                           \\
        _a->words.w1 = (u32)(s);                                      \\
}''',
    "title-abi-mm-functions-audiocmd": '''void AudioThread_QueueCmdF32(u32 opArgs, f32 data);
void AudioThread_QueueCmdS32(u32 opArgs, s32 data);''',
    "title-abi-mm-audiocmd": '''#define AUDIOCMD_CHANNEL_SET_SFX_STATE(seqPlayerIndex, channelIndex, sfxState) \\
    AudioThread_QueueCmdS32(AUDIO_MK_CMD(AUDIOCMD_OP_CHANNEL_SET_SFX_STATE, seqPlayerIndex, channelIndex, 0), (s32)sfxState)''',
    "title-abi-mm-audio-thread": "    osSendMesg(gAudioCtx.taskStartQueueP, (OSMesg)gAudioCtx.totalTaskCount, OS_MESG_NOBLOCK);",
    "title-abi-oot-audio-thread": "    osSendMesg(gAudioCtx.taskStartQueueP, (OSMesg)gAudioCtx.totalTaskCount, OS_MESG_NOBLOCK);",
    "title-abi-mm-microcode": "    if (addr >= (u32)gAudioHeap && addr + len >= addr && addr + len <= (u32)gAudioHeap + 0x38000u) {",
    "title-abi-oot-microcode": "    if (addr >= (u32)gAudioHeap && addr + len >= addr && addr + len <= (u32)gAudioHeap + 0x38000u) {",
    "title-abi-seqtable": '''#define DEFINE_SEQUENCE(name, seqId, storageMedium, cachePolicy, seqFlags) \\
    { (u32)name##_Start, (u32)name##_Size, (storageMedium), (cachePolicy), 0, 0, 0 },''',
    "title-abi-oot-seqtable": '''typedef struct AudioTableEntry {
    /* 0x00 */ u32 romAddr;
    /* 0x04 */ u32 size;''',
    "title-abi-mm-audio-lib": "            AudioHeap_InitReverb(reverbIndex, (ReverbSettings*)data, false);",
    "title-abi-mm-audio-load": "            osSendMesg(arg3, (OSMesg)(arg2 << 0x18), OS_MESG_NOBLOCK);",
    "title-abi-mm-audio-playback": '''            if ((u32)playbackState->parentLayer < 0x7FFFFFFF) {
                continue;
            }''',
    "title-abi-oot-audio-internal": '''    pool->curRamAddr = pool->startRamAddr = (u8*)ALIGN16((u32)ramAddr);
    pool->size = size - ((u32)ramAddr & 0xF);''',
    "title-abi-oot-audio-load": "                AudioLoad_SyncDmaUnkMedium((u32)sample->sampleAddr, sampleAddr, sample->size,",
    "title-abi-oot-audio-playback": '''            if ((u32)playbackState->parentLayer < 0x7FFFFFFF) {
                continue;
            }''',
    "title-abi-mm-seqplayer-filter": '''    if (flags & 8) {
        // Uses new filter gBandPassFilterData
        AUDIOCMD_CHANNEL_SET_FILTER(seqPlayerIndex, AUDIOCMD_ALL_CHANNELS, 0x54,
                                    ((u32)&sSequenceFilter[0] & ~0xF) + 0x10);
    } else {
        // Identity Filter
        AUDIOCMD_CHANNEL_SET_FILTER(seqPlayerIndex, AUDIOCMD_ALL_CHANNELS, 0, ((u32)&sSequenceFilter[0] & ~0xF) + 0x10);
    }''',
    "title-abi-mm-synthesis": "                    sampleDataChunkAlignPad = (u32)samplesToLoadAddr & 0xF;",
    "title-abi-mm-sequence": '''                    AUDIOCMD_GLOBAL_SET_REVERB_DATA(
                        reverbIndex, REVERB_DATA_TYPE_SETTINGS,
                        (s32)(gReverbSettingsTable[(u8)(sResetAudioHeapSeqCmd & 0xFF)] + reverbIndex));''',
    "title-abi-oot-synthesis": "    u32 sampleAddr;",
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
            need(text.count(START) >= 1 and text.count(START) == text.count(END), "native title region missing or ambiguous: " + profile)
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
    elif profile == "title-abi-mm-audio-mgr":
        prefix += "typedef void *OSMesg; typedef int32_t s32; typedef uint64_t OSTime;\n"
        prefix += "#define OS_USEC_TO_CYCLES(x) (x)\nstatic OSMesg s_msg = 0;\n"
        prefix += "static void osSetTimer(int *t, OSTime c, OSTime i, int *q, OSMesg m) { (void)t;(void)c;(void)i;(void)q; s_msg = m; }\n"
        body = '''
int main(void) {
    int timer = 0;
    struct { int cmdQueue; } am = { 0 }, *audioMgr = &am;
    s32 timerMsgVal = 7;
''' + region + '''
    return (uintptr_t)s_msg != 7u;
}
'''
        return (prefix + body).encode()
    elif profile == "title-abi-mm-fault":
        prefix += "typedef uint32_t u32; typedef void *OSMesg;\n"
        prefix += "static void osWritebackDCache(void *p, int n) { (void)p; (void)n; }\n"
        prefix += "static void osInvalICache(void *p, int n) { (void)p; (void)n; }\n"
        body = '''
int main(void) {
    u32 insn = 0;
    struct { struct { u32 pc; } context; } th = { { 0 } }, *thread = &th;
    (void)insn;
    if (0) {
''' + region + '''
    }
    return 0;
}
'''
        return (prefix + body).encode()
    elif profile == "title-abi-oot-fault":
        prefix += "typedef uint32_t u32; typedef int32_t s32; typedef void *OSMesg;\n"
        prefix += "__attribute__((unused)) static void osWritebackDCache(void *p, int n) { (void)p; (void)n; }\n"
        prefix += "__attribute__((unused)) static void osInvalICache(void *p, int n) { (void)p; (void)n; }\n"
        prefix += "__attribute__((unused)) static void osStartThread(void *t) { (void)t; }\n"
        prefix += "typedef struct { struct { u32 pc; } context; } OSThread;\n"
        body = region + '''
    (void)pc;
}
int main(void) { return 0; }
'''
        return (prefix + body).encode()
    elif profile == "title-abi-oot-dlf":
        prefix += "#include <stddef.h>\ntypedef uint32_t u32; typedef int32_t s32;\n"
        prefix += "#define PRINTF(...) ((void)0)\n#define PRINTF_RST() ((void)0)\n"
        body = '''
int main(void) {
    char vram[64], ram[64];
    struct { void *vramStart; void *vramEnd; void *loadedRamAddr; void *unk_14; void *init; void *destroy; void *unk_20; void *unk_24; int unk_28; } ovl = {
        vram, vram + 32, ram, vram + 4, vram + 8, NULL, NULL, NULL, 1
    }, *overlayEntry = &ovl;
''' + region + '''
    return overlayEntry->init != (void *)(ram + 8);
}
'''
        return (prefix + body).encode()
    elif profile == "title-abi-oot-sram":
        prefix += "typedef uint32_t u32; typedef int32_t s32;\n"
        prefix += "static int s_dummy = 0;\n#define OS_PHYSICAL_TO_K1(a) ((void *)((uintptr_t)&s_dummy + (uintptr_t)(a)))\n"
        body = '''
int main(void) {
    s32 addr = 0;
    u32 handleType = 1;
    struct { struct { u32 type; u32 baseAddress; } piHandle; } sSsSramContext = { { 0, 0 } };
    struct { u32 type; u32 baseAddress; } *handle = (void *)&sSsSramContext.piHandle;
''' + region + '''
    }
    return handle->baseAddress != (u32)(uintptr_t)&s_dummy;
}
'''
        return (prefix + body).encode()
    elif profile == "title-abi-oot-osmalloc":
        prefix += "typedef uint32_t u32;\n#define ALIGN16(x) (((x) + 15) & ~15)\n"
        prefix += "typedef struct ArenaNode { struct ArenaNode *next; struct ArenaNode *prev; u32 size; int isFree; u32 magic; } ArenaNode;\n"
        body = '''
int main(void) {
    _Alignas(16) unsigned char buf[256];
    void *start = buf + 1;
''' + region + '''
    return ((uintptr_t)firstNode & 0xFu) != 0;
}
'''
        return (prefix + body).encode()
    elif profile in ("title-abi-mm-audio-abi", "title-abi-oot-audio-abi"):
        prefix += "typedef uint32_t u32;\n#define A_ADPCM 1\n#define A_POLEF 2\n#define _SHIFTL(v, s, w) (((u32)(v) & ((1u << (w)) - 1u)) << (s))\n"
        prefix += "typedef union { struct { u32 w0; u32 w1; } words; } Acmd;\n"
        body = region + '''
int main(void) {
    Acmd cmds[2];
    Acmd *pkt = cmds;
    short state[16] = {0};
    aADPCMdec(pkt, 0, state);
    return cmds[0].words.w1 != (u32)(uintptr_t)state;
}
'''
        return (prefix + body).encode()
    elif profile == "title-abi-mm-functions-audiocmd":
        prefix += "typedef uint32_t u32; typedef int32_t s32; typedef float f32;\n"
        prefix += "void AudioThread_QueueCmdF32(u32 opArgs, f32 data) { (void)opArgs; (void)data; }\n"
        prefix += "void AudioThread_QueueCmdS32(u32 opArgs, s32 data) { (void)opArgs; (void)data; }\n"
        prefix += "void AudioThread_QueueCmdPtr(u32 opArgs, void* data) { (void)opArgs; (void)data; }\n" if not original else ""
        body = region + '''
int main(void) {
    int x = 42;
    AudioThread_QueueCmdPtr(0, &x);
    return 0;
}
'''
        return (prefix + body).encode()
    elif profile == "title-abi-mm-audiocmd":
        prefix += "typedef uint32_t u32; typedef int32_t s32;\n"
        prefix += "#define AUDIO_MK_CMD(a,b,c,d) 0u\n#define AUDIOCMD_OP_CHANNEL_SET_SFX_STATE 1\n"
        prefix += "static void *s_last = 0;\n__attribute__((unused)) static void AudioThread_QueueCmdS32(u32 op, s32 d) { (void)op; s_last = (void *)(intptr_t)d; }\n"
        prefix += "__attribute__((unused)) static void AudioThread_QueueCmdPtr(u32 op, void *d) { (void)op; s_last = d; }\n"
        body = region + '''
int main(void) {
    int x = 42;
    AUDIOCMD_CHANNEL_SET_SFX_STATE(0, 0, &x);
    return s_last != &x;
}
'''
        return (prefix + body).encode()
    elif profile in ("title-abi-mm-audio-thread", "title-abi-oot-audio-thread"):
        prefix += "typedef uint32_t u32; typedef void *OSMesg;\n#define OS_MESG_NOBLOCK 0\n"
        prefix += "static OSMesg s_msg = 0;\nstatic void osSendMesg(void *q, OSMesg m, int f) { (void)q;(void)f; s_msg = m; }\n"
        body = '''
int main(void) {
    struct { void *taskStartQueueP; u32 totalTaskCount; } gAudioCtx = { 0, 5u };
''' + region + '''
    return (uintptr_t)s_msg != 5u;
}
'''
        return (prefix + body).encode()
    elif profile in ("title-abi-mm-audio-load", "title-abi-oot-audio-load"):
        prefix += "typedef uint32_t u32; typedef void *OSMesg;\n#define OS_MESG_NOBLOCK 0\n"
        prefix += "static OSMesg s_msg = 0;\n__attribute__((unused)) static void osSendMesg(void *q, OSMesg m, int f) { (void)q;(void)f; s_msg = m; }\n"
        prefix += "__attribute__((unused)) static void AudioLoad_SyncDmaUnkMedium(u32 d, void *r, u32 s, int m) { (void)d;(void)r;(void)s;(void)m; }\n"
        if profile == "title-abi-mm-audio-load":
            body = '''
int main(void) {
    void *arg3 = 0; u32 arg2 = 3u;
''' + region + '''
    return (uintptr_t)s_msg != (3u << 0x18);
}
'''
        else:
            body = '''
int main(void) {
    unsigned char buf[4];
    struct { unsigned char *sampleAddr; u32 size; int medium; } s = { buf, 4u, 0 }, *sample = &s;
    void *sampleAddr = buf;
    if (0) {
''' + region + '''
        sample->medium);
    }
    return 0;
}
'''
        return (prefix + body).encode()
    elif profile in ("title-abi-mm-audio-playback", "title-abi-oot-audio-playback"):
        prefix += "typedef uint32_t u32;\n#define AUDIO_RELOCATED_ADDRESS_START 0x00100000\n"
        body = '''
int main(void) {
    int layer = 0;
    struct { void *parentLayer; } ps = { &layer }, *playbackState = &ps;
    for (int i = 0; i < 1; i++) {
''' + region + '''
        return 0;
    }
    return 1;
}
'''
        return (prefix + body).encode()
    elif profile == "title-abi-mm-seqplayer-filter":
        prefix += "typedef uint32_t u32;\n#define AUDIOCMD_ALL_CHANNELS 0\n"
        prefix += "static uintptr_t s_f = 0;\n#define AUDIOCMD_CHANNEL_SET_FILTER(a,b,c,d) (s_f = (uintptr_t)(d))\n"
        body = '''
int main(void) {
    int flags = 8, seqPlayerIndex = 0; (void)seqPlayerIndex;
    short sSequenceFilter[32] = {0};
''' + region + '''
    return s_f == 0;
}
'''
        return (prefix + body).encode()
    elif profile == "title-abi-mm-synthesis":
        prefix += "typedef uint32_t u32;\n"
        body = '''
int main(void) {
    _Alignas(16) unsigned char buf[32];
    void *samplesToLoadAddr = buf + 3;
    u32 sampleDataChunkAlignPad = 0;
''' + region + '''
    return sampleDataChunkAlignPad != 3u;
}
'''
        return (prefix + body).encode()
    elif profile == "title-abi-mm-sequence":
        prefix += "typedef uint32_t u32; typedef int32_t s32; typedef uint8_t u8;\n#define REVERB_DATA_TYPE_SETTINGS 0\n"
        prefix += "static uintptr_t s_rev = 0;\n#define AUDIOCMD_GLOBAL_SET_REVERB_DATA(a,b,c) (s_rev = (uintptr_t)(c))\n"
        body = '''
int main(void) {
    int reverbIndex = 0; (void)reverbIndex;
    int sResetAudioHeapSeqCmd = 0; (void)sResetAudioHeapSeqCmd;
    int rev0 = 0;
    int *gReverbSettingsTable[1] = { &rev0 };
''' + region + '''
    return s_rev == 0;
}
'''
        return (prefix + body).encode()
    elif profile == "title-abi-oot-synthesis":
        prefix += "typedef uint32_t u32;\n"
        body = '''
int main(void) {
''' + region + '''
    _Static_assert(sizeof(sampleAddr) == sizeof(uintptr_t), "LP64 sampleAddr");
    int x = 1;
    sampleAddr = (uintptr_t)&x;
    return sampleAddr == 0;
}
'''
        return (prefix + body).encode()
    elif profile in ("title-abi-mm-microcode", "title-abi-oot-microcode"):
        prefix += "typedef uint32_t u32;\nstatic unsigned char *gAudioHeap = (unsigned char *)(uintptr_t)0x1000000u;\n"
        body = '''
int main(void) {
    u32 addr = (u32)(uintptr_t)gAudioHeap;
    u32 len = 16u;
''' + region + '''
        return 0;
    }
    return 1;
}
'''
        return (prefix + body).encode()
    elif profile in ("title-abi-seqtable", "title-abi-oot-seqtable"):
        prefix += "#include <stddef.h>\ntypedef uint32_t u32; typedef int8_t s8; typedef int16_t s16;\n"
        prefix += "static unsigned char Sequence_0_Start[4];\nstatic unsigned char Sequence_0_Size[4];\n"
        if profile == "title-abi-oot-seqtable":
            body = region + '''
    s8 medium; s8 cachePolicy; s16 s1; s16 s2; s16 s3;
} AudioTableEntry;
_Static_assert(sizeof(((AudioTableEntry *)0)->romAddr) == sizeof(uintptr_t), "AudioTableEntry.romAddr must be pointer-width");
static AudioTableEntry s_e = { (uintptr_t)Sequence_0_Start, (size_t)Sequence_0_Size, 0, 0, 0, 0, 0 };
int main(void) {
    return s_e.romAddr == 0;
}
'''
        else:
            body = '''
typedef struct { uintptr_t romAddr; size_t size; s8 m; s8 c; s16 s1; s16 s2; s16 s3; } AudioTableEntry;
''' + region + '''
int main(void) {
    AudioTableEntry e[] = { DEFINE_SEQUENCE(Sequence_0, 0, 0, 0, 0) };
    return e[0].romAddr == 0;
}
'''
        return (prefix + body).encode()
    elif profile in ("title-abi-mm-audio-lib", "title-abi-oot-audio-internal"):
        prefix += "#include <stdbool.h>\n#include <stddef.h>\ntypedef uint8_t u8; typedef uint32_t u32; typedef int32_t s32; typedef void ReverbSettings;\n"
        prefix += "__attribute__((unused)) static void AudioHeap_InitReverb(s32 idx, ReverbSettings *s, int b) { (void)idx;(void)s;(void)b; }\n"
        prefix += "#define ALIGN16(x) (((x) + 15) & ~15)\n"
        if profile == "title-abi-mm-audio-lib":
            body = '''
int main(void) {
    s32 reverbIndex = 0;
    s32 data = 0;
    int buf[4];
    (void)buf;
''' + region + '''
    return 0;
}
'''
        else:
            body = '''
int main(void) {
    _Alignas(16) unsigned char buf[64];
    void *ramAddr = buf + 4;
    u32 size = 64;
    struct { unsigned char *curRamAddr; unsigned char *startRamAddr; u32 size; } p, *pool = &p;
''' + region + '''
    return ((uintptr_t)pool->startRamAddr & 0xFu) != 0;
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
