// panic.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
struct exc_regs
{
    u64 r15_, r14_, r13_, r12_, r11_, r10_, r9_, r8_;
    u64 rbp_, rdi_, rsi_, rdx_, rcx_, rbx_, rax_;
    u64 exc_num_;
    u64 err_code_;
    u64 rip_, cs_, rflags_, rsp_, ss_;
} __attribute__((packed));
#ifdef __cplusplus
extern "C"
{
#endif
    void panic(const char *fmt, ...) __attribute__((noreturn));
    void panic__regs(struct exc_regs *regs, const char *reason) __attribute__((noreturn));
    void kern__reboot(void) __attribute__((noreturn));
    void kern__halt(void) __attribute__((noreturn));
#ifdef __cplusplus
}
#endif

// end