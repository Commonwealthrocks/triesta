// setjmp.c
// last updated: 26/12/2026
#include <setjmp.h>
#include <signal.h>
#include <stddef.h>
__attribute__((naked)) int setjmp(jmp_buf env)
{
    (void)env;
    __asm__ __volatile__( "mov %rbx, 0(%rdi)\n" "mov %rbp, 8(%rdi)\n" "mov %r12, 16(%rdi)\n" "mov %r13, 24(%rdi)\n" "mov %r14, 32(%rdi)\n" "mov %r15, 40(%rdi)\n" "lea 8(%rsp), %rax\n" "mov %rax, 48(%rdi)\n" "mov (%rsp), %rax\n" "mov %rax, 56(%rdi)\n" "xor %eax, %eax\n" "ret\n" );
}
__attribute__((naked)) void longjmp(jmp_buf env, int val)
{
    (void)env;
    (void)val;
    __asm__ __volatile__( "mov %esi, %eax\n" "test %eax, %eax\n" "jnz 1f\n" "mov $1, %eax\n" "1:\n" "mov 0(%rdi), %rbx\n" "mov 8(%rdi), %rbp\n" "mov 16(%rdi), %r12\n" "mov 24(%rdi), %r13\n" "mov 32(%rdi), %r14\n" "mov 40(%rdi), %r15\n" "mov 48(%rdi), %rsp\n" "jmp *56(%rdi)\n" );
}
int _setjmp(jmp_buf env) __attribute__((alias("setjmp")));
void _longjmp(jmp_buf env, int val) __attribute__((alias("longjmp")));
void __sigsetjmp_save(sigjmp_buf env, int savemask)
{
    env[0].has_mask_ = (savemask != 0) ? 1 : 0;
    env[0].saved_mask_ = 0;
    if (savemask != 0)
    {
        sigset_t old = 0;
        if (sigprocmask(SIG_SETMASK, NULL, &old) == 0)
            env[0].saved_mask_ = (unsigned long)old;
    }
}
void siglongjmp(sigjmp_buf env, int val)
{
    if (env[0].has_mask_)
    {
        sigset_t set = (sigset_t)env[0].saved_mask_;
        sigprocmask(SIG_SETMASK, &set, NULL);
    }
    longjmp(env[0].jb_, val);
}

// end