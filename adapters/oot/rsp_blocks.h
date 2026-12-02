/* Included in the generated pinned donor RSP, after emit_tri().
 * A task-local command tape, not a speculative DL walk. Record only commands
 * actually executed by the reference interpreter. Branches, calls, matrix
 * and vertex loads, texture loads, framebuffer operations and FI-replaced
 * commands remain interpreter barriers. A hit validates the original bytes.
 */
#ifndef RGDS_RSP_BLOCKS_H
#define RGDS_RSP_BLOCKS_H
enum { RB_MAX=16, RB_SLOTS=2048, RB_STATE=1, RB_TRI=2 };
enum { RB_GEOM=1, RB_HI=2, RB_LO=4, RB_COMB=8, RB_TEX=16,
       RB_ENV=32, RB_FOG=64, RB_BLEND=128, RB_FILL=256, RB_Z=512 };
typedef struct {uint32_t keep,bits;} RbMask;
typedef struct {
    RbMask geom,hi,lo;
    unsigned fields;
    uint32_t comb0,comb1,fill;
    uint16_t z,dz;
    uint8_t env[4],fog[4],blend[4],level,tile,on,dirty;
    float scale_s,scale_t;
} RbDelta;
typedef struct {
    uint8_t op,count,idx[6],valid;
} RbTri;
typedef struct {
    uint64_t epoch,pass;
    uint32_t addr;
    uint8_t count,kind,nhist;
    GxCmd raw[RB_MAX];
    struct {uint8_t op,count;} hist[RB_MAX];
    union {RbDelta delta;RbTri tri[RB_MAX];} u;
} RbBlock;
static RbBlock rb_table[RB_SLOTS],rb_build;
static uint64_t rb_epoch,rb_pass,rb_last_epoch,rb_counts[6];
static int rb_lookup;
/* builds, state hits, triangle hits, reused commands, changed bytes,
 * dynamic fallback (no compiled block for this command). */
