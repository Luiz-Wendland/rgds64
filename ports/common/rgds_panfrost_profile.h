#ifndef RG64_PANFROST_PROFILE_H
#define RG64_PANFROST_PROFILE_H
/* Opt-in profiling for one GPU. Preserve an already-enabled state. */
typedef struct {
    char path[512];
    int active, changed;
} Rg64PanfrostProfile;
static int rg64_panfrost_profile_open(Rg64PanfrostProfile *p, const char *path);
static int rg64_panfrost_profile_discover(Rg64PanfrostProfile *p);
static int rg64_panfrost_profile_close(Rg64PanfrostProfile *p);
#endif
