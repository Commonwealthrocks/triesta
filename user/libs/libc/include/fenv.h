// fenv.h
// last updated: 17/11/2026
#pragma once
#define FE_INVALID 0x01
#define FE_DENORMAL 0x02
#define FE_DIVBYZERO 0x04
#define FE_OVERFLOW 0x08
#define FE_UNDERFLOW 0x10
#define FE_INEXACT 0x20
#define FE_ALL_EXCEPT (FE_INVALID | FE_DENORMAL | FE_DIVBYZERO | FE_OVERFLOW | FE_UNDERFLOW | FE_INEXACT)
#define FE_TONEAREST 0x0000
#define FE_DOWNWARD 0x0400
#define FE_UPWARD 0x0800
#define FE_TOWARDZERO 0x0C00
typedef unsigned short fexcept_t;
typedef struct
{
    unsigned short __control_word;
    unsigned short __unused1;
    unsigned short __status_word;
    unsigned short __unused2;
    unsigned short __tags;
    unsigned short __unused3;
    unsigned int __eip;
    unsigned short __cs_selector;
    unsigned short __opcode;
    unsigned int __data_offset;
    unsigned short __data_selector;
    unsigned short __unused4;
    unsigned int __mxcsr;
} fenv_t;
#define FE_DFL_ENV ((const fenv_t *)-1L)
#ifdef __cplusplus
extern "C"
{
#endif
    int feclearexcept(int excepts);
    int fegetexceptflag(fexcept_t *flagp, int excepts);
    int feraiseexcept(int excepts);
    int fesetexceptflag(const fexcept_t *flagp, int excepts);
    int fetestexcept(int excepts);
    int fegetround(void);
    int fesetround(int round);
    int fegetenv(fenv_t *envp);
    int feholdexcept(fenv_t *envp);
    int fesetenv(const fenv_t *envp);
    int feupdateenv(const fenv_t *envp);
#ifdef __cplusplus
}
#endif

// end