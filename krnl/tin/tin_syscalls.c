// tin_syscalls.c
// last updated: 20/11/2026
#include "tin/tin_handle.h"
#include "core/task.h"
#include "mm/heap.h"
#include "posix/errno.h"
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
struct tin_event_obj
{
    struct tin_kobj base_;
    u32 flags_;
    u32 signaled_;
};
static void tin_event__destroy(struct tin_kobj *obj)
{
    if (obj)
        mfree_kern(obj);
}
static const struct tin_kobj_ops tin_event_ops__ = {
    .destroy_ = tin_event__destroy};
static struct hnd_table *ensure_cur_hnd_table(void)
{
    if (!cur_task || !cur_task->is_ring3_ || !cur_task->vm_)
        return 0;
    struct task_vm *vm = cur_task->vm_;
    if (vm->handles_)
        return vm->handles_;
    irq_flags_t f;
    spin_lock_irqsave(&vm->vm_lock__, &f);
    if (!vm->handles_)
        vm->handles_ = hnd__table_create();
    struct hnd_table *tbl = vm->handles_;
    spin_unlock_irqrestore(&vm->vm_lock__, f);
    return tbl;
}
u64 sys_tin__handle_close(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct hnd_table *tbl = ensure_cur_hnd_table();
    if (!tbl)
        return (u64)-err_badf;
    return (u64)hnd__close(tbl, (tin_handle)arg1);
}
u64 sys_tin__handle_dup(u64 arg1, u64 arg2, u64 arg3)
{
    tin_handle src = (tin_handle)arg1;
    tin_rights rights = (tin_rights)arg2;
    tin_handle *user_out = (tin_handle *)arg3;
    if (!user_out)
        return (u64)-err_fault;
    struct hnd_table *tbl = ensure_cur_hnd_table();
    if (!tbl)
        return (u64)-err_nomem;
    tin_handle dst = TIN_HANDLE_INVALID;
    int rc = hnd__dup(tbl, src, rights, &dst);
    if (rc != 0)
        return (u64)rc;
    if (uaccess__to_user(user_out, &dst, sizeof(dst)) != 0)
    {
        hnd__close(tbl, dst);
        return (u64)-err_fault;
    }
    return 0;
}
u64 sys_tin__handle_info(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    tin_handle h = (tin_handle)arg1;
    void *user_out = (void *)arg2;
    if (!user_out)
        return (u64)-err_fault;
    struct hnd_table *tbl = ensure_cur_hnd_table();
    if (!tbl)
        return (u64)-err_badf;
    usize user_sz = 0;
    if (uaccess__from_user(&user_sz, user_out, sizeof(usize)) != 0)
        return (u64)-err_fault;
    if (user_sz == 0)
        user_sz = sizeof(struct tin_handle_desc);
    if (user_sz < sizeof(usize) || user_sz > 4096ULL)
        return (u64)-err_inval;
    struct tin_handle_desc desc;
    int rc = hnd__info(tbl, h, &desc);
    if (rc != 0)
        return (u64)rc;
    usize to_copy = (user_sz < sizeof(desc)) ? user_sz : sizeof(desc);
    desc.size_ = to_copy;
    if (uaccess__to_user(user_out, &desc, to_copy) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_tin__event_create(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    u32 flags = (u32)arg1;
    tin_handle *user_out = (tin_handle *)arg2;
    if (flags != 0)
        return (u64)-err_inval;
    if (!user_out)
        return (u64)-err_fault;
    struct hnd_table *tbl = ensure_cur_hnd_table();
    if (!tbl)
        return (u64)-err_nomem;
    struct tin_event_obj *ev = (struct tin_event_obj *)malloc_kern(sizeof(*ev));
    if (!ev)
        return (u64)-err_nomem;
    ev->base_.kind_ = _tin_kind_event;
    ev->base_.refcount_ = 1;
    ev->base_.ops_ = &tin_event_ops__;
    ev->flags_ = flags;
    ev->signaled_ = 0;
    tin_handle h = TIN_HANDLE_INVALID;
    tin_rights rights = TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER | TIN_RIGHT_WAIT | TIN_RIGHT_SIGNAL;
    int rc = hnd__alloc(tbl, &ev->base_, rights, 0, &h);
    tin_kobj__unref(&ev->base_);
    if (rc != 0)
        return (u64)rc;
    if (uaccess__to_user(user_out, &h, sizeof(h)) != 0)
    {
        hnd__close(tbl, h);
        return (u64)-err_fault;
    }
    return 0;
}
u64 sys_tin__event_signal(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    tin_handle h = (tin_handle)arg1;
    struct hnd_table *tbl = ensure_cur_hnd_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    int rc = hnd__get(tbl, h, _tin_kind_event, TIN_RIGHT_SIGNAL, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_event_obj *ev = (struct tin_event_obj *)obj;
    __atomic_store_n(&ev->signaled_, 1U, __ATOMIC_RELEASE);
    tin_kobj__unref(obj);
    return 0;
}

// end