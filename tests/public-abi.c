/* Compare the pinned original and candidate public layouts, no GL. */
#include "rgds64.h"
#include <stdio.h>
#define SIZE(t,n) _Static_assert(sizeof(t)==(n),#t " size changed")
#define FIELD(t,f,n) _Static_assert(offsetof(t,f)==(n),#t "." #f " offset changed")
SIZE(rg64_vertex,28);FIELD(rg64_vertex,uv,16);FIELD(rg64_vertex,rgba,24);
SIZE(rg64_state,20);FIELD(rg64_state,affine_shade,16);
SIZE(rg64_tile,16);FIELD(rg64_tile,uls,8);FIELD(rg64_tile,clip_height,14);
SIZE(rg64_material,68);FIELD(rg64_material,primitive,16);
FIELD(rg64_material,tile,30);FIELD(rg64_material,fog_blend,62);FIELD(rg64_material,opaque_after_alpha_test,67);
SIZE(rg64_stats,144);FIELD(rg64_stats,shader_hits,80);FIELD(rg64_stats,present_draws,136);
SIZE(rg64_profile,104);FIELD(rg64_profile,shader_builds,56);FIELD(rg64_profile,color_upload_bytes,96);
SIZE(rg64_background,48);FIELD(rg64_background,origin_s,16);FIELD(rg64_background,force_opaque,44);
int main(void){
    printf("Public ABI: vertex=%zu state=%zu tile=%zu material=%zu stats=%zu profile=%zu background=%zu\n",
        sizeof(rg64_vertex),sizeof(rg64_state),sizeof(rg64_tile),sizeof(rg64_material),
        sizeof(rg64_stats),sizeof(rg64_profile),sizeof(rg64_background));return 0;
}
