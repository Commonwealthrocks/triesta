// uaccess.c
// last updated: 20/11/2026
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
    uaccess_begin();
    memcpy(out_kdst, user_src, len);
    uaccess_end();
    return 0;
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
    uaccess_begin();
    memcpy(user_dst, kern_src, len);
    uaccess_end();
    return 0;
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
        return -err_fault;
    u64 i = 0;
    while (i < max_len - 1)
    {
        u64 curr_addr = addr + i;
        if (curr_addr >= 0x8000000000ULL)
            return -err_fault;
        if (i == 0 || (curr_addr & 0xFFFULL) == 0)
        {
            if (!is_user_mem_ok(pml4, curr_addr, 1, false))
                return -err_fault;
        }
        uaccess_begin();
        char c = user_src[i];
        uaccess_end();
        out_kdst[i] = c;
        if (c == '\0')
            return (isize)i;
        i++;
    }
    u64 end_addr = addr + i;
    if (end_addr >= 0x8000000000ULL)
        return -err_fault;
    if ((end_addr & 0xFFFULL) == 0 || i == 0)
    {
        if (!is_user_mem_ok(pml4, end_addr, 1, false))
            return -err_fault;
    }
    uaccess_begin();
    char tail = user_src[i];
    uaccess_end();
    if (tail == '\0')
    {
        out_kdst[i] = '\0';
        return (isize)i;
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
    return 0;
}

// end