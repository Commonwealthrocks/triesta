// uaccess.c
// last updated: 13/12/2026
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "core/task.h"
#include "dlib/string.h"
static inline void uaccess_begin(void)
{
    if (has_cpu_smap())
        __asm__ __volatile__("stac" ::: "memory");
}
static inline void uaccess_end(void)
{
    if (has_cpu_smap())
        __asm__ __volatile__("clac" ::: "memory");
}
static int uaccess_copy_safe(void *dst, const void *src, u64 len)
{
    if (!cur_task)
    {
        memcpy(dst, src, len);
        return 0;
    }
    int faulted = 0;
    uaccess_begin();
    __asm__ __volatile__(
        "lea 1f(%%rip), %%rax\n\t"
        "movq %%rax, %3\n\t"
        "movq %4, %%rcx\n\t"
        "shrq $3, %%rcx\n\t"
        "rep movsq\n\t"
        "movq %4, %%rcx\n\t"
        "andq $7, %%rcx\n\t"
        "rep movsb\n\t"
        "xorl %0, %0\n\t"
        "jmp 2f\n\t"
        "1:\n\t"
        "movl $1, %0\n\t"
        "2:\n\t"
        "movq $0, %3\n\t"
        : "=&r"(faulted), "+D"(dst), "+S"(src), "=m"(cur_task->uaccess_recover_rip_)
        : "r"(len)
        : "rax", "rcx", "memory", "cc");
    uaccess_end();
    return faulted ? -err_fault : 0;
}
int uaccess__from_user(void *out_kdst, const void *user_src, u64 len)
{
    if (len == 0)
        return 0;
    if (!out_kdst || !user_src)
        return -err_fault;
    if (!cur_task || !cur_task->is_ring3_)
    {
        memcpy(out_kdst, user_src, len);
        return 0;
    }
    u64 *pml4 = (u64 *)cur_task->cr3_;
    if (!pml4 || !is_user_mem_ok(pml4, (u64)user_src, len, false))
        return -err_fault;
    return uaccess_copy_safe(out_kdst, user_src, len);
}
int uaccess__to_user(void *user_dst, const void *kern_src, u64 len)
{
    if (len == 0)
        return 0;
    if (!user_dst || !kern_src)
        return -err_fault;
    if (!cur_task || !cur_task->is_ring3_)
    {
        memcpy(user_dst, kern_src, len);
        return 0;
    }
    u64 *pml4 = (u64 *)cur_task->cr3_;
    if (!pml4 || !is_user_mem_ok(pml4, (u64)user_dst, len, true))
        return -err_fault;
    return uaccess_copy_safe(user_dst, kern_src, len);
}
int uaccess__from_user_checked(void *out_kdst, const void *user_src, u64 len)
{
    if (len == 0)
        return 0;
    if (!out_kdst || !user_src)
        return -err_fault;
    if (!cur_task || !cur_task->is_ring3_)
    {
        memcpy(out_kdst, user_src, len);
        return 0;
    }
    u64 addr = (u64)user_src;
    if (addr < 0x400000000ULL || addr + len < addr || addr + len > 0x8000000000ULL)
        return -err_fault;
    return uaccess_copy_safe(out_kdst, user_src, len);
}
int uaccess__to_user_checked(void *user_dst, const void *kern_src, u64 len)
{
    if (len == 0)
        return 0;
    if (!user_dst || !kern_src)
        return -err_fault;
    if (!cur_task || !cur_task->is_ring3_)
    {
        memcpy(user_dst, kern_src, len);
        return 0;
    }
    u64 addr = (u64)user_dst;
    if (addr < 0x400000000ULL || addr + len < addr || addr + len > 0x8000000000ULL)
        return -err_fault;
    return uaccess_copy_safe(user_dst, kern_src, len);
}
isize uaccess__str_from_user(char *out_kdst, const char *user_src, u64 max_len)
{
    if (max_len == 0 || !out_kdst || !user_src)
        return -err_fault;
    if (!cur_task || !cur_task->is_ring3_)
    {
        u64 i = 0;
        while (i < max_len - 1 && user_src[i] != '\0')
        {
            out_kdst[i] = user_src[i];
            i++;
        }
        if (i == max_len - 1 && user_src[i] != '\0')
        {
            out_kdst[0] = '\0';
            return -err_nametoolong;
        }
        out_kdst[i] = '\0';
        return (isize)i;
    }
    u64 *pml4 = (u64 *)cur_task->cr3_;
    if (!pml4)
        return -err_fault;
    u64 addr = (u64)user_src;
    if (addr < 0x400000000ULL || addr >= 0x8000000000ULL)
    {
        out_kdst[0] = '\0';
        return -err_fault;
    }
    u64 i = 0;
    while (i < max_len)
    {
        u64 curr_addr = addr + i;
        if (curr_addr >= 0x8000000000ULL)
        {
            out_kdst[0] = '\0';
            return -err_fault;
        }
        if (i == 0 || (curr_addr & 0xFFFULL) == 0)
        {
            if (!is_user_mem_ok(pml4, curr_addr, 1, false))
            {
                out_kdst[0] = '\0';
                return -err_fault;
            }
        }
        u64 rem = max_len - i;
        u64 page_rem = 4096ULL - (curr_addr & 0xFFFULL);
        u64 chunk = (rem < page_rem) ? rem : page_rem;
        if (chunk > 128ULL)
            chunk = 128ULL;
        if (curr_addr + chunk > 0x8000000000ULL)
            chunk = 0x8000000000ULL - curr_addr;
        if (uaccess_copy_safe(out_kdst + i, user_src + i, chunk) != 0)
        {
            out_kdst[0] = '\0';
            return -err_fault;
        }
        for (u64 k = 0; k < chunk; k++)
        {
            if (out_kdst[i + k] == '\0')
                return (isize)(i + k);
        }
        i += chunk;
    }
    out_kdst[0] = '\0';
    return -err_nametoolong;
}
int uaccess__copy_ext(void *out_kdst, usize known_sz, const void *user_src, usize max_cap)
{
    if (!out_kdst || known_sz < sizeof(usize))
        return -err_inval;
    if (!user_src)
        return -err_fault;
    usize user_sz = 0;
    if (uaccess__from_user(&user_sz, user_src, sizeof(usize)) != 0)
        return -err_fault;
    if (user_sz < sizeof(usize) || user_sz > max_cap)
        return -err_inval;
    memset(out_kdst, 0, known_sz);
    usize to_copy = (user_sz < known_sz) ? user_sz : known_sz;
    if (uaccess__from_user(out_kdst, user_src, to_copy) != 0)
    {
        memset(out_kdst, 0, known_sz);
        return -err_fault;
    }
    if (*(const usize *)out_kdst != user_sz)
    {
        memset(out_kdst, 0, known_sz);
        return -err_inval;
    }
    if (user_sz > known_sz)
    {
        const u8 *tail_ptr = (const u8 *)user_src + known_sz;
        usize tail_rem = user_sz - known_sz;
        u8 zbuf[64];
        while (tail_rem > 0)
        {
            usize chunk = (tail_rem > sizeof(zbuf)) ? sizeof(zbuf) : tail_rem;
            if (uaccess__from_user(zbuf, tail_ptr, chunk) != 0)
            {
                memset(out_kdst, 0, known_sz);
                return -err_fault;
            }
            for (usize k = 0; k < chunk; k++)
            {
                if (zbuf[k] != 0)
                {
                    memset(out_kdst, 0, known_sz);
                    return -err_2big;
                }
            }
            tail_ptr += chunk;
            tail_rem -= chunk;
        }
    }
    return 0;
}

// end