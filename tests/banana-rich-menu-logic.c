#include <assert.h>
#include <stdio.h>
#include "rgds_oot_skin.inc"
int main(void){
    int sw=0,choice=1;
    const char *const labels[]={"Off","One","Two"};
    const RgdsOotRow rows[]={
        {"Switch","",RGDS_OOT_SWITCH,&sw,NULL,1,0},
        {"Choice","",RGDS_OOT_CHOICE,&choice,labels,2,0},
        {.label="Reset",.kind=RGDS_OOT_ACTION,.action=3},
        {.label="Info",.kind=RGDS_OOT_INFO}
    };
    const RgdsOotTab tabs[]={{.label="Unavailable"},{.label="Options",.rows=rows,.count=4}};
    RgdsOotMenu m={.tabs=tabs,.tab_count=2};
    rgds_oot_skin_open(&m,0);
    assert(rgds_oot_skin_key(&m,RGDS_OOT_OK,1)==0);
    assert(rgds_oot_skin_key(&m,RGDS_OOT_NEXT,2)==0&&m.tab==1);
    assert(rgds_oot_skin_key(&m,RGDS_OOT_LEFT,3)==0&&sw==0);
    assert(rgds_oot_skin_key(&m,RGDS_OOT_RIGHT,4)==RGDS_OOT_CHANGED&&sw==1);
    assert(rgds_oot_skin_key(&m,RGDS_OOT_RIGHT,5)==0&&sw==1);
    assert(rgds_oot_skin_key(&m,RGDS_OOT_OK,6)==RGDS_OOT_CHANGED&&sw==0);
    rgds_oot_skin_key(&m,RGDS_OOT_DOWN,7);
    assert(rgds_oot_skin_key(&m,RGDS_OOT_RIGHT,8)==RGDS_OOT_CHANGED&&choice==2);
    assert(rgds_oot_skin_key(&m,RGDS_OOT_RIGHT,9)==RGDS_OOT_CHANGED&&choice==0);
    assert(rgds_oot_skin_key(&m,RGDS_OOT_LEFT,10)==RGDS_OOT_CHANGED&&choice==2);
    rgds_oot_skin_key(&m,RGDS_OOT_DOWN,11);
    assert(rgds_oot_skin_key(&m,RGDS_OOT_OK,12)==0&&m.armed);
    assert(rgds_oot_skin_key(&m,RGDS_OOT_OK,5000)==0&&m.armed);
    assert(rgds_oot_skin_key(&m,RGDS_OOT_OK,5001)==3&&!m.armed);
    rgds_oot_skin_key(&m,RGDS_OOT_OK,5002);
    rgds_oot_skin_key(&m,RGDS_OOT_DOWN,5003);
    assert(!m.armed&&rgds_oot_skin_key(&m,RGDS_OOT_OK,5004)==0);
    rgds_oot_skin_key(&m,RGDS_OOT_DOWN,5005);
    assert(m.selected[1]==0);
    puts("Rich menu: disabled page, idempotent switches, choice wrap, action timeout and cancellation passed");
}
