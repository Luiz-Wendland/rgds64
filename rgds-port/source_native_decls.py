"""Exact source-region checks for native title declarations and pointer identity."""
import subprocess

MATH_ANCHOR = "#define ULTRA64_H"
AUDIO_ANCHOR = "#define IS_SEQUENCE_CHANNEL_VALID(ptr) ((u32)(ptr) != (u32)&gAudioCtx.sequenceChannelNone)"
FIXED_POINT_ANCHOR = "s32 lroundf(f32 x);\ns32 lround(f64 x);"
AUDIO_RELOC_ANCHOR = """#ifdef __3DS__
// PORT (2026-10-01): "is this pointer relocated?" - on the N64 relocated pointers are KSEG0 (>= 0x80000000) and
// unrelocated ones are offsets into the loaded data. Every 3DS address is below 0x80000000, so the stock test
// rejected every relocated pointer: Audio_GetSoundEffect / Audio_GetDrum always returned NULL (every voice -
// Navi, Link - and every drum silent: the note was muted and ended in its first tick). Offsets are well under
// 1 MB; every 3DS data address (the loaded image starts at 0x00100000) is at or above it.
#define AUDIO_RELOCATED_ADDRESS_START 0x00100000
#else
#define AUDIO_RELOCATED_ADDRESS_START K0BASE
#endif"""
START = "/* RGDS native declarations begin */"
END = "/* RGDS native declarations end */"


def need(ok, message):
    if not ok:
        raise ValueError(message)


def _extract_region(text, marker=None):
    blocks = []
    pos = 0
    while True:
        i = text.find(START, pos)
        if i < 0:
            break
        j = text.find(END, i + len(START))
        need(j >= 0, "unclosed native declaration region")
        blocks.append(text[i:j + len(END)])
        pos = j + len(END)
    need(bool(blocks), "native declaration region missing")
    if marker is None:
        need(len(blocks) == 1, "native declaration region ambiguous")
        return blocks[0]
    matched = [b for b in blocks if marker in b]
    need(len(matched) == 1, "expected exactly one native declaration region for " + marker)
    return matched[0]


def fixture(text, profile, original=False):
    if original:
        anchors = {
            "title-mm-math": MATH_ANCHOR,
            "title-oot-channel": AUDIO_ANCHOR,
            "title-native-mm-fixed-point": FIXED_POINT_ANCHOR,
            "title-native-oot-audio-reloc": AUDIO_RELOC_ANCHOR,
        }
        region = anchors[profile]
        need(text.count(region) == 1, "original declaration region differs: " + profile)
    else:
        marker = "AUDIO_RELOCATED_ADDRESS_START" if profile == "title-native-oot-audio-reloc" else (
            "IS_SEQUENCE_CHANNEL_VALID" if profile == "title-oot-channel" else None
        )
        region = _extract_region(text, marker)
    prefix = "#define PORT_RGDS_NATIVE 1\n#include <stdint.h>\n"
    if profile == "title-mm-math":
        # Deliberately avoid extension-only host constants so the donor's
        # original missing definitions cannot pass accidentally on new libc.
        prefix += "#undef M_PIf\n#undef M_SQRT2f\n#undef M_SQRT1_2f\n"
        body = '''
_Static_assert(SHRT_MAX == 32767, "N64 angle denominator");
int main(void) {
    return M_PIf != 3.14159265358979323846f ||
           M_SQRT2f != 1.41421356237309504880f ||
           M_SQRT1_2f != 0.70710678118654752440f || FLT_MAX < 3.4e38f;
}
'''
    elif profile == "title-oot-channel":
        prefix += "typedef uint32_t u32; typedef struct { int id; } SequenceChannel;\nstatic struct { SequenceChannel sequenceChannelNone; } gAudioCtx;\n"
        body = '''
int main(void) {
    SequenceChannel other = { 1 };
    SequenceChannel *refs[] = { &gAudioCtx.sequenceChannelNone, &other };
    int i = 0;
    if (IS_SEQUENCE_CHANNEL_VALID(refs[i++]) || i != 1) return 1;
    if (!IS_SEQUENCE_CHANNEL_VALID(refs[i++]) || i != 2) return 2;
    uintptr_t a = (uintptr_t)&gAudioCtx.sequenceChannelNone;
    SequenceChannel *distinct = (SequenceChannel *)(a ^ ((uintptr_t)1 << 32));
    return !IS_SEQUENCE_CHANNEL_VALID(distinct);
}
'''
    elif profile == "title-native-mm-fixed-point":
        prefix += "#include <math.h>\ntypedef int32_t s32; typedef float f32; typedef double f64;\n"
        body = '''
int main(void) {
    return lroundf(2.6f) != 3L || lround(-2.6) != -3L;
}
'''
    elif profile == "title-native-oot-audio-reloc":
        prefix += "#define K0BASE 0x80000000u\n"
        body = '''
int main(void) {
    return AUDIO_RELOCATED_ADDRESS_START != 0x00100000u;
}
'''
    else:
        raise ValueError("unknown native declaration fixture: " + profile)
    return (prefix + region + "\n" + body).encode()


def check(scratch, tree, source, row):
    profile = row["test_profile"]
    old = fixture((source / row["path"]).read_text(), profile, True)
    new = fixture((tree / row["path"]).read_text(), profile)
    unit = scratch / "native-decl.c"
    exe = scratch / "native-decl"
    flags = ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=undefined"]
    link_flags = ["-lm"] if profile == "title-native-mm-fixed-point" else []
    unit.write_bytes(old)
    bad = subprocess.run(["cc", *flags, unit, *link_flags, "-o", exe], capture_output=True)
    if bad.returncode == 0 and profile == "title-native-oot-audio-reloc":
        run_old = subprocess.run([exe], capture_output=True)
        need(run_old.returncode != 0, "original audio reloc threshold unexpectedly passed")
    else:
        need(bad.returncode != 0, "original source region unexpectedly passed: " + profile)
    unit.write_bytes(new)
    subprocess.run(["cc", *flags, unit, *link_flags, "-o", exe], check=True)
    subprocess.run([exe], check=True)
    return {"host_lp64": "PASS", "ubsan": "PASS", "negative_original": "PASS",
            "scope": "exact native declaration region; no whole-TU or runtime claim"}, new
