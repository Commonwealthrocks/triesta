// tin_proc.c
// last updated: 26/12/2026
#include "tin/tin_obj.h"
#include "core/task.h"
#include "crypto/random.h"
#include "dlib/string.h"
#include "exec/elf.h"
#include "fs/path_handler.h"
#include "fs/vfs.h"
#include "mm/heap.h"
#include "mm/pmm.h"
#include "mm/slab.h"
#include "mm/vmm.h"
#include "posix/errno.h"
#include "security/sandbox.h"
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
extern struct task *task_queue__;
extern smp_spinlock_t global_task_lock__;
extern void task__reap_dead_threads(void);
struct tin_proc_obj
{
    struct tin_kobj base_;
    smp_spinlock_t lock__;
    int pid_;
    int pgid_;
    int exit_code_;
    bool exited_;
    struct wait_queue exit_wq_;
    struct task *task_;
};
struct tin_thread_obj
{
    struct tin_kobj base_;
    smp_spinlock_t lock__;
    bool exited_;
    struct wait_queue exit_wq_;
};
static void tin_proc__destroy(struct tin_kobj *obj)
{
    if (obj)
        mfree_kern(obj);
}
static bool tin_proc__is_ready(struct tin_kobj *obj, u64 *out_next_tick)
{
    (void)out_next_tick;
    struct tin_proc_obj *p = (struct tin_proc_obj *)obj;
    return __atomic_load_n(&p->exited_, __ATOMIC_ACQUIRE);
}
static const struct tin_kobj_ops tin_proc_ops__ = {
    .destroy_ = tin_proc__destroy,
    .is_ready_ = tin_proc__is_ready};
static void tin_thread__destroy(struct tin_kobj *obj)
{
    if (obj)
        mfree_kern(obj);
}
static bool tin_thread__is_ready(struct tin_kobj *obj, u64 *out_next_tick)
{
    (void)out_next_tick;
    struct tin_thread_obj *th = (struct tin_thread_obj *)obj;
    return __atomic_load_n(&th->exited_, __ATOMIC_ACQUIRE);
}
static const struct tin_kobj_ops tin_thread_ops__ = {
    .destroy_ = tin_thread__destroy,
    .is_ready_ = tin_thread__is_ready};
