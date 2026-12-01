#ifndef OOT_SEQUENCE_H
#define OOT_SEQUENCE_H
#include "rgds64.h"

/* Optional platform callbacks. poll returns 1 to continue, 0 for normal
 * user exit, -1 on error. swap returns nonzero on success. Both are called
 * on the renderer's owner thread. They must not mutate tracked GL state. */
typedef struct {
    void *user;
    int (*poll)(void *user,int *width,int *height);
    int (*swap)(void *user);
    unsigned hz; /* 0 = unpaced; otherwise absolute monotonic deadlines */
    /* Optional explicit top-left drawable region; zero width = whole surface. */
    int region[4];
} oot_sequence_platform;
/* Run a cyclic corpus with independent cold references, one warmup sweep,
 * and readback-free measured submission/presentation. Owns renderer even
 * on failure; caller still owns any borrowed EGL drawable/context. */
int oot_sequence_run(rg64 *renderer,int width,int height,unsigned frames,
                     unsigned count,char *const paths[],const oot_sequence_platform *platform);
int oot_sequence_cli(int argc,char **argv);
#ifdef RG64_WITH_SDL2
int oot_window_cli(int argc,char **argv);
#endif
#endif
