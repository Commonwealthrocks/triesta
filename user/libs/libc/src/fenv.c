// fenv.c
// last updated: 17/11/2026
#include <fenv.h>
#include <triesta_types.h>
static u32 read_mxcsr(void)
{
    u32 mxcsr = 0;
    __asm__ __volatile__("stmxcsr %0" : "=m"(mxcsr));
    return mxcsr;
}
static void write_mxcsr(u32 mxcsr)
{
    __asm__ __volatile__("ldmxcsr %0" : : "m"(mxcsr));
}
int feclearexcept(int excepts)
{
    u32 mask = (u32)(excepts & FE_ALL_EXCEPT);
    u16 sw = 0;
    __asm__ __volatile__("fnstsw %0" : "=am"(sw));
    if (sw & mask)
    {
        fenv_t env;
        __asm__ __volatile__("fnstenv %0" : "=m"(env));
        env.__status_word &= (u16)~mask;
        __asm__ __volatile__("fldenv %0" : : "m"(env));
    }
    u32 mxcsr = read_mxcsr();
    mxcsr &= ~mask;
    write_mxcsr(mxcsr);
    return 0;
}
int fegetexceptflag(fexcept_t *flagp, int excepts)
{
    if (!flagp)
        return -1;
    u16 sw = 0;
    __asm__ __volatile__("fnstsw %0" : "=am"(sw));
    u32 mxcsr = read_mxcsr();
    *flagp = (fexcept_t)((sw | mxcsr) & (u32)(excepts & FE_ALL_EXCEPT));
    return 0;
}
int feraiseexcept(int excepts)
{
    fenv_t env;
    u32 mask = (u32)(excepts & FE_ALL_EXCEPT);
    __asm__ __volatile__("fnstenv %0" : "=m"(env));
    env.__status_word |= (u16)mask;
    __asm__ __volatile__("fldenv %0" : : "m"(env));
    u32 mxcsr = read_mxcsr();
    mxcsr |= mask;
    write_mxcsr(mxcsr);
    return 0;
}
int fesetexceptflag(const fexcept_t *flagp, int excepts)
{
    if (!flagp)
        return -1;
    u32 mask = (u32)(excepts & FE_ALL_EXCEPT);
    u32 vals = (u32)(*flagp) & mask;
    fenv_t env;
    __asm__ __volatile__("fnstenv %0" : "=m"(env));
    env.__status_word = (u16)((env.__status_word & ~mask) | vals);
    __asm__ __volatile__("fldenv %0" : : "m"(env));
    u32 mxcsr = read_mxcsr();
    mxcsr = (mxcsr & ~mask) | vals;
    write_mxcsr(mxcsr);
    return 0;
}
int fetestexcept(int excepts)
{
    u16 sw = 0;
    __asm__ __volatile__("fnstsw %0" : "=am"(sw));
    u32 mxcsr = read_mxcsr();
    return (int)((sw | mxcsr) & (u32)(excepts & FE_ALL_EXCEPT));
}
int fegetround(void)
{
    u16 cw = 0;
    __asm__ __volatile__("fnstcw %0" : "=m"(cw));
    return (int)(cw & 0x0C00U);
}
int fesetround(int round)
{
    if ((round & ~0x0C00) != 0)
        return -1;
    u16 cw = 0;
    __asm__ __volatile__("fnstcw %0" : "=m"(cw));
    cw = (u16)((cw & ~0x0C00U) | (u16)round);
    __asm__ __volatile__("fldcw %0" : : "m"(cw));
    u32 mxcsr = read_mxcsr();
    mxcsr = (mxcsr & ~(0x0C00U << 3)) | ((u32)round << 3);
    write_mxcsr(mxcsr);
    return 0;
}
int fegetenv(fenv_t *envp)
{
    if (!envp)
        return -1;
    __asm__ __volatile__("fnstenv %0" : "=m"(*envp));
    envp->__mxcsr = read_mxcsr();
    return 0;
}
int feholdexcept(fenv_t *envp)
{
    if (!envp)
        return -1;
    fegetenv(envp);
    feclearexcept(FE_ALL_EXCEPT);
    return 0;
}
int fesetenv(const fenv_t *envp)
{
    if (!envp)
        return -1;
    if (envp == FE_DFL_ENV)
    {
        __asm__ __volatile__("finit");
        write_mxcsr(0x1F80U);
        return 0;
    }
    __asm__ __volatile__("fldenv %0" : : "m"(*envp));
    write_mxcsr(envp->__mxcsr);
    return 0;
}
int feupdateenv(const fenv_t *envp)
{
    int excepts = fetestexcept(FE_ALL_EXCEPT);
    if (fesetenv(envp) != 0)
        return -1;
    return feraiseexcept(excepts);
}

// end