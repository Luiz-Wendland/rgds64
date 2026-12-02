#include "gpu-timer.h"
#include <EGL/egl.h>
#include <stdio.h>
#include <string.h>
/* Khronos EXT_disjoint_timer_query enums. All query entry points are
 * dynamically resolved only if advertised by this particular context. */
#define TIME_ELAPSED_EXT 0x88BFu
#define GPU_DISJOINT_EXT 0x8FBBu
#define QUERY_RESULT_EXT 0x8866u
#define QUERY_AVAILABLE_EXT 0x8867u
int rg64_gpu_timer_init(rg64_gpu_timer *t){
    if(!t->requested)return 1;
    GLint n=0;glGetIntegerv(GL_NUM_EXTENSIONS,&n);
    int supported=0;
    for(GLint i=0;i<n;i++){
        const GLubyte *s=glGetStringi(GL_EXTENSIONS,(GLuint)i);
        if(s&&!strcmp((const char*)s,"GL_EXT_disjoint_timer_query")){supported=1;break;}
    }
    if(!supported)return 1;
#define LOAD(field,signature,name) t->field=(void (GL_APIENTRYP) signature)eglGetProcAddress(name)
    LOAD(gen,(GLsizei,GLuint *),"glGenQueriesEXT");
    LOAD(del,(GLsizei,const GLuint *),"glDeleteQueriesEXT");
    LOAD(begin,(GLenum,GLuint),"glBeginQueryEXT");
    LOAD(end,(GLenum),"glEndQueryEXT");
    LOAD(available,(GLuint,GLenum,GLuint *),"glGetQueryObjectuivEXT");
    LOAD(result,(GLuint,GLenum,GLuint64 *),"glGetQueryObjectui64vEXT");
#undef LOAD
    t->integer=glGetIntegerv;
    if(!t->gen||!t->del||!t->begin||!t->end||!t->available||!t->result)return 1;
    t->gen(RG64_TIMER_SLOTS,t->ids);
    for(unsigned i=0;i<RG64_TIMER_SLOTS;i++)if(!t->ids[i]){
        t->del(RG64_TIMER_SLOTS,t->ids);memset(t->ids,0,sizeof t->ids);return 0;
    }
    t->enabled=1;return 1;
}
void rg64_gpu_timer_poll(rg64_gpu_timer *t){
    if(!t->enabled||t->active)return;
    GLint disjoint=0;t->integer(GPU_DISJOINT_EXT,&disjoint);
    if(disjoint){
        t->disjoints++;
        for(unsigned i=0;i<t->count;i++)t->invalid[(t->head+i)%RG64_TIMER_SLOTS]=1;
    }
    /* Oldest first, at most the bounded ring size. Never fetch a result
     * before QUERY_RESULT_AVAILABLE. Pending slots are not overwritten. */
    while(t->count){
        unsigned i=t->head;GLuint ready=0;
        t->available(t->ids[i],QUERY_AVAILABLE_EXT,&ready);
        if(!ready)break;
        if(t->invalid[i])t->discarded++;
        else{
            GLuint64 ns=0;t->result(t->ids[i],QUERY_RESULT_EXT,&ns);
            /* A disjoint may occur while collecting the available sample.
             * Recheck before accounting; invalidate all other pending work. */
            disjoint=0;t->integer(GPU_DISJOINT_EXT,&disjoint);
            if(disjoint){
                t->disjoints++;t->discarded++;
                for(unsigned j=1;j<t->count;j++)t->invalid[(i+j)%RG64_TIMER_SLOTS]=1;
            }else{t->samples[t->kind[i]]++;t->ns[t->kind[i]]+=(uint64_t)ns;}
        }
        t->head=(i+1)%RG64_TIMER_SLOTS;t->count--;
    }
}
int rg64_gpu_timer_begin(rg64_gpu_timer *t,unsigned kind){
    if(!t->enabled||t->active||kind>=RG64_TIMER_KINDS)return 0;
    rg64_gpu_timer_poll(t);
    if(t->count==RG64_TIMER_SLOTS){t->dropped++;return 0;}
    unsigned i=(t->head+t->count)%RG64_TIMER_SLOTS;
    t->kind[i]=kind;t->invalid[i]=0;t->begin(TIME_ELAPSED_EXT,t->ids[i]);t->active=1;return 1;
}
void rg64_gpu_timer_end(rg64_gpu_timer *t){
    if(!t->active)return;
    t->end(TIME_ELAPSED_EXT);t->active=0;t->count++;
}
void rg64_gpu_timer_destroy(rg64_gpu_timer *t,int current){
    if(!t->enabled||!current)return;
    if(t->active)rg64_gpu_timer_end(t);
    rg64_gpu_timer_poll(t);
    /* Pending results are intentionally not drained by a wait. */
    t->del(RG64_TIMER_SLOTS,t->ids);
}
void rg64_gpu_timer_report(const rg64_gpu_timer *t){
    if(!t->requested)return;
    static const char *const names[]={"draw","color_copy","depth_copy","aux_copy","present","probe"};
    fprintf(stderr,"[rg64-gpu-timer] supported=%u pending=%u dropped=%llu discarded=%llu disjoints=%llu",
        t->enabled,t->count,(unsigned long long)t->dropped,(unsigned long long)t->discarded,
        (unsigned long long)t->disjoints);
    for(unsigned k=0;k<RG64_TIMER_KINDS;k++)
        fprintf(stderr," %s_samples=%llu %s_gpu_ns=%llu",names[k],
            (unsigned long long)t->samples[k],names[k],(unsigned long long)t->ns[k]);
    fputc('\n',stderr);
}
