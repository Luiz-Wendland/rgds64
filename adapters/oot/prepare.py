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
            "#include \"rsp_blocks.h\"\nstatic int rgds_run_dl_impl(uint32_t addr, volatile int *yield) {\n    int rgds_tri_run = 0;")
rsp_replace("        op = w0 >> 24;\n",
            "        op = w0 >> 24;\n"
            "        if (op == GX_TRI1 || op == GX_TRI2 || op == GX_QUAD) {\n"
            "            if (!rgds_tri_run) { oot_gpu_tri_run_begin(); rgds_tri_run = 1; }\n"
            "        } else if (rgds_tri_run) { oot_gpu_tri_run_end(); rgds_tri_run = 0; }\n")
# The block tape only observes executed, contiguous commands. On a hit it
# applies the compiled pure-state delta or predecoded triangle run. All
# other ops (and mismatches) execute the unchanged donor dispatch below.
rsp_replace("        gx_touch(pc, 24);",
            """        const int rgds_blocks = rb_epoch && !gx_capturing && !gx_gamma_on &&
            !gx.traceN && !gx_ge_scanning();
        if(rgds_blocks){
            unsigned used=rb_lookup?rb_replay(pc,guard,&rgds_tri_run):0;
            if(used){pc+=used;guard+=used;continue;}
        }else rb_finish();
        gx_touch(pc, 24);""")
rsp_replace("        gx.curCmd = (uint32_t)(uintptr_t)pc;\\n        pc++;".replace("\\n","\n"),
            """        gx.curCmd = (uint32_t)(uintptr_t)pc;
        if(rgds_blocks)rb_record(pc,w0,w1);
        pc++;""")
# Keep lit vertex attributes that are exactly invariant across the poses of
# one task. Always recompute position, projection, clipping and fog. Do not
# approximate camera transforms or use an address as a content identity.
rsp_replace("static void cmd_vtx(uint32_t w0, uint32_t w1) {", """
typedef struct {
    unsigned n, nl, lit;
    float ts[2], ambient[3], direction[7][3], color[7][3];
} RgdsAttrKey;
typedef struct {
    uint64_t epoch;
    uint32_t command;
    RgdsAttrKey key;
    uint8_t raw[GX_VTX_MAX*16];
    float value[GX_VTX_MAX][5];
    float transform[24];
    unsigned full_valid,full_fog;
    GxVtx projected[GX_VTX_MAX];
} RgdsAttrMemo;
static RgdsAttrMemo rgds_attrs[128];
static uint64_t rgds_attr_epoch,rgds_attr_counts[3],rgds_projected_counts[3];
static int rgds_projected_enabled;
void oot_gpu_projected_stats(uint64_t out[3]){memcpy(out,rgds_projected_counts,sizeof rgds_projected_counts);}
void oot_gpu_vertex_memo_stats(uint64_t out[3]){
    memcpy(out,rgds_attr_counts,sizeof rgds_attr_counts);
}
void oot_gpu_vertex_memo_reset(void){
    memset(rgds_attrs,0,sizeof rgds_attrs);
    memset(rgds_attr_counts,0,sizeof rgds_attr_counts);
    memset(rgds_projected_counts,0,sizeof rgds_projected_counts);
    rgds_attr_epoch=0;rgds_projected_enabled=0;
}
static void cmd_vtx(uint32_t w0, uint32_t w1) {""")
rsp_replace("    for (i = 0; i < n; i++) {\n        const uint8_t *p = src + (size_t)i * 16;",
            """
    RgdsAttrMemo *memo=NULL;
    int cached=0;
    float transform[24];
    if(rgds_attr_epoch&&(lit||rgds_projected_enabled)&&!tgen&&!gx_gamma_on&&nl>=0&&nl<=7){
        RgdsAttrKey key;
        memset(&key,0,sizeof key);
        key.n=(unsigned)n;key.nl=(unsigned)nl;key.lit=!!lit;key.ts[0]=tsS;key.ts[1]=tsT;
        if(lit)memcpy(key.ambient,amb,sizeof key.ambient);
        for(int j=0;j<nl;j++){
            memcpy(key.direction[j],ldir[j+1],sizeof key.direction[j]);
            memcpy(key.color[j],lcol[j+1],sizeof key.color[j]);
        }
        size_t bytes=(size_t)n*16;
        unsigned ix=((gx.curCmd>>3)^(gx.curCmd>>13))&127u;
        memo=&rgds_attrs[ix];
        rgds_attr_counts[0]++;
        cached=memo->epoch==rgds_attr_epoch&&memo->command==gx.curCmd&&
            !memcmp(&memo->key,&key,sizeof key)&&!memcmp(memo->raw,src,bytes);
        if(cached){rgds_attr_counts[1]++;rgds_attr_counts[2]+=(unsigned)n;}
        else{
            memo->epoch=rgds_attr_epoch;memo->command=gx.curCmd;memo->full_valid=0;
            memcpy(&memo->key,&key,sizeof key);memcpy(memo->raw,src,bytes);
        }
        if(rgds_projected_enabled){
            memcpy(transform,mp,16*sizeof(float));
            transform[16]=vs0;transform[17]=vs1;transform[18]=vs2;
            transform[19]=vt0;transform[20]=vt1;transform[21]=vt2;
            transform[22]=fogMul;transform[23]=fogOff;
            rgds_projected_counts[0]++;
            if(cached&&memo->full_valid&&memo->full_fog==(unsigned)fog&&
               !memcmp(memo->transform,transform,sizeof transform)){
                memcpy(gx.vtx+v0,memo->projected,(size_t)n*sizeof(GxVtx));
                rgds_projected_counts[1]++;rgds_projected_counts[2]+=(unsigned)n;
                return;
            }
            /* A changed transform must not leave the old projected block
             * marked valid during this execution. */
            memo->full_valid=0;
        }
    }
    for (i = 0; i < n; i++) {
        const uint8_t *p = src + (size_t)i * 16;""")
rsp_replace("        if (lit) {\n            float nx = (float)(int8_t)p[12]",
            """        if(cached){
            const float *q=memo->value[i];
            v->r=q[0];v->g=q[1];v->b=q[2];v->s=q[3];v->t=q[4];
        }else if (lit) {
            float nx = (float)(int8_t)p[12]""")
rsp_replace("        if (fog) {\n            float f;",
            """        if(memo&&!cached){
            float *q=memo->value[i];
            q[0]=v->r;q[1]=v->g;q[2]=v->b;q[3]=v->s;q[4]=v->t;
        }
        if (fog) {
            float f;""")
rsp_replace("        v->valid = 1;\n    }\n    }\n}",
            """        v->valid = 1;
    }
    if(memo&&rgds_projected_enabled){
        memcpy(memo->transform,transform,sizeof transform);
        memcpy(memo->projected,gx.vtx+v0,(size_t)n*sizeof(GxVtx));
        memo->full_fog=(unsigned)fog;memo->full_valid=1;
    }
    }
}""")
code += """
int gx_run_dl(uint32_t addr, volatile int *yield) {
    oot_gpu_tri_run_end();
    rgds_attr_epoch=oot_gpu_vertex_memo_epoch();
    rgds_projected_enabled=rgds_attr_epoch&&oot_gpu_projected_enabled();
    rb_open(oot_gpu_command_block_epoch());
    int rc = rgds_run_dl_impl(addr, yield);
    rb_close();
    rgds_attr_epoch=0;rgds_projected_enabled=0;
    oot_gpu_tri_run_end();
    return rc;
}
"""
(out / "gfx_rsp.c").write_text(code, encoding="utf-8")