void tin_proc__notify_exit(struct task *t, int exit_code)
{
    if (!t || !t->proc_obj_)
        return;
    struct tin_proc_obj *p = t->proc_obj_;
    t->proc_obj_ = 0;
    irq_flags_t f;
    spin_lock_irqsave(&p->lock__, &f);
    p->exit_code_ = exit_code;
    __atomic_store_n(&p->exited_, true, __ATOMIC_RELEASE);
    p->task_ = 0;
    spin_unlock_irqrestore(&p->lock__, f);
    tin_wait__pulse(&p->exit_wq_);
    tin_kobj__unref(&p->base_);
}
i32 tin_proc__fetch_hnd_pid(struct hnd_table *tbl, tin_handle h)
{
    if (!tbl)
        return -1;
    struct tin_kobj *obj = 0;
    if (hnd__get(tbl, h, _tin_kind_proc, 0, &obj, 0, 0) != 0)
        return -1;
    struct tin_proc_obj *p = (struct tin_proc_obj *)obj;
    i32 pid = p->pid_;
    tin_kobj__unref(obj);
    return pid;
}
void tin_thread__notify_exit(struct task *t)
{
    if (!t || !t->thread_obj_)
        return;
    struct tin_thread_obj *th = t->thread_obj_;
    t->thread_obj_ = 0;
    irq_flags_t f;
    spin_lock_irqsave(&th->lock__, &f);
    __atomic_store_n(&th->exited_, true, __ATOMIC_RELEASE);
    spin_unlock_irqrestore(&th->lock__, f);
    tin_wait__pulse(&th->exit_wq_);
    tin_kobj__unref(&th->base_);
}
static struct vfs_mount *resolve_mnt_safe(const char *path)
{
    const char *rel = 0;
    return vfs__resolve_mount(path, &rel);
}
static void lazy_seed_cur_startinfo(void)
{
    if (!cur_task || cur_task->has_tin_spawn_slots_)
        return;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return;
    memset(cur_task->tin_slots_, 0, sizeof(cur_task->tin_slots_));
    struct vfs_node **fds = task__fds(cur_task);
    for (int i = 0; i < 3; i++)
    {
        struct vfs_node *fn = fds ? fds[i] : 0;
        tin_rights r = TIN_RIGHT_STAT | TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER | TIN_RIGHT_WAIT;
        r |= (i == 0) ? TIN_RIGHT_READ : TIN_RIGHT_WRITE;
        tin_con__wrap_node(tbl, fn, r, 0, &cur_task->tin_slots_[i]);
    }
    const char *cwd = (cur_task->cwd_[0] != '\0') ? cur_task->cwd_ : "/";
    tin_rights dir_r = TIN_RIGHT_READ | TIN_RIGHT_WRITE | TIN_RIGHT_EXEC | TIN_RIGHT_STAT | TIN_RIGHT_LOOKUP | TIN_RIGHT_CREATE | TIN_RIGHT_UNLINK | TIN_RIGHT_ADMIN | TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER;
    if (!cur_task->is_unveil_active_ || is_unveil_ok(cur_task, cwd, UNVEIL_READ))
        tin_vfs__wrap_node(tbl, 0, _tin_kind_dir, cwd, resolve_mnt_safe(cwd), dir_r, 0, &cur_task->tin_slots_[3]);
    if (!cur_task->is_unveil_active_ || is_unveil_ok(cur_task, "/", UNVEIL_READ))
    {
        tin_rights root_r = dir_r | TIN_RIGHT_CROSS_MOUNT;
        tin_vfs__wrap_node(tbl, 0, _tin_kind_dir, "/", resolve_mnt_safe("/"), root_r, 0, &cur_task->tin_slots_[4]);
    }
    cur_task->has_tin_spawn_slots_ = true;
}
u64 sys_tin__startinfo(u64 arg1, u64 arg2, u64 arg3)
{
    void *user_info = (void *)arg1;
    void *user_blob = (void *)arg2;
    usize blob_cap = (usize)arg3;
    if (!user_info)
        return (u64)-err_fault;
    if (!cur_task || !cur_task->is_ring3_)
        return (u64)-err_perm;
    lazy_seed_cur_startinfo();
    struct tin_startinfo_data si;
    memset(&si, 0, sizeof(si));
    si.size_ = sizeof(si);
    si.argc_ = cur_task->tin_argc_;
    si.env_count_ = cur_task->tin_envc_;
    for (u32 i = 0; i < TIN_ABI_MAX_SLOTS; i++)
        si.slots_[i] = cur_task->tin_slots_[i];
    if (cur_task->tin_blob_ && cur_task->tin_blob_len_ > 0 && user_blob && blob_cap >= cur_task->tin_blob_len_)
    {
        if (uaccess__to_user(user_blob, cur_task->tin_blob_, cur_task->tin_blob_len_) != 0)
            return (u64)-err_fault;
        u32 argv_bytes = 0;
        u32 found = 0;
        while (argv_bytes < cur_task->tin_blob_len_ && found < cur_task->tin_argc_)
        {
            if (cur_task->tin_blob_[argv_bytes] == '\0')
                found++;
            argv_bytes++;
        }
        si.argv_blob_ = (si.argc_ > 0) ? (const char *)user_blob : 0;
        si.argv_blob_len_ = argv_bytes;
        if (si.env_count_ > 0 && cur_task->tin_blob_len_ > argv_bytes)
        {
            si.env_blob_ = (const char *)((const u8 *)user_blob + argv_bytes);
            si.env_blob_len_ = cur_task->tin_blob_len_ - argv_bytes;
        }
    }
    if (uaccess__to_user(user_info, &si, sizeof(si)) != 0)
        return (u64)-err_fault;
    return 0;
}
static int parse_nul_blob(const u8 *blob, usize blob_len, u32 expected_cnt, char **out_vec)
{
    if (expected_cnt == 0)
        return 0;
    if (!blob || blob_len == 0)
        return -err_inval;
    if (blob[blob_len - 1] != '\0')
        return -err_inval;
    usize off = 0;
    for (u32 i = 0; i < expected_cnt; i++)
    {
        if (off >= blob_len)
            return -err_inval;
        out_vec[i] = (char *)(blob + off);
        while (off < blob_len && blob[off] != '\0')
            off++;
        if (off >= blob_len)
            return -err_inval;
        off++;
    }
    return 0;
}
u64 sys_tin__proc_spawn(u64 arg1, u64 arg2, u64 arg3)
{
    if (!cur_task || !cur_task->is_ring3_)
        return (u64)-err_perm;
    tin_handle exe_h = (tin_handle)arg1;
    void *user_opts = (void *)arg2;
    tin_handle *user_out_proc = (tin_handle *)arg3;
    if (!user_out_proc)
        return (u64)-err_fault;
    struct tin_spawn_opts_data opts;
    memset(&opts, 0, sizeof(opts));
    struct elf_spawn_cred cred;
    memset(&cred, 0, sizeof(cred));
    if (user_opts)
    {
        int crc = uaccess__copy_ext(&opts, sizeof(opts), user_opts, 4096ULL);
        if (crc != 0)
            return (u64)crc;
        if ((opts.flags_ & ~TIN_ABI_SPAWN_ALL) != 0)
            return (u64)-err_inval;
        if ((opts.flags_ & (TIN_ABI_SPAWN_SETCRED | TIN_ABI_SPAWN_SETROOT)) != 0)
        {
            if (cur_task->euid_ != 0)
                return (u64)-err_perm;
        }
        if (opts.flags_ & TIN_ABI_SPAWN_SETCRED)
        {
            if (opts.uid_ > 65535U || opts.gid_ > 65535U)
                return (u64)-err_inval;
            cred.set_cred_ = true;
            cred.uid_ = opts.uid_;
            cred.gid_ = opts.gid_;
        }
        if (opts.flags_ & TIN_ABI_SPAWN_NEW_PGROUP)
            cred.new_pgroup_ = true;
        if (opts.flags_ & TIN_ABI_SPAWN_SETROOT)
        {
            if (!opts.root_dir_ || opts.root_dir_len_ == 0 || opts.root_dir_len_ >= sizeof(cred.root_dir_))
                return (u64)-err_inval;
            char raw_root[256];
            if (uaccess__from_user(raw_root, opts.root_dir_, opts.root_dir_len_) != 0)
                return (u64)-err_fault;
            for (usize i = 0; i < opts.root_dir_len_; i++)
            {
                if (raw_root[i] == '\0')
                    return (u64)-err_inval;
            }
            raw_root[opts.root_dir_len_] = '\0';
            int uerr = -err_acces;
            if (!is_unveil_canon_ok(cur_task, raw_root, true, UNVEIL_READ, &uerr))
                return (u64)uerr;
            int rrc = vfs__resolve_canon(raw_root, true, cred.root_dir_, (int)sizeof(cred.root_dir_));
            if (rrc != 0)
                return (u64)rrc;
            struct stat rst;
            if (vfs__stat_abs(cred.root_dir_, &rst) != 0)
                return (u64)-err_noent;
            if (!rst.is_dir_)
                return (u64)-err_notdir;
            cred.set_root_ = true;
        }
        if (opts.flags_ & TIN_ABI_SPAWN_SETCWD)
        {
            if (!opts.cwd_ || opts.cwd_len_ == 0 || opts.cwd_len_ >= sizeof(cred.cwd_))
                return (u64)-err_inval;
            char raw_cwd[256];
            if (uaccess__from_user(raw_cwd, opts.cwd_, opts.cwd_len_) != 0)
                return (u64)-err_fault;
            for (usize i = 0; i < opts.cwd_len_; i++)
            {
                if (raw_cwd[i] == '\0')
                    return (u64)-err_inval;
            }
            raw_cwd[opts.cwd_len_] = '\0';
            if (cred.set_root_)
            {
                path__norm_full(raw_cwd, "/", cred.cwd_, (int)sizeof(cred.cwd_));
                char host_cwd[256];
                usize rlen = strlen(cred.root_dir_);
                while (rlen > 1 && cred.root_dir_[rlen - 1] == '/')
                    rlen--;
                usize pos = 0;
                for (; pos < rlen && pos < sizeof(host_cwd) - 2; pos++)
                    host_cwd[pos] = cred.root_dir_[pos];
                if (strcmp(cred.cwd_, "/") != 0)
                {
                    if (cred.cwd_[0] != '/' && pos < sizeof(host_cwd) - 1)
                        host_cwd[pos++] = '/';
                    for (usize j = 0; cred.cwd_[j] && pos < sizeof(host_cwd) - 1; j++)
                        host_cwd[pos++] = cred.cwd_[j];
                }
                host_cwd[pos] = '\0';
                if (!is_unveil_safe_ok(cur_task, host_cwd, UNVEIL_READ))
                    return (u64)-err_acces;
                struct stat cst;
                if (vfs__stat_abs(host_cwd, &cst) != 0)
                    return (u64)-err_noent;
                if (!cst.is_dir_)
                    return (u64)-err_notdir;
            }
            else
            {
                int uerr = -err_acces;
                if (!is_unveil_canon_ok(cur_task, raw_cwd, true, UNVEIL_READ, &uerr))
                    return (u64)uerr;
                vfs__norm_task_path(raw_cwd, vfs__fetch_cur_cwd(), cred.cwd_, (int)sizeof(cred.cwd_));
                struct stat cst;
                if (vfs__stat(cred.cwd_, &cst) != 0)
                    return (u64)-err_noent;
                if (!cst.is_dir_)
                    return (u64)-err_notdir;
            }
            cred.set_cwd_ = true;
        }
    }
    if (opts.argc_ > TIN_ABI_MAX_ARGC || opts.env_count_ > TIN_ABI_MAX_ARGC ||
        opts.argv_blob_len_ > TIN_ABI_MAX_BLOB || opts.env_blob_len_ > TIN_ABI_MAX_BLOB ||
        (opts.argv_blob_len_ + opts.env_blob_len_) > TIN_ABI_MAX_BLOB ||
        opts.inherit_count_ > TIN_ABI_MAX_SLOTS)
        return (u64)-err_2big;
    struct hnd_table *ptbl = tin_hnd__ensure_cur_table();
    if (!ptbl)
        return (u64)-err_nomem;
    struct tin_kobj *exe_kobj = 0;
    int rc = hnd__get(ptbl, exe_h, _tin_kind_file, TIN_RIGHT_EXEC, &exe_kobj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    char exe_label[TIN_ABI_PATH_MAX];
    exe_label[0] = '\0';
    struct vfs_node *exe_node = tin_vfs__fetch_exe_node(exe_kobj, exe_label, sizeof(exe_label));
    if (!exe_node)
    {
        tin_kobj__unref(exe_kobj);
        return (u64)-err_noexec;
    }
    if (exe_label[0] && !is_unveil_safe_ok(cur_task, exe_label, UNVEIL_EXEC))
    {
        tin_kobj__unref(exe_kobj);
        return (u64)-err_acces;
    }
    usize total_blob = opts.argv_blob_len_ + opts.env_blob_len_;
    u8 *kblob = 0;
    char **kargv = 0;
    char **kenvp = 0;
    if (total_blob > 0)
    {
        kblob = (u8 *)malloc_kern(total_blob);
        if (!kblob)
        {
            tin_kobj__unref(exe_kobj);
            return (u64)-err_nomem;
        }
        if (opts.argv_blob_len_ > 0)
        {
            if (!opts.argv_blob_ || uaccess__from_user(kblob, opts.argv_blob_, opts.argv_blob_len_) != 0)
            {
                mfree_kern(kblob);
                tin_kobj__unref(exe_kobj);
                return (u64)-err_fault;
            }
        }
        if (opts.env_blob_len_ > 0)
        {
            if (!opts.env_blob_ || uaccess__from_user(kblob + opts.argv_blob_len_, opts.env_blob_, opts.env_blob_len_) != 0)
            {
                mfree_kern(kblob);
                tin_kobj__unref(exe_kobj);
                return (u64)-err_fault;
            }
        }
    }
    if (opts.argc_ > 0)
    {
        kargv = (char **)malloc_kern((u64)opts.argc_ * sizeof(char *));
        if (!kargv || parse_nul_blob(kblob, opts.argv_blob_len_, opts.argc_, kargv) != 0)
        {
            if (kargv)
                mfree_kern(kargv);
            if (kblob)
                mfree_kern(kblob);
            tin_kobj__unref(exe_kobj);
            return (u64)-err_inval;
        }
    }
    if (opts.env_count_ > 0)
    {
        kenvp = (char **)malloc_kern((u64)opts.env_count_ * sizeof(char *));
        if (!kenvp || parse_nul_blob(kblob ? (kblob + opts.argv_blob_len_) : 0, opts.env_blob_len_, opts.env_count_, kenvp) != 0)
        {
            if (kenvp)
                mfree_kern(kenvp);
            if (kargv)
                mfree_kern(kargv);
            if (kblob)
                mfree_kern(kblob);
            tin_kobj__unref(exe_kobj);
            return (u64)-err_inval;
        }
    }
    struct hnd_table *child_tbl = hnd__table_create();
    if (!child_tbl)
    {
        if (kenvp)
            mfree_kern(kenvp);
        if (kargv)
            mfree_kern(kargv);
        if (kblob)
            mfree_kern(kblob);
        tin_kobj__unref(exe_kobj);
        return (u64)-err_nomem;
    }
    u32 child_slots[TIN_ABI_MAX_SLOTS];
    memset(child_slots, 0, sizeof(child_slots));
    bool used_slots[TIN_ABI_MAX_SLOTS];
    memset(used_slots, 0, sizeof(used_slots));
    struct vfs_node *slot_fds[3] = {0, 0, 0};
    if (opts.inherit_count_ > 0)
    {
        if (!opts.inherit_)
        {
            hnd__table_destroy(child_tbl);
            if (kenvp)
                mfree_kern(kenvp);
            if (kargv)
                mfree_kern(kargv);
            if (kblob)
                mfree_kern(kblob);
            tin_kobj__unref(exe_kobj);
            return (u64)-err_fault;
        }
        struct tin_spawn_inherit_data inh[TIN_ABI_MAX_SLOTS];
        if (uaccess__from_user(inh, opts.inherit_, opts.inherit_count_ * sizeof(inh[0])) != 0)
        {
            hnd__table_destroy(child_tbl);
            if (kenvp)
                mfree_kern(kenvp);
            if (kargv)
                mfree_kern(kargv);
            if (kblob)
                mfree_kern(kblob);
            tin_kobj__unref(exe_kobj);
            return (u64)-err_fault;
        }
        for (u32 i = 0; i < opts.inherit_count_; i++)
        {
            if (inh[i].dst_slot_ >= TIN_ABI_MAX_SLOTS || used_slots[inh[i].dst_slot_])
            {
                for (int s = 0; s < 3; s++)
                {
                    if (slot_fds[s])
                        vfs__rel_node(slot_fds[s]);
                }
                hnd__table_destroy(child_tbl);
                if (kenvp)
                    mfree_kern(kenvp);
                if (kargv)
                    mfree_kern(kargv);
                if (kblob)
                    mfree_kern(kblob);
                tin_kobj__unref(exe_kobj);
                return (u64)-err_inval;
            }
            if ((inh[i].rights_ & ~TIN_RIGHT_ALL_VALID) != 0)
            {
                for (int s = 0; s < 3; s++)
                {
                    if (slot_fds[s])
                        vfs__rel_node(slot_fds[s]);
                }
                hnd__table_destroy(child_tbl);
                if (kenvp)
                    mfree_kern(kenvp);
                if (kargv)
                    mfree_kern(kargv);
                if (kblob)
                    mfree_kern(kblob);
                tin_kobj__unref(exe_kobj);
                return (u64)-err_inval;
            }
            struct tin_kobj *sobj = 0;
            tin_rights sr = 0;
            u32 sf = 0;
            rc = hnd__get(ptbl, inh[i].src_, _tin_kind_none, TIN_RIGHT_TRANSFER, &sobj, &sr, &sf);
            if (rc == 0 && (inh[i].rights_ & sr) != inh[i].rights_)
            {
                tin_kobj__unref(sobj);
                rc = -err_perm;
            }
            if (rc == 0)
            {
                tin_rights granted = inh[i].rights_ ? inh[i].rights_ : sr;
                rc = hnd__alloc(child_tbl, sobj, granted, sf, &child_slots[inh[i].dst_slot_]);
                if (rc == 0 && inh[i].dst_slot_ < 3)
                {
                    struct vfs_node *bn = tin_vfs__borrow_node(sobj);
                    if (bn)
                    {
                        u32 acc = bn->flags_ & 3U;
                        bool is_r_ok = (acc != O_WRONLY) ? ((granted & TIN_RIGHT_READ) != 0) : true;
                        bool is_w_ok = (acc != O_RDONLY) ? ((granted & TIN_RIGHT_WRITE) != 0) : true;
                        if (is_r_ok && is_w_ok)
                        {
                            __sync_add_and_fetch(&bn->refcount_, 1);
                            slot_fds[inh[i].dst_slot_] = bn;
                        }
                    }
                }
                tin_kobj__unref(sobj);
            }
            if (rc != 0)
            {
                for (int s = 0; s < 3; s++)
                {
                    if (slot_fds[s])
                        vfs__rel_node(slot_fds[s]);
                }
                hnd__table_destroy(child_tbl);
                if (kenvp)
                    mfree_kern(kenvp);
                if (kargv)
                    mfree_kern(kargv);
                if (kblob)
                    mfree_kern(kblob);
                tin_kobj__unref(exe_kobj);
                return (u64)rc;
            }
            used_slots[inh[i].dst_slot_] = true;
        }
    }
    struct tin_proc_obj *pobj = (struct tin_proc_obj *)malloc_kern(sizeof(*pobj));
    if (!pobj)
    {
        for (int s = 0; s < 3; s++)
        {
            if (slot_fds[s])
                vfs__rel_node(slot_fds[s]);
        }
        hnd__table_destroy(child_tbl);
        if (kenvp)
            mfree_kern(kenvp);
        if (kargv)
            mfree_kern(kargv);
        if (kblob)
            mfree_kern(kblob);
        tin_kobj__unref(exe_kobj);
        return (u64)-err_nomem;
    }
    memset(pobj, 0, sizeof(*pobj));
    pobj->base_.kind_ = _tin_kind_proc;
    pobj->base_.refcount_ = 1;
    pobj->base_.ops_ = &tin_proc_ops__;
    pobj->lock__ = SMP_SPINLOCK_INIT;
    wq__init(&pobj->exit_wq_);
    struct task *child = 0;
    rc = elf__load_exec_from_node_ex(exe_node, exe_label, (int)opts.argc_, kargv, (int)opts.env_count_, kenvp, opts.profile_, &cred, &child);
    if (kenvp)
        mfree_kern(kenvp);
    if (kargv)
        mfree_kern(kargv);
    tin_kobj__unref(exe_kobj);
    if (rc != 0 || !child)
    {
        for (int s = 0; s < 3; s++)
        {
            if (slot_fds[s])
                vfs__rel_node(slot_fds[s]);
        }
        tin_kobj__unref(&pobj->base_);
        hnd__table_destroy(child_tbl);
        if (kblob)
            mfree_kern(kblob);
        return (u64)(rc ? rc : -err_noexec);
    }
    for (int s = 0; s < 3; s++)
    {
        if (slot_fds[s])
        {
            if (child->vm_->fds_[s])
                vfs__rel_node(child->vm_->fds_[s]);
            child->vm_->fds_[s] = slot_fds[s];
        }
    }
    child->vm_->handles_ = child_tbl;
    memcpy(child->tin_slots_, child_slots, sizeof(child_slots));
    child->has_tin_spawn_slots_ = true;
    child->tin_blob_ = kblob;
    child->tin_blob_len_ = (u32)total_blob;
    child->tin_argc_ = opts.argc_;
    child->tin_envc_ = opts.env_count_;
    pobj->pid_ = child->pid_;
    pobj->pgid_ = child->pgid_;
    pobj->task_ = child;
    tin_kobj__ref(&pobj->base_);
    child->proc_obj_ = pobj;
    tin_handle out_ph = TIN_HANDLE_INVALID;
    tin_rights prights = TIN_RIGHT_WAIT | TIN_RIGHT_KILL | TIN_RIGHT_SIGNAL | TIN_RIGHT_STAT | TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER;
    rc = hnd__alloc(ptbl, &pobj->base_, prights, 0, &out_ph);
    tin_kobj__unref(&pobj->base_);
    if (rc != 0 || uaccess__to_user(user_out_proc, &out_ph, sizeof(out_ph)) != 0)
    {
        if (out_ph != TIN_HANDLE_INVALID)
            hnd__close(ptbl, out_ph);
        child->proc_obj_ = 0;
        tin_kobj__unref(&pobj->base_);
        rm_task(child);
        return (u64)(rc ? rc : -err_fault);
    }
    task__enq(child);
    return 0;
}
u64 sys_tin__sandbox_apply(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (!cur_task || !cur_task->is_ring3_)
        return (u64)-err_perm;
    u32 mask = (u32)arg1;
    if ((mask & ~0xFFU) != 0)
        return (u64)-err_inval;
    mask = sandbox__expand_legacy_mask(mask);
    if (!cur_task->is_pledge_active_)
    {
        cur_task->is_pledge_active_ = 1;
        cur_task->pledge_flags_ = mask;
    }
    else
    {
        cur_task->pledge_flags_ &= mask;
    }
    if (cur_task->has_exec_pledge_)
        cur_task->exec_pledge_flags_ &= cur_task->pledge_flags_;
    task__sync_tgid_sandbox(cur_task);
    return 0;
}
u64 sys_tin__rand_fill(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    void *user_buf = (void *)arg1;
    usize len = (usize)arg2;
    if (len == 0)
        return 0;
    if (len > 4096U)
        return (u64)-err_inval;
    if (!user_buf)
        return (u64)-err_fault;
    u8 kbuf[4096];
    csprng__fetch_bytes(kbuf, len);
    if (uaccess__to_user(user_buf, kbuf, len) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_tin__proc_exit(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (cur_task)
        task__kill_thread_group(cur_task->tgid_, cur_task);
    task__terminate_cur((int)arg1, 0);
    return 0;
}
u64 sys_tin__proc_exit_code(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    if (!arg2)
        return (u64)-err_fault;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    int rc = hnd__get(tbl, (tin_handle)arg1, _tin_kind_proc, TIN_RIGHT_STAT, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_proc_obj *p = (struct tin_proc_obj *)obj;
    irq_flags_t f;
    spin_lock_irqsave(&p->lock__, &f);
    bool done = p->exited_;
    i32 code = p->exit_code_;
    spin_unlock_irqrestore(&p->lock__, f);
    tin_kobj__unref(obj);
    if (!done)
        return (u64)-err_again;
    if (uaccess__to_user((void *)arg2, &code, sizeof(code)) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_tin__proc_kill(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    int rc = hnd__get(tbl, (tin_handle)arg1, _tin_kind_proc, TIN_RIGHT_KILL, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_proc_obj *p = (struct tin_proc_obj *)obj;
    irq_flags_t f;
    spin_lock_irqsave(&p->lock__, &f);
    int pid = p->pid_;
    bool done = p->exited_;
    spin_unlock_irqrestore(&p->lock__, f);
    tin_kobj__unref(obj);
    if (done || pid <= 1)
        return (u64)(done ? 0 : -err_perm);
    return (u64)task__send_sig_pid(pid, 9);
}
u64 sys_tin__proc_signal(u64 arg1, u64 arg2, u64 arg3)
{
    tin_handle h = (tin_handle)arg1;
    u32 signum = (u32)arg2;
    u32 flags = (u32)arg3;
    if (signum == 0 || signum >= 32 || (flags & ~TIN_ABI_SIG_ALL) != 0)
        return (u64)-err_inval;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    int rc = hnd__get(tbl, h, _tin_kind_proc, TIN_RIGHT_SIGNAL, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_proc_obj *p = (struct tin_proc_obj *)obj;
    irq_flags_t f;
    spin_lock_irqsave(&p->lock__, &f);
    int pid = p->pid_;
    int pgid = p->pgid_;
    bool done = p->exited_;
    spin_unlock_irqrestore(&p->lock__, f);
    tin_kobj__unref(obj);
    if (pid <= 1)
        return (u64)-err_perm;
    if (done)
        return 0;
    if ((flags & TIN_ABI_SIG_GROUP) && pgid > 1 && pgid == pid)
    {
        int targets[64];
        int tcnt = 0;
        irq_flags_t gf;
        spin_lock_irqsave(&global_task_lock__, &gf);
        if (task_queue__)
        {
            struct task *curr = task_queue__;
            do
            {
                if (curr->pid_ > 1 && curr->pgid_ == pgid && curr->state_ != _task_dead && tcnt < 64)
                    targets[tcnt++] = curr->pid_;
                curr = curr->global_next_;
            } while (curr && curr != task_queue__);
        }
        spin_unlock_irqrestore(&global_task_lock__, gf);
        if (tcnt == 0 && !done)
            return (u64)task__send_sig_pid(pid, (int)signum);
        int last_rc = 0;
        bool any_ok = false;
        for (int i = 0; i < tcnt; i++)
        {
            int sr = task__send_sig_pid(targets[i], (int)signum);
            if (sr == 0)
                any_ok = true;
            else
                last_rc = sr;
        }
        return any_ok ? 0ULL : (u64)last_rc;
    }
    if (done)
        return 0;
    return (u64)task__send_sig_pid(pid, (int)signum);
}
u64 sys_tin__proc_self(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    tin_handle *user_out = (tin_handle *)arg1;
    if (!user_out)
        return (u64)-err_fault;
    if (!cur_task || !cur_task->is_ring3_)
        return (u64)-err_perm;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_nomem;
    struct tin_proc_obj *pobj = cur_task->proc_obj_;
    if (!pobj)
    {
        pobj = (struct tin_proc_obj *)malloc_kern(sizeof(*pobj));
        if (!pobj)
            return (u64)-err_nomem;
        memset(pobj, 0, sizeof(*pobj));
        pobj->base_.kind_ = _tin_kind_proc;
        pobj->base_.refcount_ = 1;
        pobj->base_.ops_ = &tin_proc_ops__;
        pobj->lock__ = SMP_SPINLOCK_INIT;
        wq__init(&pobj->exit_wq_);
        pobj->pid_ = cur_task->pid_;
        pobj->task_ = cur_task;
        cur_task->proc_obj_ = pobj;
    }
    tin_handle out = TIN_HANDLE_INVALID;
    tin_rights r = TIN_RIGHT_STAT | TIN_RIGHT_WAIT | TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER;
    int rc = hnd__alloc(tbl, &pobj->base_, r, 0, &out);
    if (rc != 0)
        return (u64)rc;
    if (uaccess__to_user(user_out, &out, sizeof(out)) != 0)
    {
        hnd__close(tbl, out);
        return (u64)-err_fault;
    }
    return 0;
}
u64 sys_tin__proc_list(u64 arg1, u64 arg2, u64 arg3)
{
    struct tin_proc_info_data *user_buf = (struct tin_proc_info_data *)arg1;
    usize max_cnt = (usize)arg2;
    usize *user_out_n = (usize *)arg3;
    if (!user_out_n || (max_cnt > 0 && !user_buf))
        return (u64)-err_fault;
    if (max_cnt > 128U)
        max_cnt = 128U;
    struct tin_proc_info_data *klist = (struct tin_proc_info_data *)malloc_kern(sizeof(*klist) * (max_cnt ? max_cnt : 1U));
    if (!klist)
        return (u64)-err_nomem;
    usize n = 0;
    irq_flags_t f;
    spin_lock_irqsave(&global_task_lock__, &f);
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr->state_ != _task_dead && n < max_cnt)
            {
                memset(&klist[n], 0, sizeof(klist[n]));
                klist[n].pid_ = curr->pid_;
                klist[n].ppid_ = curr->ppid_;
                klist[n].uid_ = (u32)curr->uid_;
                klist[n].state_ = (u32)curr->state_;
                strncpy(klist[n].name_, curr->cmdline_, sizeof(klist[n].name_) - 1);
                n++;
            }
            curr = curr->global_next_;
        } while (curr && curr != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, f);
    int rc = 0;
    if (n > 0 && uaccess__to_user(user_buf, klist, n * sizeof(*klist)) != 0)
        rc = -err_fault;
    mfree_kern(klist);
    if (rc == 0 && uaccess__to_user(user_out_n, &n, sizeof(n)) != 0)
        rc = -err_fault;
    return (u64)rc;
}
u64 sys_tin__thread_create(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (!cur_task || !cur_task->is_ring3_ || !cur_task->vm_)
        return (u64)-err_perm;
    struct tin_thread_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (!req.fn_ || !req.out_h_)
        return (u64)-err_fault;
    u64 entry = (u64)req.fn_;
    u64 sp = req.stack_top_ & ~0x7ULL;
    if (entry < 0x400000000ULL || entry >= 0x8000000000ULL ||
        sp < 0x400000000ULL || sp >= 0x8000000000ULL)
        return (u64)-err_fault;
    if (req.tls_base_ != 0 &&
        (req.tls_base_ < 0x400000000ULL || req.tls_base_ >= 0x8000000000ULL))
        return (u64)-err_inval;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_nomem;
    struct tin_thread_obj *th = (struct tin_thread_obj *)malloc_kern(sizeof(*th));
    if (!th)
        return (u64)-err_nomem;
    memset(th, 0, sizeof(*th));
    th->base_.kind_ = _tin_kind_thread;
    th->base_.refcount_ = 1;
    th->base_.ops_ = &tin_thread_ops__;
    th->lock__ = SMP_SPINLOCK_INIT;
    wq__init(&th->exit_wq_);
    struct task *child = (struct task *)malloc_kern(sizeof(struct task));
    u64 child_kstack = (u64)malloc_kern(KSTACK_SIZE);
    if (!child || !child_kstack)
    {
        if (child_kstack)
            mfree_kern((void *)child_kstack);
        if (child)
            mfree_kern(child);
        tin_kobj__unref(&th->base_);
        return (u64)-err_nomem;
    }
    memset(child, 0, sizeof(struct task));
    child->pid_ = task__alloc_pid();
    child->tgid_ = cur_task->tgid_;
    child->pgid_ = cur_task->pgid_;
    child->sid_ = cur_task->sid_;
    child->is_thread_ = 1;
    child->ppid_ = cur_task->pid_;
    child->state_ = _task_running;
    child->is_ring3_ = 1;
    child->entry_ = (void (*)(void))entry;
    child->kernel_stack_ = child_kstack + KSTACK_SIZE;
    child->cr3_ = cur_task->cr3_;
    __sync_add_and_fetch(&cur_task->vm_->refcount_, 1);
    child->vm_ = cur_task->vm_;
    child->heap_end_ = cur_task->vm_->heap_end_;
    child->mmap_end_ = cur_task->vm_->mmap_end_;
    strncpy(child->cmdline_, cur_task->cmdline_, sizeof(child->cmdline_) - 1);
    strncpy(child->cwd_, cur_task->cwd_, sizeof(child->cwd_) - 1);
    strncpy(child->root_dir_, cur_task->root_dir_, sizeof(child->root_dir_) - 1);
    strncpy(child->username_, cur_task->username_, sizeof(child->username_) - 1);
    child->uid_ = cur_task->uid_;
    child->gid_ = cur_task->gid_;
    child->euid_ = cur_task->euid_;
    child->egid_ = cur_task->egid_;
    child->suid_ = cur_task->suid_;
    child->sgid_ = cur_task->sgid_;
    child->ngroups_ = cur_task->ngroups_;
    for (int i = 0; i < TASK_MAX_GROUPS; i++)
        child->groups_[i] = cur_task->groups_[i];
    child->umask_ = cur_task->umask_;
    child->is_posix_allowed_ = cur_task->is_posix_allowed_;
    child->is_posix_oz_ = cur_task->is_posix_oz_;
    child->is_pledge_active_ = cur_task->is_pledge_active_;
    child->pledge_flags_ = cur_task->pledge_flags_;
    child->has_exec_pledge_ = cur_task->has_exec_pledge_;
    child->exec_pledge_flags_ = cur_task->exec_pledge_flags_;
    child->is_unveil_active_ = cur_task->is_unveil_active_;
    child->is_unveil_locked_ = cur_task->is_unveil_locked_;
    child->unveil_paths_ = 0;
    void (**cur_sh)(int) = task__sig_handlers(cur_task);
    void (**cur_sr)(void) = task__sig_restorers(cur_task);
    for (int i = 0; i < 32; i++)
    {
        child->sig_handlers_[i] = cur_sh[i];
        child->sig_restorers_[i] = cur_sr[i];
    }
    // i know i can't stay by your side
    // forever?
    // but i know!
    // i won't forget!
    // your beauty!
    // my black diamond!
    child->user_fs_base_ = req.tls_base_;
    memcpy(child->fpu_state_, cur_task->fpu_state_, sizeof(child->fpu_state_));
    u64 *ksp = (u64 *)child->kernel_stack_;
    *(--ksp) = 0x23;
    *(--ksp) = sp;
    *(--ksp) = 0x202ULL;
    *(--ksp) = 0x2B;
    *(--ksp) = entry;
    *(--ksp) = 0;
    *(--ksp) = 0;
    *(--ksp) = 0;
    *(--ksp) = 0;
    *(--ksp) = 0;
    *(--ksp) = (u64)req.arg_;
    *(--ksp) = 0;
    *(--ksp) = 0;
    *(--ksp) = 0;
    *(--ksp) = 0;
    *(--ksp) = 0;
    *(--ksp) = 0;
    *(--ksp) = 0;
    *(--ksp) = 0;
    *(--ksp) = 0;
    child->rsp_ = (u64)ksp;
    tin_kobj__ref(&th->base_);
    child->thread_obj_ = th;
    tin_handle out_h = TIN_HANDLE_INVALID;
    tin_rights r = TIN_RIGHT_WAIT | TIN_RIGHT_STAT | TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER;
    rc = hnd__alloc(tbl, &th->base_, r, 0, &out_h);
    tin_kobj__unref(&th->base_);
    if (rc != 0 || uaccess__to_user(req.out_h_, &out_h, sizeof(out_h)) != 0)
    {
        if (out_h != TIN_HANDLE_INVALID)
            hnd__close(tbl, out_h);
        child->thread_obj_ = 0;
        tin_kobj__unref(&th->base_);
        task_vm__release(child);
        if (child->unveil_paths_)
            mfree_kern(child->unveil_paths_);
        mfree_kern((void *)child_kstack);
        mfree_kern(child);
        return (u64)(rc ? rc : -err_fault);
    }
    if (task__enq_thread_synced(child, cur_task) != 0)
    {
        hnd__close(tbl, out_h);
        child->thread_obj_ = 0;
        tin_kobj__unref(&th->base_);
        task_vm__release(child);
        mfree_kern((void *)child_kstack);
        mfree_kern(child);
        return (u64)-err_again;
    }
    return 0;
}

// end