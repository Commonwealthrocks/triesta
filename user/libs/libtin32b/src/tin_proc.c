// tin_proc.c
// last updated: 24/11/2026
#include <sys/syscall.h>
#include <triesta/mem.h>
#include <triesta/proc.h>
#include <triesta/raw.h>
#include <triesta/sys.h>
#include "tin_abi_req.h"
static tin_startinfo startinfo__;
static char startinfo_blob__[TIN_ABI_MAX_BLOB];
static volatile int startinfo_init__ = 0;
const tin_startinfo *tin_startinfo_get(void)
{
    int state = __atomic_load_n(&startinfo_init__, __ATOMIC_ACQUIRE);
    if (state == 2)
        return &startinfo__;
    int expected = 0;
    if (__atomic_compare_exchange_n(&startinfo_init__, &expected, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
    {
        startinfo__.size_ = sizeof(startinfo__);
        tin_raw_call3(SYS_TIN_STARTINFO, (i64)&startinfo__, (i64)startinfo_blob__, (i64)sizeof(startinfo_blob__));
        __atomic_store_n(&startinfo_init__, 2, __ATOMIC_RELEASE);
    }
    else
    {
        while (__atomic_load_n(&startinfo_init__, __ATOMIC_ACQUIRE) != 2)
            __asm__ __volatile__("pause");
    }
    return &startinfo__;
}
tin_status tin_proc_spawn(tin_handle exe_h, const tin_spawn_opts *opts, tin_handle *out_proc)
{
    if (!out_proc)
        return -err_fault;
    *out_proc = TIN_HANDLE_INVALID;
    return (tin_status)tin_raw_call3(SYS_TIN_PROC_SPAWN, (i64)exe_h, (i64)opts, (i64)out_proc);
}
void tin_proc_exit(i32 code)
{
    tin_raw_call1(SYS_TIN_PROC_EXIT, (i64)code);
    for (;;)
        __asm__ __volatile__("pause");
}
tin_status tin_proc_exit_code(tin_handle proc_h, i32 *out_code)
{
    if (!out_code)
        return -err_fault;
    return (tin_status)tin_raw_call2(SYS_TIN_PROC_EXIT_CODE, (i64)proc_h, (i64)out_code);
}
tin_status tin_proc_kill(tin_handle proc_h)
{
    return (tin_status)tin_raw_call1(SYS_TIN_PROC_KILL, (i64)proc_h);
}
tin_status tin_proc_signal(tin_handle proc_h, u32 signum, u32 flags)
{
    return (tin_status)tin_raw_call3(SYS_TIN_PROC_SIGNAL, (i64)proc_h, (i64)signum, (i64)flags);
}
tin_status tin_proc_self(tin_handle *out_proc)
{
    if (!out_proc)
        return -err_fault;
    *out_proc = TIN_HANDLE_INVALID;
    return (tin_status)tin_raw_call1(SYS_TIN_PROC_SELF, (i64)out_proc);
}
tin_status tin_proc_list(tin_proc_info *out_buf, usize max_count, usize *out_n)
{
    if ((max_count > 0 && !out_buf) || !out_n)
        return -err_fault;
    return (tin_status)tin_raw_call3(SYS_TIN_PROC_LIST, (i64)out_buf, (i64)max_count, (i64)out_n);
}
struct tin_thread_slot
{
    u64 tcb_[8];
    void (*fn_)(void *);
    void *arg_;
    void *map_base_;
    usize map_len_;
    volatile int done_;
    struct tin_thread_slot *next_;
};
__attribute__((weak)) extern usize __stack_chk_guard;
static volatile int reap_lock__ = 0;
static struct tin_thread_slot *reap_head__ = (struct tin_thread_slot *)0;
static void lock_acquire(volatile int *lk)
{
    while (__sync_lock_test_and_set(lk, 1))
        __asm__ __volatile__("pause");
}
static void lock_release(volatile int *lk)
{
    __sync_lock_release(lk);
}
static void reap_finished_threads(void)
{
    lock_acquire(&reap_lock__);
    struct tin_thread_slot *prev = (struct tin_thread_slot *)0;
    struct tin_thread_slot *cur = reap_head__;
    while (cur)
    {
        struct tin_thread_slot *nxt = cur->next_;
        if (__atomic_load_n(&cur->done_, __ATOMIC_ACQUIRE) == 1)
        {
            if (prev)
                prev->next_ = nxt;
            else
                reap_head__ = nxt;
            void *base = cur->map_base_;
            usize len = cur->map_len_;
            cur = nxt;
            if (base && len > 0)
                tin_mem_unmap(base, len);
        }
        else
        {
            prev = cur;
            cur = nxt;
        }
    }
    lock_release(&reap_lock__);
}
static void tin_thread_trampoline(void *pack)
{
    struct tin_thread_slot *slot = (struct tin_thread_slot *)pack;
    void (*fn)(void *) = slot->fn_;
    void *arg = slot->arg_;
    fn(arg);
    __atomic_store_n(&slot->done_, 1, __ATOMIC_RELEASE);
    tin_raw_call1(SYS_THREAD_EXIT, 0);
    for (;;)
        __asm__ __volatile__("pause");
}
#define TIN_THREAD_GUARD 4096ULL
#define TIN_THREAD_STACK (512ULL * 1024ULL)
tin_status tin_thread_create(void (*fn)(void *), void *arg, tin_handle *out_h)
{
    if (!fn || !out_h)
        return -err_fault;
    *out_h = TIN_HANDLE_INVALID;
    reap_finished_threads();
    usize total = (usize)(TIN_THREAD_GUARD + TIN_THREAD_STACK);
    void *map = (void *)0;
    tin_status mrc = tin_mem_map(total, TIN_PROT_READ | TIN_PROT_WRITE, TIN_MEM_PRIVATE, TIN_HANDLE_INVALID, 0, &map);
    if (mrc != 0 || !map)
        return (mrc != 0) ? mrc : -err_nomem;
    if (tin_mem_protect(map, (usize)TIN_THREAD_GUARD, TIN_PROT_NONE) != 0)
    {
        tin_mem_unmap(map, total);
        return -err_nomem;
    }
    u8 *top = (u8 *)map + total;
    u64 slot_addr = ((u64)(usize)top - sizeof(struct tin_thread_slot)) & ~15ULL;
    struct tin_thread_slot *slot = (struct tin_thread_slot *)(usize)slot_addr;
    for (int i = 0; i < 8; i++)
        slot->tcb_[i] = 0ULL;
    u64 canary = &__stack_chk_guard ? (u64)__stack_chk_guard : 0x595E9FB7A3D14200ULL;
    slot->tcb_[0] = (u64)(usize)slot->tcb_;
    slot->tcb_[5] = canary;
    slot->fn_ = fn;
    slot->arg_ = arg;
    slot->map_base_ = map;
    slot->map_len_ = total;
    slot->done_ = 0;
    lock_acquire(&reap_lock__);
    slot->next_ = reap_head__;
    reap_head__ = slot;
    lock_release(&reap_lock__);
    u64 sp = (slot_addr & ~15ULL) - 8ULL;
    *(u64 *)(usize)sp = 0ULL;
    struct tin_thread_req req;
    req.size_ = sizeof(req);
    req.fn_ = tin_thread_trampoline;
    req.arg_ = slot;
    req.stack_top_ = sp;
    req.tls_base_ = (u64)(usize)slot->tcb_;
    req.out_h_ = out_h;
    tin_status rc = (tin_status)tin_raw_call1(SYS_TIN_THREAD_CREATE, (i64)&req);
    if (rc != 0)
    {
        lock_acquire(&reap_lock__);
        struct tin_thread_slot *p = (struct tin_thread_slot *)0;
        struct tin_thread_slot *c = reap_head__;
        while (c)
        {
            if (c == slot)
            {
                if (p)
                    p->next_ = c->next_;
                else
                    reap_head__ = c->next_;
                break;
            }
            p = c;
            c = c->next_;
        }
        lock_release(&reap_lock__);
        tin_mem_unmap(map, total);
    }
    return rc;
}
tin_status tin_sys_mount(const char *dev, usize dev_len, const char *target, usize target_len, const char *fstype, usize fstype_len)
{
    if ((dev_len > 0 && !dev) || !target || (fstype_len > 0 && !fstype))
        return -err_fault;
    struct tin_mount_req req;
    req.size_ = sizeof(req);
    req.dev_ = dev;
    req.dev_len_ = dev_len;
    req.target_ = target;
    req.target_len_ = target_len;
    req.fstype_ = fstype;
    req.fstype_len_ = fstype_len;
    req.flags_ = 0;
    return (tin_status)tin_raw_call1(SYS_TIN_SYS_MOUNT, (i64)&req);
}
tin_status tin_sys_umount(const char *target, usize target_len)
{
    if (!target)
        return -err_fault;
    struct tin_mount_req req;
    req.size_ = sizeof(req);
    req.dev_ = (const char *)0;
    req.dev_len_ = 0;
    req.target_ = target;
    req.target_len_ = target_len;
    req.fstype_ = (const char *)0;
    req.fstype_len_ = 0;
    req.flags_ = 0;
    return (tin_status)tin_raw_call1(SYS_TIN_SYS_UMOUNT, (i64)&req);
}

// end