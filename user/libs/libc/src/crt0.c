// crt0.c
// last updated: 26/12/2026
#include <stdlib.h>
#include <triesta_types.h>
#include <unistd.h>
#include "tcb.h"
extern int main(int argc, char **argv, char **envp);
extern void __libc_init_environ(char **envp);
extern void __libc_set_fini_list(void (**fini_list)(void));
extern void __libc_set_dl_objs(const void *objs);
extern void __libc_set_exec_phdrs(const void *phdr, u16 phnum);
extern void __libc_set_secure(bool is_secure);
__attribute__((weak)) extern void (*__preinit_array_start[])(void);
__attribute__((weak)) extern void (*__preinit_array_end[])(void);
__attribute__((weak)) extern void (*__init_array_start[])(void);
__attribute__((weak)) extern void (*__init_array_end[])(void);
__attribute__((weak)) extern void (*__fini_array_start[])(void);
__attribute__((weak)) extern void (*__fini_array_end[])(void);
__attribute__((weak)) extern void _init(void);
__attribute__((weak)) extern void _fini(void);
__attribute__((weak)) void *__dso_handle = (void *)&__dso_handle;
static void run_static_finis(void)
{
    if (&__fini_array_start && &__fini_array_end)
    {
        isize count = __fini_array_end - __fini_array_start;
        for (isize i = count - 1; i >= 0; i--)
        {
            if (__fini_array_start[i])
                __fini_array_start[i]();
        }
    }
    if (_fini)
        _fini();
}
__attribute__((no_stack_protector)) int __libc_start_main(u64 *sp);
__asm__(".section .text.entry\n"
        ".global _start\n"
#ifdef __ELF__
        ".type _start, @function\n"
#endif
        "_start:\n"
        "   xor %rbp, %rbp\n"
        "   mov %rsp, %rdi\n"
        "   andq $-16, %rsp\n"
        "   call __libc_start_main\n"
        "   mov %eax, %edi\n"
        "   call exit\n"
        "1: hlt\n"
        "   jmp 1b\n");
#define AT_NULL 0
#define AT_PHDR 3
#define AT_PHNUM 5
#define AT_TRIESTA_INITS 0x1001
#define AT_TRIESTA_FINIS 0x1002
#define AT_TRIESTA_DLOBJS 0x1003
static int parse_fallback_cmdline(char *cmdline, char **argv, int cap)
{
    int argc = 0;
    int i = 0;
    int j = 0;
    bool in_token = false;
    bool in_quotes = false;
    while (cmdline[i] && argc < cap - 1)
    {
        if (cmdline[i] == '"')
        {
            in_quotes = !in_quotes;
            if (!in_token)
            {
                argv[argc++] = &cmdline[j];
                in_token = true;
            }
        }
        else if (cmdline[i] == ' ' && !in_quotes)
        {
            cmdline[j++] = '\0';
            in_token = false;
        }
        else
        {
            if (!in_token)
            {
                argv[argc++] = &cmdline[j];
                in_token = true;
            }
            cmdline[j++] = cmdline[i];
        }
        i++;
    }
    cmdline[j] = '\0';
    argv[argc] = NULL;
    return argc;
}
__attribute__((no_stack_protector)) int __libc_start_main(u64 *sp)
{
    static char cmdline__[1024];
    static char *fallback_argv__[128];
    int argc = 0;
    char **argv = fallback_argv__;
    char **envp = NULL;
    void (**init_list)(void) = NULL;
    void (**fini_list)(void) = NULL;
    const void *dl_objs = NULL;
    const void *exec_phdr = NULL;
    u16 exec_phnum = 0;
    if (sp)
    {
        u64 sp_argc = sp[0];
        u64 *p = sp + 1;
        if (sp_argc > 0 && sp_argc < 65536)
        {
            argc = (int)sp_argc;
            argv = (char **)p;
        }
        p += sp_argc;
        if (*p == 0)
            p++;
        envp = (char **)p;
        if (envp[0] != NULL)
            __libc_init_environ(envp);
        while (*p != 0)
            p++;
        p++;
        bool is_secure = false;
        while (p[0] != AT_NULL)
        {
            if (p[0] == AT_PHDR)
                exec_phdr = (const void *)p[1];
            else if (p[0] == AT_PHNUM)
                exec_phnum = (u16)p[1];
            else if (p[0] == 23ULL)
                is_secure = (p[1] != 0);
            else if (p[0] == AT_TRIESTA_INITS)
                init_list = (void (**)(void))p[1];
            else if (p[0] == AT_TRIESTA_FINIS)
                fini_list = (void (**)(void))p[1];
            else if (p[0] == AT_TRIESTA_DLOBJS)
                dl_objs = (const void *)p[1];
            p += 2;
        }
        __libc_set_secure(is_secure);
    }
    __libc_init_main_tcb(exec_phdr, exec_phnum);
    if (exec_phdr)
        __libc_set_exec_phdrs(exec_phdr, exec_phnum);
    if (dl_objs)
        __libc_set_dl_objs(dl_objs);
    if (argc == 0)
    {
        extern int getargs(char *buf, int size);
        if (getargs(cmdline__, sizeof(cmdline__)) == 0 && cmdline__[0] != '\0')
            argc = parse_fallback_cmdline(cmdline__, fallback_argv__, 128);
        else
            fallback_argv__[0] = NULL;
    }
    if (fini_list)
        __libc_set_fini_list(fini_list);
    else
        atexit(run_static_finis);
    // run dynamic DT_INIT list or static init arrays before main
    if (init_list)
    {
        for (int i = 0; init_list[i] != NULL; i++)
            init_list[i]();
    }
    else
    {
        if (&__preinit_array_start && &__preinit_array_end)
        {
            isize count = __preinit_array_end - __preinit_array_start;
            for (isize i = 0; i < count; i++)
            {
                if (__preinit_array_start[i])
                    __preinit_array_start[i]();
            }
        }
        if (_init)
            _init();
        if (&__init_array_start && &__init_array_end)
        {
            isize count = __init_array_end - __init_array_start;
            for (isize i = 0; i < count; i++)
            {
                if (__init_array_start[i])
                    __init_array_start[i]();
            }
        }
    }
    if (argc > 0 && argv && argv[0])
        setprogname(argv[0]);
    int ret = main(argc, argv, environ);
    exit(ret);
    return ret;
}

// end