// tin_syscalls.c
// last updated: 25/11/2026
#include "tin/tin_obj.h"
#include "core/task.h"
#include "posix/errno.h"
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "dlib/string.h"
struct hnd_table *tin_hnd__ensure_cur_table(void)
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
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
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
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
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
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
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
    memset(&desc, 0, sizeof(desc));
    int rc = hnd__info(tbl, h, &desc);
    if (rc != 0)
        return (u64)rc;
    if (desc.kind_ == _tin_kind_proc)
        desc.obj_id_ = tin_proc__fetch_hnd_pid(tbl, h);
    usize to_copy = (user_sz < sizeof(desc)) ? user_sz : sizeof(desc);
    desc.size_ = to_copy;
    if (uaccess__to_user(user_out, &desc, to_copy) != 0)
        return (u64)-err_fault;
    return 0;
}

// end