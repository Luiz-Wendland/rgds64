#!/usr/bin/env python3
"""Make instrumented copies of the pinned donor; never modify its checkout."""
from pathlib import Path
import sys

src, out = map(Path, sys.argv[1:])
out.mkdir(parents=True, exist_ok=True)
hooks = {
    "gfx_tri.c": [
        ("void gx_draw_tri(const GxVtx *a, const GxVtx *b, const GxVtx *c) {",
         "oot_gpu_tri(a,b,c); return;"),
    ],
    "gfx_rdp.c": [
        ("void gx_fillrect(uint32_t w0, uint32_t w1) {", "oot_gpu_fill(w0,w1); return;"),
        ("void gx_texrect(uint32_t w0, uint32_t w1, uint32_t h1, uint32_t h2, int flip) {",
         "oot_gpu_rect(w0,w1,h1,h2,flip); return;"),
    ],
    "gfx_hires.c": [
        ("void gx_hr_reading(const void *p) {", "oot_gpu_reading(p); return;"),
        ("void gx_hr_retarget(void) {", """if (oot_gpu_readonly_intermediate()) {
        gx.cle=0; gx.cimg.addr=gx.cimgRaw; gx.cimg.width=gx.cimgRawW;
        gx.zimg=gx.zimgRaw; gx.hrActive=0; gx.rs=1.0f;
        gx_hr_scissor(); gx_hr_viewport(); return;
    }"""),
    ],
}
for name, replacements in hooks.items():
    code = (src / name).read_text(encoding="utf-8")
    anchor = '#include "gfx_priv.h"'
    if code.count(anchor) != 1:
        raise SystemExit(f"unexpected include in {name}")
    code = code.replace(anchor, anchor + '\n#include "oot_gpu_hooks.h"')
    for anchor, body in replacements:
        if code.count(anchor) != 1:
            raise SystemExit(f"unsupported donor revision: {name}: {anchor}")
        code = code.replace(anchor, anchor + "\n    " + body)
    if name == "gfx_rdp.c":
        anchor = "void gx_bg_rect(uint32_t w1, int copy) {"
        if code.count(anchor) != 1:
            raise SystemExit("unsupported donor background")
        code = code.replace(anchor, "void gx_bg_rect_reference(uint32_t w1, int copy) {")
        code += "\nvoid gx_bg_rect(uint32_t w1, int copy) { oot_gpu_bg(w1,copy); }\n"
        # A restored tmemGen can equal a prior task's generation even when
        # its TMEM content differs. Drop only the fast per-tile memo, not
        # the donor's content-keyed cache or its valid hash hints.
        if code.count("} g_memo[8];") != 1:
            raise SystemExit("unsupported donor texture memo")
        code += """
void oot_gpu_reset_cpu_texture_memo(void) {
    memset(g_memo, 0, sizeof g_memo);
    gx.rtex[0] = gx.rtex[1] = NULL;
    gx.texDirty = 1;
}
"""
    (out / name).write_text(code, encoding="utf-8")
# The original gx_render initializes RDP on first call, AFTER the replay has
# restored capture state. Initialize explicitly before gx_cap_load instead.
code = (src / "gfx_rsp.c").read_text(encoding="utf-8")
anchor = """    static int inited;
    if (!inited) {
        gx_rdp_init();
        inited = 1;
    }
    gx_reset_frame();"""
if code.count(anchor) != 1:
    raise SystemExit("unsupported gx_render init")
code = code.replace(anchor, "    gx_reset_frame();")
include = '#include "gfx_priv.h"'
if code.count(include) != 1:
    raise SystemExit("unexpected RSP include")
code = code.replace(include, include + '\n#include "oot_gpu_hooks.h"')
anchor = "            case GX_NOOP:\n"
if code.count(anchor) != 1:
    raise SystemExit("unsupported RSP no-op dispatch")
code = code.replace(anchor, anchor + "                if (oot_gpu_port_command(w1,w0)) break;\n")
anchor = "        gx_batch_flush(); /* a fila do caminho rapido termina junto com a tarefa */"
if code.count(anchor) != 1:
    raise SystemExit("unsupported RSP batch tail")
code = code.replace(anchor, "        if (!oot_gpu_readonly_intermediate()) gx_batch_flush();")
(out / "gfx_rsp.c").write_text(code, encoding="utf-8")
