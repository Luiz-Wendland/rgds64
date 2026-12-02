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
#endif
