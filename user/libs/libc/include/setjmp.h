// setjmp.h
// last updated: 26/12/2026
#pragma once
typedef long long jmp_buf[8];
typedef struct
{
    jmp_buf jb_;
    int has_mask_;
    unsigned long saved_mask_;
} sigjmp_buf[1];
#ifdef __cplusplus
extern "C"
{
#endif
    int setjmp(jmp_buf env);
    void longjmp(jmp_buf env, int val) __attribute__((__noreturn__));
    int _setjmp(jmp_buf env);
    void _longjmp(jmp_buf env, int val) __attribute__((__noreturn__));
    void __sigsetjmp_save(sigjmp_buf env, int savemask);
    void siglongjmp(sigjmp_buf env, int val) __attribute__((__noreturn__));
#ifdef __cplusplus
}
#endif
#define sigsetjmp(env, savemask) (__sigsetjmp_save((env), (savemask)), setjmp((env)[0].jb_))

// end