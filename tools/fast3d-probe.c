#include "rg64_fast3d.h"
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s SHADER_ID...\n", argv[0]);
        return 2;
    }
    puts("shader_id,stride_floats,color_inputs,texture_mask,result");
    for (int i = 1; i < argc; ++i) {
        char *end = NULL;
        errno = 0;
        uintmax_t id = strtoumax(argv[i], &end, 0);
        if (errno || end == argv[i] || *end || id > UINT32_MAX) {
            fputs("invalid shader ID\n", stderr);
            return 2;
        }
        rg64_f3d_layout l = {0};
        const rg64_f3d_result result = rg64_f3d_probe((uint32_t)id, &l);
        printf("0x%08" PRIx32 ",%u,%u,%u,%s\n",
               (uint32_t)id, l.stride_floats, l.inputs, l.texture_mask,
               rg64_f3d_reason(result));
    }
    return 0;
}
