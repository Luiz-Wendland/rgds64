#ifndef RGDS_LAUNCH_GUARD_H
#define RGDS_LAUNCH_GUARD_H
/* Linux device-wide claim for opted-in RGDS ARM64 ports. Keep the returned
 * descriptor open until process exit. The kernel releases it after a crash. */
int rgds_launch_claim(void);
/* SM64 package entry, called under the claim from the package directory. */
int rgds_launch_enter_package(void);
#endif
