#ifndef RGDS_FI_BUDGET_H
#define RGDS_FI_BUDGET_H
/* Bounded host-wall estimate. Faster upward response, slower downward
 * recovery; a cancelled pass is only a lower bound, not a cheap sample. */
typedef struct {double estimate;unsigned skips;} RgdsFiCost;
static inline void rgds_fi_cost_observe(RgdsFiCost *c,double ms,int complete){
    if(!(ms>=0&&ms<1000))return;
    if(c->estimate<=0)c->estimate=ms;
    else if(ms>c->estimate)c->estimate=.5*c->estimate+.5*ms;
    else if(complete)c->estimate=.875*c->estimate+.125*ms;
    c->skips=0;
}
static inline double rgds_fi_budget_limit(double present,unsigned mode){
    double reserve=present*(mode==60?3:2);
    if(reserve<6)reserve=6;
    if(reserve>20)reserve=20;
    return 50-reserve;
}
static inline int rgds_fi_cost_allow(RgdsFiCost *c,double remaining){
    if(!(remaining>=2))return 0;
    if(c->estimate<=remaining){c->skips=0;return 1;}
    /* Periodic bounded trial for a cheaper scene; never zero the estimate. */
    if(++c->skips>=8){c->skips=0;return 1;}
    return 0;
}
#endif
