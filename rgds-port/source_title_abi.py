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
}


def need(ok, message):
    if not ok:
        raise ValueError(message)


def fixture(text, profile, original=False):
    if original:
        region = ORIGINAL[profile]
        need(text.count(region) == 1, "original title region missing or ambiguous")
    else:
        need(text.count(START) == text.count(END) == 1, "native title region missing or ambiguous")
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
    elif profile == "title-oot-icon-vrom":
        prefix += 'typedef uint8_t u8;\n#include "port/include/3ds_segment_consts.h"\n'
        body = '''
int main(void) {
    return (uintptr_t)_icon_item_staticSegmentRomStart != 0x007bd000u ||
           (uintptr_t)_icon_item_24_staticSegmentRomStart != 0x00846000u;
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
    else:
        raise ValueError("unknown title ABI profile")
    return (prefix + region + "\n" + body).encode()


def check(scratch, tree, source, row):
    profile = row["test_profile"]
    original = fixture((source / row["path"]).read_text(), profile, True)
    converted = fixture((tree / row["path"]).read_text(), profile)
    p = scratch / "title-abi.c"
    exe = scratch / "title-abi"
    p.write_bytes(original)
    flags = ["-std=gnu11", "-Wall", "-Wextra", "-Werror"]
    bad = subprocess.run(["cc", *flags, "-I", str(source), "-I", str(source / "include"), str(p), "-o", str(exe)], capture_output=True)
    need(bad.returncode != 0, "original title ABI region must fail")
    p.write_bytes(converted)
    for extra in ([[], ["-DRGDS_TITLE_DEBUG"]] if profile == "title-oot-constants" else [[]]):
        subprocess.run(["cc", *flags, *extra, "-I", str(tree), "-I", str(tree / "include"), str(p), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    return {"host_lp64": "PASS", "negative_original": "PASS", "scope": "exact title ABI source region; not whole TU or runtime"}, converted
