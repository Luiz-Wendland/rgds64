#include "rgds_fi_clock.h"
#include <stdio.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"FI cadence:%d %s\n",__LINE__,#x);return 1;}}while(0)
int main(void){
    CHECK(rgds_fi_due(5,0)==0&&rgds_fi_due(4,33333333)==-1&&rgds_fi_due(4,33333334)==2);
    CHECK(rgds_fi_due(2,16666666)==-1&&rgds_fi_due(2,16666667)==1);
    CHECK(rgds_fi_due(7,34000000)==2&&rgds_fi_due(7,50000000)==-2);
    for(unsigned rate=30;rate<=60;rate+=30){
        uint64_t drops=0,last=0,count=0;
        for(unsigned group=0;group<2000;group++){
            unsigned mask=rate==60?7u:group%2?2u:5u;
            uint64_t origin=50000000ull*group;
            for(unsigned idx=0;idx<3;idx++){
                uint64_t due=16666667ull*idx;
                int expected=(mask&(1u<<idx))?(int)idx:-1;
                if(due)CHECK(rgds_fi_take(&mask,due-1,&drops)==-1);
                CHECK(rgds_fi_take(&mask,due,&drops)==expected);
                CHECK(rgds_fi_take(&mask,due,&drops)==-1);
                if(expected>=0){
                    uint64_t stamp=origin+due;
                    uint64_t ideal=rate==60?16666667:33333333;
                    if(count)CHECK(stamp>last&&stamp-last>=ideal-1&&stamp-last<=ideal+1);
                    count++;last=stamp;
                }
            }
            CHECK(!mask);
        }
        CHECK(!drops&&count==(rate==60?6000u:3000u));
    }
    uint64_t drops=0;
    unsigned mask=7;
    CHECK(rgds_fi_take(&mask,34000000,&drops)==2&&!mask&&drops==2);
    CHECK(rgds_fi_take(&mask,34000000,&drops)==-1&&drops==2);
    mask=2;
    CHECK(rgds_fi_take(&mask,50000000,&drops)==-2&&!mask&&drops==3);
    CHECK(rgds_fi_take(&mask,60000000,&drops)==-1&&drops==3);
    mask=7;
    CHECK(rgds_fi_take(&mask,0,&drops)==0&&mask==6&&drops==3);
    puts("2000 groups per mode: ordered 30/60 cadence, no catch-up burst, one expiry fallback");
    return 0;
}
