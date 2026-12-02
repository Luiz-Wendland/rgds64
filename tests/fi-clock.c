#include "rgds_fi_clock.h"
#include <stdio.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"FI cadence:%d %s\n",__LINE__,#x);return 1;}}while(0)
int main(void){
    CHECK(rgds_fi_due(5,0)==0&&rgds_fi_due(4,33333333)==-1&&rgds_fi_due(4,33333334)==2);
    CHECK(rgds_fi_due(2,16666666)==-1&&rgds_fi_due(2,16666667)==1);
    CHECK(rgds_fi_due(7,34000000)==2&&rgds_fi_due(7,50000000)==-2);
    CHECK(rgds_fi_due_delivery(7,50000000)==2);
    CHECK(rgds_fi_due_delivery(4,95000000)==2);
    CHECK(rgds_fi_due_delivery(2,50000000)==-2);
    CHECK(rgds_fi_due_delivery(7,16666667)==1);
    CHECK(rgds_fi_due_delivery(4,16666667)==-1);
    puts("20 Hz simulation / 30 and 60 submission cadence; late canonical priority");return 0;
}