void oot_gpu_command_block_stats(uint64_t out[6]){memcpy(out,rb_counts,sizeof rb_counts);}
void oot_gpu_command_block_reset(void){
    memset(rb_table,0,sizeof rb_table);memset(&rb_build,0,sizeof rb_build);
    memset(rb_counts,0,sizeof rb_counts);rb_epoch=rb_pass=rb_last_epoch=0;rb_lookup=0;
}
static unsigned rb_index(uint32_t addr){
    uint32_t x=addr>>3;x^=x>>11;x*=0x9e3779b1u;x^=x>>16;
    return x&(RB_SLOTS-1u);
}
static int rb_kind(uint32_t w0){
    unsigned op=w0>>24;
    switch(op){
    case GX_TRI1:case GX_TRI2:case GX_QUAD:return RB_TRI;
    case GX_GEOMETRYMODE:case GX_TEXTURE:case GX_RDPSETOTHERMODE:
    case GX_SETCOMBINE:case GX_SETENVCOLOR:case GX_SETFOGCOLOR:
    case GX_SETBLENDCOLOR:case GX_SETFILLCOLOR:case GX_SETPRIMDEPTH:
    case GX_SPNOOP:case GX_RDPNOOP:case GX_RDPLOADSYNC:case GX_RDPPIPESYNC:
    case GX_RDPTILESYNC:case GX_RDPFULLSYNC:case GX_LINE3D:return RB_STATE;
    case GX_SETOTHERMODE_L:case GX_SETOTHERMODE_H:{
        unsigned len=(w0&255u)+1u,off=(w0>>8)&255u;
        return len<=32u&&off<=32u-len?RB_STATE:0;
    }
    default:return 0;
    }
}
static void rb_mask(RbMask *m,uint32_t keep,uint32_t bits){
    m->bits=(m->bits&keep)|bits;m->keep&=keep;
}
static void rb_rgba(uint8_t out[4],uint32_t w){
    out[0]=(uint8_t)(w>>24);out[1]=(uint8_t)(w>>16);out[2]=(uint8_t)(w>>8);out[3]=(uint8_t)w;
}
static void rb_compile_state(RbDelta *d,uint32_t w0,uint32_t w1){
    unsigned op=w0>>24;
    switch(op){
    case GX_GEOMETRYMODE:d->fields|=RB_GEOM;rb_mask(&d->geom,w0&0xffffffu,w1);break;
    case GX_RDPSETOTHERMODE:
        d->fields|=RB_HI|RB_LO;rb_mask(&d->hi,0,w0&0xffffffu);rb_mask(&d->lo,0,w1);d->dirty=1;break;
    case GX_SETOTHERMODE_L:case GX_SETOTHERMODE_H:{
        unsigned len=(w0&255u)+1u,shift=32u-((w0>>8)&255u)-len;
        uint32_t mask=len==32u?UINT32_MAX:((UINT32_C(1)<<len)-1u)<<shift;
        if(op==GX_SETOTHERMODE_H){d->fields|=RB_HI;rb_mask(&d->hi,~mask,w1&mask);d->dirty=1;}
        else {d->fields|=RB_LO;rb_mask(&d->lo,~mask,w1&mask);}
        break;
    }
    case GX_TEXTURE:{
        unsigned sc=w1>>16,tc=w1&65535u;
        d->fields|=RB_TEX;d->level=(w0>>11)&7;d->tile=(w0>>8)&7;d->on=(w0>>1)&127;
        d->scale_s=sc==65535u?1.0f:(float)sc/65536.0f;
        d->scale_t=tc==65535u?1.0f:(float)tc/65536.0f;d->dirty=1;break;
    }
    case GX_SETCOMBINE:d->fields|=RB_COMB;d->comb0=w0&0xffffffu;d->comb1=w1;break;
    case GX_SETENVCOLOR:d->fields|=RB_ENV;rb_rgba(d->env,w1);break;
    case GX_SETFOGCOLOR:d->fields|=RB_FOG;rb_rgba(d->fog,w1);break;
    case GX_SETBLENDCOLOR:d->fields|=RB_BLEND;rb_rgba(d->blend,w1);break;
    case GX_SETFILLCOLOR:d->fields|=RB_FILL;d->fill=w1;break;
    case GX_SETPRIMDEPTH:d->fields|=RB_Z;d->z=(uint16_t)(w1>>16);d->dz=(uint16_t)w1;break;
    default:break; /* only the proven inert commands admitted by rb_kind */
    }
}
static void rb_apply_state(const RbDelta *d){
    unsigned f=d->fields;
    if(f&RB_GEOM)gx.geom=(gx.geom&d->geom.keep)|d->geom.bits;
    if(f&RB_HI)gx.omH=(gx.omH&d->hi.keep)|d->hi.bits;
    if(f&RB_LO)gx.omL=(gx.omL&d->lo.keep)|d->lo.bits;
    if(f&RB_COMB){gx.combW0=d->comb0;gx.combW1=d->comb1;}
    if(f&RB_TEX){gx.texLevel=d->level;gx.texTile=d->tile;gx.texOn=d->on;gx.texScaleS=d->scale_s;gx.texScaleT=d->scale_t;}
    if(f&RB_ENV)memcpy(gx.env,d->env,4);
    if(f&RB_FOG)memcpy(gx.fogc,d->fog,4);
    if(f&RB_BLEND)memcpy(gx.blendc,d->blend,4);
    if(f&RB_FILL)gx.fillColor=d->fill;
    if(f&RB_Z){gx.primZ=d->z;gx.primDZ=d->dz;}
    if(d->dirty)gx.texDirty=1;
}
static void rb_compile_tri(RbTri *t,uint32_t w0,uint32_t w1){
    t->op=(uint8_t)(w0>>24);t->count=t->op==GX_TRI1?1:2;t->valid=0;
    for(unsigned j=0;j<t->count;j++){
        uint32_t w=j?w1:w0;
        unsigned a=(w>>17)&127u,b=(w>>9)&127u,c=(w>>1)&127u;
        t->idx[j*3]=(uint8_t)a;t->idx[j*3+1]=(uint8_t)b;t->idx[j*3+2]=(uint8_t)c;
        if(a<GX_VTX_MAX&&b<GX_VTX_MAX&&c<GX_VTX_MAX)t->valid|=1u<<j;
    }
}
static int rb_range(uintptr_t addr,unsigned n){
    size_t bytes=(size_t)n*sizeof(GxCmd);
    return addr>=UINT32_C(0x80000000)&&addr<=gx_ram_end&&bytes<=gx_ram_end-addr&&
           !(addr&7u)&&bytes<=4096u-(addr&4095u);
}
static void rb_finish(void){
    RbBlock *b=&rb_build;
    if(b->count>=2){
        RbBlock *dst=&rb_table[rb_index(b->addr)];
        *dst=*b;rb_counts[0]++;
    }
    b->count=0;
}
static void rb_open(uint64_t epoch){
    rb_build.count=0;rb_epoch=epoch;
    if(++rb_pass==0){oot_gpu_command_block_reset();rb_pass=1;rb_epoch=epoch;}
    rb_lookup=epoch&&epoch==rb_last_epoch;rb_last_epoch=epoch;
}
static void rb_close(void){rb_finish();rb_epoch=0;rb_lookup=0;}
static void rb_record(const GxCmd *pc,uint32_t w0,uint32_t w1){
    RbBlock *b=&rb_build;
    uintptr_t addr=(uintptr_t)pc;
    int kind=rb_kind(w0);
    if(!kind||!rb_range(addr,1)){rb_finish();return;}
    if(b->count&&(b->kind!=kind||addr!=(uintptr_t)b->addr+b->count*sizeof(GxCmd)||
       b->count==RB_MAX||!rb_range(b->addr,b->count+1)))rb_finish();
    if(!b->count){
        memset(b,0,sizeof *b);b->addr=(uint32_t)addr;b->epoch=rb_epoch;b->pass=rb_pass;b->kind=(uint8_t)kind;
        if(kind==RB_STATE)b->u.delta.geom.keep=b->u.delta.hi.keep=b->u.delta.lo.keep=UINT32_MAX;
    }
    unsigned i=b->count++;
    b->raw[i]=(GxCmd){w0,w1};
    if(kind==RB_TRI)rb_compile_tri(&b->u.tri[i],w0,w1);
    else{
        rb_compile_state(&b->u.delta,w0,w1);
        unsigned op=w0>>24,j=0;while(j<b->nhist&&b->hist[j].op!=op)j++;
        if(j==b->nhist){b->hist[j].op=(uint8_t)op;b->nhist++;}
        b->hist[j].count++;
    }
}
static unsigned rb_replay(const GxCmd *pc,unsigned guard,int *tri_run){
    uintptr_t addr=(uintptr_t)pc;
    if(!rb_range(addr,1))return 0;
    RbBlock *b=&rb_table[rb_index((uint32_t)addr)];
    if(!b->count||b->epoch!=rb_epoch||b->addr!=addr||b->pass==rb_pass){rb_counts[5]++;return 0;}
    unsigned n=b->count;
    /* Respect the original command limit and the 128-command deadline
     * cadence. No lookahead outside a previously executed page. */
    if(n>4000000u-guard||n>128u-(guard&127u)||!rb_range(addr,n))return 0;
    if(memcmp(pc,b->raw,n*sizeof *pc)){b->count=0;rb_counts[4]++;return 0;}
    rb_finish();
    /* rb_finish may replace the indexed slot. Use a local descriptor only
     * when a preceding recorded block hashes to the same slot. In that
     * case defer to the reference path instead of replaying new data. */
    if(b->epoch!=rb_epoch||b->addr!=addr||b->pass==rb_pass||b->count!=n)return 0;
    if(b->kind==RB_STATE){
        if(*tri_run){oot_gpu_tri_run_end();*tri_run=0;}
        rb_apply_state(&b->u.delta);
        gx.nCmd+=n;gx.curCmd=(uint32_t)(addr+(n-1)*sizeof *pc);
        for(unsigned i=0;i<b->nhist;i++)gx.opHist[b->hist[i].op]+=b->hist[i].count;
        rb_counts[1]++;
    }else{
        if(!*tri_run){oot_gpu_tri_run_begin();*tri_run=1;}
        for(unsigned i=0;i<n;i++){
            const RbTri *t=&b->u.tri[i];
            gx.curCmd=(uint32_t)(addr+i*sizeof *pc);gx.nCmd++;gx.opHist[t->op]++;
            for(unsigned j=0;j<t->count;j++){
                if(t->valid&(1u<<j))emit_tri(t->idx[j*3],t->idx[j*3+1],t->idx[j*3+2]);
                else gx.nBad++;
            }
        }
        rb_counts[2]++;
    }
    rb_counts[3]+=n;
    return n;
}
#endif
