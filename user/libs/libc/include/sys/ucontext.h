// ucontext.h
// last updated: 17/11/2026
#pragma once
#include <signal.h>
#define NGREG 23
typedef long long greg_t;
typedef greg_t gregset_t[NGREG];
enum
{
    REG_R8 = 0,
    REG_R9,
    REG_R10,
    REG_R11,
    REG_R12,
    REG_R13,
    REG_R14,
    REG_R15,
    REG_RDI,
    REG_RSI,
    REG_RBP,
    REG_RBX,
    REG_RDX,
    REG_RAX,
    REG_RCX,
    REG_RSP,
    REG_RIP,
    REG_EFL,
    REG_CSGSFS,
    REG_ERR,
    REG_TRAPNO,
    REG_OLDMASK,
    REG_CR2
};
typedef struct
{
    gregset_t gregs;
} mcontext_t;
typedef struct __ucontext
{
    unsigned long uc_flags;
    struct __ucontext *uc_link;
    mcontext_t uc_mcontext;
    sigset_t uc_sigmask;
} ucontext_t;

// end