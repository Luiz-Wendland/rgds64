#include "mk64_fault.h"
int main(void) {
    mk64_diag_frame=1181;
    mk64_diag_course=8;
    mk64_diag_mode=4;
    mk64_diag_phase=MK64_PANEL_SWAP;
    mk64_diag_cache_frame=1180;
    mk64_install_fault_log();
    raise(SIGSEGV);
    return 1;
}
