#include "rgds_fi_budget.h"
#include <stdio.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"FI budget line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(void){
    RgdsFiCost c={0};
    CHECK(rgds_fi_budget_limit(0,60)==44);
    CHECK(rgds_fi_budget_limit(5,60)==35);
    CHECK(rgds_fi_budget_limit(50,30)==30);
    rgds_fi_cost_observe(&c,12,1);CHECK(c.estimate==12);
    rgds_fi_cost_observe(&c,20,1);CHECK(c.estimate==16);
    rgds_fi_cost_observe(&c,4,0);CHECK(c.estimate==16);
    CHECK(!rgds_fi_cost_allow(&c,1));
    for(int i=0;i<7;i++)CHECK(!rgds_fi_cost_allow(&c,10));
    CHECK(rgds_fi_cost_allow(&c,10)&&c.estimate==16);
    rgds_fi_cost_observe(&c,8,1);CHECK(c.estimate==15);
    CHECK(rgds_fi_cost_allow(&c,15));
    puts("FI budget: reserved host wall, bounded probes, cancelled cost lower bound");return 0;
}
