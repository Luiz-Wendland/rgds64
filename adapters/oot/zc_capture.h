#ifndef RG64_ZC_CAPTURE_H
#define RG64_ZC_CAPTURE_H
#include "rgds64.h"
#include <stdint.h>
typedef struct {
    unsigned at[8],count,done;
    uint64_t poll_ns,reads;
    int fd;
} ZcCapture;
void zc_capture_init(ZcCapture *c);
void zc_capture_init_env(ZcCapture *c,const char *dir_env,const char *at_env);
void zc_capture_close(ZcCapture *c);
int zc_capture_wanted(ZcCapture *c,unsigned present,uint64_t now);
void zc_capture_pair(ZcCapture *c,rg64 *r,uint32_t color,int width,int height,
                     unsigned present,unsigned tasks,uint64_t generation,uint64_t now);
#endif
