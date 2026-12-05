"""Exact source-region checks for native title declarations and pointer identity."""
import subprocess

MATH_ANCHOR = "#define ULTRA64_H"
AUDIO_ANCHOR = "#define IS_SEQUENCE_CHANNEL_VALID(ptr) ((u32)(ptr) != (u32)&gAudioCtx.sequenceChannelNone)"
START = "/* RGDS native declarations begin */"
END = "/* RGDS native declarations end */"


def need(ok, message):
    if not ok:
        raise ValueError(message)


def fixture(text, profile, original=False):
    if original:
        region = MATH_ANCHOR if profile == "title-mm-math" else AUDIO_ANCHOR
        need(text.count(region) == 1, "original declaration region differs")
    else:
        need(text.count(START) == text.count(END) == 1, "native declaration region differs")
        region = text[text.index(START):text.index(END) + len(END)]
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
    else:
        raise ValueError("unknown native declaration fixture")
    return (prefix + region + "\n" + body).encode()


def check(scratch, tree, source, row):
    profile = row["test_profile"]
    old = fixture((source / row["path"]).read_text(), profile, True)
    new = fixture((tree / row["path"]).read_text(), profile)
    unit = scratch / "native-decl.c"
    exe = scratch / "native-decl"
    flags = ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=undefined"]
    unit.write_bytes(old)
    bad = subprocess.run(["cc", *flags, unit, "-o", exe], capture_output=True)
    need(bad.returncode != 0, "original source region unexpectedly passed")
    unit.write_bytes(new)
    subprocess.run(["cc", *flags, unit, "-o", exe], check=True)
    subprocess.run([exe], check=True)
    return {"host_lp64": "PASS", "ubsan": "PASS", "negative_original": "PASS",
            "scope": "exact native declaration region; no whole-TU or runtime claim"}, new
