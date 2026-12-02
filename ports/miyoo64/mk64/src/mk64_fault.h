#ifndef MK64_FAULT_H
#define MK64_FAULT_H
#include <signal.h>
enum { MK64_BOOT=1, MK64_GAME, MK64_GFX_EVENTS, MK64_GFX_DL, MK64_PIXEL_UPLOAD,
    MK64_PANEL_COMPOSE, MK64_PANEL_SWAP, MK64_AUDIO, MK64_STATE_CHECK, MK64_TEXTURE_RESET };
extern volatile sig_atomic_t mk64_diag_frame, mk64_diag_course, mk64_diag_mode, mk64_diag_cache_frame;
extern __thread volatile sig_atomic_t mk64_diag_phase;
void mk64_install_fault_log(void);
#endif
