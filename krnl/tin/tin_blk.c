// tin_blk.c
// last updated: 20/11/2026
#include "tin/tin_obj.h"
#include "core/task.h"
#include "dlib/string.h"
#include "drivers/blkdev.h"
#include "mm/heap.h"
#include "posix/errno.h"
#include "syscalls/uaccess.h"
struct tin_blk_obj
{
    struct tin_kobj base_;
    int drive_;
    u64 start_lba_;
    u64 sect_cnt_;
    u32 sect_sz_;
    bool is_part_;
    bool is_subview_;
    char name_[16];
    char ctrl_[16];
};
static void tin_blk__destroy(struct tin_kobj *obj)
{
    if (obj)
        mfree_kern(obj);
}
static bool tin_blk__is_ready(struct tin_kobj *obj, u64 *out_next_tick)
{
    (void)obj;
    (void)out_next_tick;
    return true;
}
static const struct tin_kobj_ops tin_blk_ops__ = {
    .destroy_ = tin_blk__destroy,
    .is_ready_ = tin_blk__is_ready};
static bool has_blk_write_access(void)
{
    return !cur_task || !cur_task->is_ring3_ || cur_task->euid_ == 0;
}
u64 sys_tin__blk_enum(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_blk_enum_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (!req.out_n_ || (req.cap_ > 0 && !req.entries_))
        return (u64)-err_fault;
    if (req.cap_ > BLKDEV_MAX)
        req.cap_ = BLKDEV_MAX;
    struct tin_blk_info_data kents[BLKDEV_MAX];
    usize cnt = 0;
    for (int i = 0; i < BLKDEV_MAX; i++)
    {
        const struct blk_dev *bd = blk__fetch_dev(i);
        if (!bd)
            continue;
        if (cnt < req.cap_)
        {
            struct tin_blk_info_data *d = &kents[cnt];
            memset(d, 0, sizeof(*d));
            d->size_ = sizeof(*d);
            d->total_sects_ = bd->total_sects_;
            d->sect_sz_ = bd->sect_sz_;
            d->drive_ = i;
            d->is_part_ = bd->is_part_ ? 1U : 0U;
            d->is_subview_ = 0U;
            strncpy(d->name_, bd->name_, sizeof(d->name_) - 1);
            strncpy(d->ctrl_, bd->ctrl_, sizeof(d->ctrl_) - 1);
        }
        cnt++;
    }
    usize copy_n = cnt < req.cap_ ? cnt : req.cap_;
    if (copy_n > 0 && uaccess__to_user(req.entries_, kents, copy_n * sizeof(kents[0])) != 0)
        return (u64)-err_fault;
    if (uaccess__to_user(req.out_n_, &copy_n, sizeof(copy_n)) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_tin__blk_open(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_blk_open_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (!req.name_ || !req.out_h_)
        return (u64)-err_fault;
    if (req.name_len_ == 0 || req.name_len_ >= 16U)
        return (u64)-err_inval;
    if ((req.rights_ & ~TIN_RIGHT_ALL_VALID) != 0)
        return (u64)-err_inval;
    if (!has_blk_write_access() && (req.rights_ & (TIN_RIGHT_WRITE | TIN_RIGHT_ADMIN)))
        return (u64)-err_acces;
    char kname[16];
    if (uaccess__from_user(kname, req.name_, req.name_len_) != 0)
        return (u64)-err_fault;
    kname[req.name_len_] = '\0';
    int found = -1;
    const struct blk_dev *fbd = 0;
    for (int i = 0; i < BLKDEV_MAX; i++)
    {
        const struct blk_dev *bd = blk__fetch_dev(i);
        if (bd && strcmp(bd->name_, kname) == 0)
        {
            found = i;
            fbd = bd;
            break;
        }
    }
    if (found < 0 || !fbd)
        return (u64)-err_noent;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_nomem;
    struct tin_blk_obj *bo = (struct tin_blk_obj *)malloc_kern(sizeof(*bo));
    if (!bo)
        return (u64)-err_nomem;
    memset(bo, 0, sizeof(*bo));
    bo->base_.kind_ = _tin_kind_blk;
    bo->base_.refcount_ = 1;
    bo->base_.ops_ = &tin_blk_ops__;
    bo->drive_ = found;
    bo->start_lba_ = 0;
    bo->sect_cnt_ = fbd->total_sects_;
    bo->sect_sz_ = fbd->sect_sz_;
    bo->is_part_ = fbd->is_part_;
    bo->is_subview_ = false;
    strncpy(bo->name_, fbd->name_, sizeof(bo->name_) - 1);
    strncpy(bo->ctrl_, fbd->ctrl_, sizeof(bo->ctrl_) - 1);
    tin_rights max_r = TIN_RIGHT_READ | TIN_RIGHT_STAT | TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER;
    if (has_blk_write_access() && fbd->write_fn_)
        max_r |= TIN_RIGHT_WRITE | TIN_RIGHT_ADMIN;
    if (req.rights_ && (req.rights_ & ~max_r) != 0)
    {
        tin_kobj__unref(&bo->base_);
        return (u64)-err_perm;
    }
    tin_rights granted = req.rights_ ? req.rights_ : max_r;
    tin_handle h = TIN_HANDLE_INVALID;
    rc = hnd__alloc(tbl, &bo->base_, granted, 0, &h);
    tin_kobj__unref(&bo->base_);
    if (rc != 0)
        return (u64)rc;
    if (uaccess__to_user(req.out_h_, &h, sizeof(h)) != 0)
    {
        hnd__close(tbl, h);
        return (u64)-err_fault;
    }
    return 0;
}
u64 sys_tin__blk_subview(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_blk_subview_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (!req.out_h_)
        return (u64)-err_fault;
    if (req.sect_cnt_ == 0 || (req.rights_ & ~TIN_RIGHT_ALL_VALID) != 0)
        return (u64)-err_inval;
    if (req.start_lba_ + req.sect_cnt_ < req.start_lba_)
        return (u64)-err_inval;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    tin_rights held = 0;
    rc = hnd__get(tbl, req.blk_, _tin_kind_blk, 0, &obj, &held, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_blk_obj *parent = (struct tin_blk_obj *)obj;
    if (req.start_lba_ + req.sect_cnt_ > parent->sect_cnt_)
    {
        tin_kobj__unref(obj);
        return (u64)-err_inval;
    }
    tin_rights max_r = held & ~TIN_RIGHT_ADMIN;
    if (req.rights_ && (req.rights_ & ~max_r) != 0)
    {
        tin_kobj__unref(obj);
        return (u64)-err_perm;
    }
    struct tin_blk_obj *sub = (struct tin_blk_obj *)malloc_kern(sizeof(*sub));
    if (!sub)
    {
        tin_kobj__unref(obj);
        return (u64)-err_nomem;
    }
    memset(sub, 0, sizeof(*sub));
    sub->base_.kind_ = _tin_kind_blk;
    sub->base_.refcount_ = 1;
    sub->base_.ops_ = &tin_blk_ops__;
    sub->drive_ = parent->drive_;
    sub->start_lba_ = parent->start_lba_ + req.start_lba_;
    sub->sect_cnt_ = req.sect_cnt_;
    sub->sect_sz_ = parent->sect_sz_;
    sub->is_part_ = true;
    sub->is_subview_ = true;
    strncpy(sub->name_, parent->name_, sizeof(sub->name_) - 1);
    strncpy(sub->ctrl_, parent->ctrl_, sizeof(sub->ctrl_) - 1);
    tin_kobj__unref(obj);
    tin_rights granted = req.rights_ ? req.rights_ : max_r;
    tin_handle out_h = TIN_HANDLE_INVALID;
    rc = hnd__alloc(tbl, &sub->base_, granted, 0, &out_h);
    tin_kobj__unref(&sub->base_);
    if (rc != 0)
        return (u64)rc;
    if (uaccess__to_user(req.out_h_, &out_h, sizeof(out_h)) != 0)
    {
        hnd__close(tbl, out_h);
        return (u64)-err_fault;
    }
    return 0;
}
u64 sys_tin__blk_info(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    tin_handle h = (tin_handle)arg1;
    void *user_out = (void *)arg2;
    if (!user_out)
        return (u64)-err_fault;
    struct tin_blk_info_data probe;
    int rc = uaccess__copy_ext(&probe, sizeof(probe), user_out, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    rc = hnd__get(tbl, h, _tin_kind_blk, TIN_RIGHT_STAT, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_blk_obj *bo = (struct tin_blk_obj *)obj;
    struct tin_blk_info_data out;
    memset(&out, 0, sizeof(out));
    out.size_ = probe.size_ < sizeof(out) ? probe.size_ : sizeof(out);
    out.total_sects_ = bo->sect_cnt_;
    out.sect_sz_ = bo->sect_sz_;
    out.drive_ = bo->drive_;
    out.is_part_ = bo->is_part_ ? 1U : 0U;
    out.is_subview_ = bo->is_subview_ ? 1U : 0U;
    strncpy(out.name_, bo->name_, sizeof(out.name_) - 1);
    strncpy(out.ctrl_, bo->ctrl_, sizeof(out.ctrl_) - 1);
    tin_kobj__unref(obj);
    usize csz = probe.size_ < sizeof(out) ? probe.size_ : sizeof(out);
    if (uaccess__to_user(user_out, &out, csz) != 0)
        return (u64)-err_fault;
    return 0;
}
static u64 handle_blk_rw(u64 arg1, bool is_write)
{
    struct tin_blk_rw_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (req.cnt_ == 0)
        return 0;
    if (req.cnt_ > 128U)
        return (u64)-err_inval;
    if (!req.buf_)
        return (u64)-err_fault;
    if (req.lba_ + (u64)req.cnt_ < req.lba_)
        return (u64)-err_inval;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    rc = hnd__get(tbl, req.blk_, _tin_kind_blk, is_write ? TIN_RIGHT_WRITE : TIN_RIGHT_READ, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_blk_obj *bo = (struct tin_blk_obj *)obj;
    if (req.lba_ + (u64)req.cnt_ > bo->sect_cnt_ || bo->sect_sz_ == 0 || bo->sect_sz_ > 4096U)
    {
        tin_kobj__unref(obj);
        return (u64)-err_inval;
    }
    usize total_bytes = (usize)req.cnt_ * (usize)bo->sect_sz_;
    u8 *kbuf = (u8 *)malloc_kern(total_bytes);
    if (!kbuf)
    {
        tin_kobj__unref(obj);
        return (u64)-err_nomem;
    }
    if (is_write)
    {
        if (uaccess__from_user(kbuf, req.buf_, total_bytes) != 0)
        {
            mfree_kern(kbuf);
            tin_kobj__unref(obj);
            return (u64)-err_fault;
        }
        rc = blk__write_sects(bo->drive_, bo->start_lba_ + req.lba_, (u8)req.cnt_, kbuf);
    }
    else
    {
        rc = blk__read_sects(bo->drive_, bo->start_lba_ + req.lba_, (u8)req.cnt_, kbuf, false);
        if (rc == 0 && uaccess__to_user(req.buf_, kbuf, total_bytes) != 0)
            rc = -err_fault;
    }
    mfree_kern(kbuf);
    tin_kobj__unref(obj);
    return (u64)rc;
}
u64 sys_tin__blk_read(u64 a1, u64 a2, u64 a3)
{
    (void)a2;
    (void)a3;
    return handle_blk_rw(a1, false);
}
u64 sys_tin__blk_write(u64 a1, u64 a2, u64 a3)
{
    (void)a2;
    (void)a3;
    return handle_blk_rw(a1, true);
}
u64 sys_tin__blk_flush(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    int rc = hnd__get(tbl, (tin_handle)arg1, _tin_kind_blk, TIN_RIGHT_WRITE, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_blk_obj *bo = (struct tin_blk_obj *)obj;
    blk__flush(bo->drive_);
    tin_kobj__unref(obj);
    return 0;
}
u64 sys_tin__blk_rescan(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (!has_blk_write_access())
        return (u64)-err_acces;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    int rc = hnd__get(tbl, (tin_handle)arg1, _tin_kind_blk, TIN_RIGHT_ADMIN, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_blk_obj *bo = (struct tin_blk_obj *)obj;
    rc = bo->is_subview_ ? -err_inval : blk__rescan(bo->drive_);
    tin_kobj__unref(obj);
    return (u64)rc;
}

// end
