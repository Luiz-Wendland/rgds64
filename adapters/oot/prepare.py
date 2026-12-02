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
        # SETTIMG selects a base address; it does not read texture bytes.
        # Synchronize only the actual safe source span immediately before
        # LOADBLOCK/LOADTILE/LOADTLUT accesses it, including row offsets.
        anchor = "            gx_hr_reading(gx.timg.addr); /* textura tirada da tela: a tela do N64 tem que estar em dia */"
        if code.count(anchor) != 1:
            raise SystemExit("unsupported donor SETTIMG hook")
        code = code.replace(anchor, "            /* source synchronization deferred to src_safe */")
        anchor = "    ok = src_ok(p, n);"
        if code.count(anchor) != 1:
            raise SystemExit("unsupported donor texture source hook")
        code = code.replace(anchor, anchor + """
    if (!oot_gpu_reading_range(p, ok)) {
        memset(g_bounce, 0, n);
        return g_bounce; /* adapter is failed; never consume stale GPU data */
    }""")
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
code = code.replace(anchor, anchor + "                if (oot_gpu_port_command(w1,w0)) { if (oot_gpu_fi_abort_requested()) return 1; break; }\n")
# Only read-only poses poll an absolute deadline, once per 128 commands.
# The canonical list never polls the clock or aborts for an FI budget.
anchor = "    uint32_t guard = 0;\n"
if code.count(anchor) != 1:
    raise SystemExit("unsupported RSP guard")
code = code.replace(anchor, anchor + "    const int rgds_fi_poll = oot_gpu_readonly_intermediate();\n")
anchor = "        uint32_t w0, w1, op;\n"
if code.count(anchor) != 1:
    raise SystemExit("unsupported RSP dispatch")
code = code.replace(anchor, anchor + "        if (rgds_fi_poll && !(guard & 127u) && oot_gpu_fi_abort_requested()) return 1;\n")
# The S2DEX2/F3DZEX switch resets the RSP's fog range, not the
# RDP fog color or previously transformed vertices. Without this, newly
# loaded geometry inherits fog from before the switch (GLideN64 #640).
anchor = "            case GX_LOAD_UCODE:\n"
if code.count(anchor) != 1:
    raise SystemExit("unsupported RSP microcode load dispatch")
code = code.replace(anchor, anchor + "                gx.fogMul = gx.fogOff = 0;\n")
# OoT F3DZEX2 2.06H's clip overlay copies surviving vertices by index
# and interpolates stored RGBA on a new edge vertex, with fog writeback
# disabled during clipping. Apply this to positive-W lateral clips.
# Retain the donor's behind-camera fallback and its RGB policy.
def rsp_replace(old, new):
    global code
    if code.count(old) != 1:
        raise SystemExit("unsupported RSP fog clipping anchor: " + old)
    code = code.replace(old, new)

rsp_replace("const GxVtx *b, float k) {", "const GxVtx *b, float k, int stored_fog) {")
rsp_replace("    o->a = a->a + (b->a - a->a) * kc;",
            "    o->a = a->a + (b->a - a->a) * (stored_fog ? k : kc);")
rsp_replace("static void project(GxVtx *v) {", "static void project(GxVtx *v, int stored_fog) {")
rsp_replace("    if (gx.geom & GX_G_FOG) {\n        /* neblina do ponto novo",
            "    if (!stored_fog && (gx.geom & GX_G_FOG)) {\n        /* neblina do ponto novo")
rsp_replace("static int clip_poly(GxVtx *out, const GxVtx *in, int n, int plane) {",
            "static int clip_poly(GxVtx *out, const GxVtx *in, int n, int plane, int stored_fog) {")
rsp_replace("cur, nxt, dc / (dc - dn));", "cur, nxt, dc / (dc - dn), stored_fog);")
rsp_replace("nxt, cur, dn / (dn - dc));", "nxt, cur, dn / (dn - dc), stored_fog);")
rsp_replace("        GxVtx pa[16], pb[16];",
            "        GxVtx pa[16], pb[16];\n"
            "        const int stored_fog = (gx.geom & GX_G_FOG) &&\n"
            "            a->w >= W_EPS && b->w >= W_EPS && c->w >= W_EPS;")
rsp_replace("clip_poly(pb, pa, m, pl);", "clip_poly(pb, pa, m, pl, stored_fog);")
rsp_replace("            project(&pa[k]);", "            project(&pa[k], stored_fog);")
rsp_replace("        gx_batch_flush(); /* a fila do caminho rapido termina junto com a tarefa */",
            "        if (!oot_gpu_readonly_intermediate()) gx_batch_flush();")
# Keep resolved material/target state for contiguous triangle commands only.
# Every other opcode (including nested DL calls/returns) is a barrier.
# The wrapper resets the run on every exit, including deadline aborts.
rsp_replace("int gx_run_dl(uint32_t addr, volatile int *yield) {",
            "static int rgds_run_dl_impl(uint32_t addr, volatile int *yield) {\\n    int rgds_tri_run = 0;")
rsp_replace("        op = w0 >> 24;\\n",
            "        op = w0 >> 24;\\n"
            "        if (op == GX_TRI1 || op == GX_TRI2 || op == GX_QUAD) {\\n"
            "            if (!rgds_tri_run) { oot_gpu_tri_run_begin(); rgds_tri_run = 1; }\\n"
            "        } else if (rgds_tri_run) { oot_gpu_tri_run_end(); rgds_tri_run = 0; }\\n")
code += """
int gx_run_dl(uint32_t addr, volatile int *yield) {
    oot_gpu_tri_run_end();
    int rc = rgds_run_dl_impl(addr, yield);
    oot_gpu_tri_run_end();
    return rc;
}
"""
(out / "gfx_rsp.c").write_text(code, encoding="utf-8")
