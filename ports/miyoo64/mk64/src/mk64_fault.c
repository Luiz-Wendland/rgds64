#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "mk64_fault.h"
#include <stdint.h>
#include <stdio.h>
#include <ucontext.h>
#include <unistd.h>

volatile sig_atomic_t mk64_diag_frame, mk64_diag_course=-1, mk64_diag_mode=-1, mk64_diag_cache_frame=-1;
__thread volatile sig_atomic_t mk64_diag_phase;
static _Alignas(16) unsigned char main_signal_stack[64*1024];

static void word(char **p,const char *s) { while (*s) *(*p)++=*s++; }
static void hex(char **p,uintptr_t v) {
    static const char chars[]="0123456789abcdef";
    word(p,"0x");
    for (int shift=(int)sizeof(uintptr_t)*8-4;shift>=0;shift-=4) *(*p)++=chars[(v>>shift)&15];
}
static void report(int signo,siginfo_t *info,void *raw) {
    char bytes[360], *p=bytes;
    word(&p,"MK64-FAULT signal="); hex(&p,signo);
    word(&p," code="); hex(&p,(uint32_t)info->si_code);
    word(&p," address="); hex(&p,(uintptr_t)info->si_addr);
#if defined(__aarch64__)
    const ucontext_t *ctx=raw;
    word(&p," pc="); hex(&p,ctx->uc_mcontext.pc);
    word(&p," lr="); hex(&p,ctx->uc_mcontext.regs[30]);
    word(&p," sp="); hex(&p,ctx->uc_mcontext.sp);
#else
    (void)raw;
#endif
    word(&p," frame="); hex(&p,(uint32_t)mk64_diag_frame);
    word(&p," course="); hex(&p,(uint32_t)mk64_diag_course);
    word(&p," mode="); hex(&p,(uint32_t)mk64_diag_mode);
    word(&p," phase="); hex(&p,(uint32_t)mk64_diag_phase);
    word(&p," cache_reset_frame="); hex(&p,(uint32_t)mk64_diag_cache_frame);
    *p++='\n';
    (void)write(STDERR_FILENO,bytes,(size_t)(p-bytes));
    _exit(128+signo);
}
void mk64_install_fault_log(void) {
    stack_t stack={.ss_sp=main_signal_stack,.ss_size=sizeof main_signal_stack};
    if (sigaltstack(&stack,NULL)!=0) perror("MK64 fault log: alternate stack");
    struct sigaction sa={0};
    sigfillset(&sa.sa_mask);
    sa.sa_flags=SA_SIGINFO|SA_ONSTACK|SA_RESETHAND;
    sa.sa_sigaction=report;
    const int signals[]={SIGSEGV,SIGBUS,SIGILL,SIGABRT,SIGFPE};
    for (unsigned i=0;i<sizeof signals/sizeof signals[0];++i)
        if (sigaction(signals[i],&sa,NULL)!=0) perror("MK64 fault log: sigaction");
}
