#ifdef RGDS_AUDIO_FIRST
#include "rgds_audio.h"
#include "rgds_video.h"
#else
#include "rgds_video.h"
#include "rgds_audio.h"
#endif
#include <assert.h>
#include <stdio.h>

int main(void) {
    OSTask t = {0};
    t.t.type = M_GFXTASK;
    t.t.data_size = 8;
    assert(sizeof(t) == 120 && _Alignof(OSTask) == 8);
    assert((void*)&t.t == (void*)&t.force_structure_alignment);
    assert(t.t.type == 1u && M_AUDTASK == 2u);
    printf("PASS: shared graphics/audio OSTask LP64 union\n");
    return 0;
}
