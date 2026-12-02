#ifndef RGDS_SM64_LIFECYCLE_H
#define RGDS_SM64_LIFECYCLE_H
#include <stdbool.h>
/* Linux process-group sleep contract: handlers only publish sig_atomic_t
 * flags. All SDL/GL/audio/save work runs on the owner at a tick boundary. */
bool rgds_sm64_lifecycle_install(void);
bool rgds_sm64_lifecycle_resumed(void);
bool rgds_sm64_lifecycle_terminating(void);
#endif
