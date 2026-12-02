#include "rgds_oot_skin.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

static int setting;
static const char *const choices[]={"Dashboard","Clean","MK7","MKDS","MKDS 2","Classic"};
static const RgdsOotRow rows[]={
    {"HUD","",RGDS_OOT_CHOICE,&setting,choices,5,0},
    {"Exit","",RGDS_OOT_ACTION,NULL,NULL,0,9},
};
static const RgdsOotTab tabs[]={{"Graphics",rows,2,RGDS_OOT_NO_SLOTS,NULL}};
static uint32_t page[RGDS_OOT_W*RGDS_OOT_H];
int main(void) {
    RgdsOotMenu m={.tabs=tabs,.tab_count=1,.red=true};
    rgds_oot_skin_open(&m,0);
    rgds_oot_skin_draw(&m,page,0);
    assert(!rgds_oot_skin_touch(&m,-1,60,1) && !setting);
    assert(!rgds_oot_skin_touch(&m,100,400,2) && !setting);
    for (int i=1;i<=6;++i) {
        assert(rgds_oot_skin_touch(&m,100,60,10+i)==RGDS_OOT_CHANGED);
        assert(setting==i%6);
    }
    assert(!rgds_oot_skin_touch(&m,100,90,30) && m.armed);
    assert(rgds_oot_skin_touch(&m,100,90,31)==9 && !m.armed);
    assert(!rgds_oot_skin_touch(&m,100,90,40) && m.armed);
    assert(rgds_oot_skin_touch(&m,100,60,41)==RGDS_OOT_CHANGED && !m.armed);
    puts("skin touch: hit regions, six choices, exit confirmation and disarm passed");
}
