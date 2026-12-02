#ifndef RGDS_FI_CLOCK_H
#define RGDS_FI_CLOCK_H
#include <stdint.h>
/* A group occupies 50 ms. At 30 Hz alternate 1/3+canonical and 2/3.
 * At 60 Hz submit all three. Host submission, not panel flip feedback. */
static inline int rgds_fi_due(unsigned mask,uint64_t age){
    if(age>=50000000u)return -2;
    for(int i=2;i>=0;i--)if((mask&(1u<<i))&&age>=(uint64_t)i*16666667u)return i;
    return -1;
}
/* Consume at most one slot. Expiry drops the entire group and requests
 * the caller's canonical fallback once. No expired slots can be replayed. */
static inline int rgds_fi_take(unsigned *mask,uint64_t age,uint64_t *dropped){
    if(!*mask)return -1;
    int index=rgds_fi_due(*mask,age);
    if(index==-1)return index;
    unsigned retired=index==-2?*mask:(2u<<(unsigned)index)-1u;
    unsigned discarded=*mask & retired;
    if(index>=0)discarded&=~(1u<<(unsigned)index);
    for(unsigned i=0;i<3;i++)if(discarded&(1u<<i))(*dropped)++;
    *mask&=~retired;
    return index;
}
#endif
