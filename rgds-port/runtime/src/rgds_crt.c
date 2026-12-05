#include "rgds_runtime.h"

#include <stdio.h>

#if defined(__GNUC__) || defined(__clang__)
#define RGDS_WEAK __attribute__((weak))
#else
#define RGDS_WEAK
#endif

RGDS_WEAK const rgds_game_descriptor_t* rgds_port_get_game_descriptor(void) {
    return NULL;
}

int rgds_crt_run_with_descriptor(int argc, char** argv, const rgds_game_descriptor_t* desc) {
    if (desc == NULL) {
        fprintf(stderr, "[rgds-crt] missing game descriptor (rgds_port_get_game_descriptor returned NULL)\n");
        return 1;
    }
    return rgds_runtime_main(argc, argv, desc);
}

RGDS_WEAK int main(int argc, char** argv) {
    const rgds_game_descriptor_t* desc = rgds_port_get_game_descriptor();
    return rgds_crt_run_with_descriptor(argc, argv, desc);
}
