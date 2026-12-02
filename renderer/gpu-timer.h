#ifndef RG64_GPU_TIMER_H
#define RG64_GPU_TIMER_H
#include <GLES3/gl3.h>
#include <stdint.h>
enum { RG64_TIMER_DRAW,RG64_TIMER_COLOR_COPY,RG64_TIMER_DEPTH_COPY,
       RG64_TIMER_AUX_COPY,RG64_TIMER_PRESENT,RG64_TIMER_PROBE,RG64_TIMER_KINDS };
enum { RG64_TIMER_SLOTS=16 };
/* Private diagnostic, context-owned. These are the EXT query signatures,
 * loaded at runtime; no dependency on extension symbols in the SDK DSO. */
typedef struct {
    void (GL_APIENTRYP gen)(GLsizei,GLuint *);
    void (GL_APIENTRYP del)(GLsizei,const GLuint *);
    void (GL_APIENTRYP begin)(GLenum,GLuint);
    void (GL_APIENTRYP end)(GLenum);
    void (GL_APIENTRYP available)(GLuint,GLenum,GLuint *);
    void (GL_APIENTRYP result)(GLuint,GLenum,GLuint64 *);
    void (GL_APIENTRYP integer)(GLenum,GLint *);
    GLuint ids[RG64_TIMER_SLOTS];
    unsigned kind[RG64_TIMER_SLOTS],invalid[RG64_TIMER_SLOTS];
    unsigned head,count,active,enabled,requested;
    uint64_t samples[RG64_TIMER_KINDS],ns[RG64_TIMER_KINDS];
    uint64_t dropped,discarded,disjoints;
} rg64_gpu_timer;
int rg64_gpu_timer_init(rg64_gpu_timer *t);
void rg64_gpu_timer_poll(rg64_gpu_timer *t);
int rg64_gpu_timer_begin(rg64_gpu_timer *t,unsigned kind);
void rg64_gpu_timer_end(rg64_gpu_timer *t);
void rg64_gpu_timer_destroy(rg64_gpu_timer *t,int current);
void rg64_gpu_timer_report(const rg64_gpu_timer *t);
#endif
