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
/* Once the VI has admitted an immutable group, prefer a late canonical
 * frame over replaying expired intermediate poses. Never return an old
 * intermediate after the 50 ms group deadline. */
static inline int rgds_fi_due_delivery(unsigned mask,uint64_t age){
    if(age>=50000000u)return (mask&4u)?2:-2;
    return rgds_fi_due(mask,age);
}
#endif
