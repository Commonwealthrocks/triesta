// tin_handle.c
// last updated: 13/12/2026
#include "tin/tin_handle.h"
#ifdef TIN_HOST_TEST
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#define err_inval EINVAL
#define err_nomem ENOMEM
#define err_badf EBADF
#define err_perm EPERM
#define err_mfile EMFILE
typedef u64 hnd_irq_t;
static inline void *hnd_alloc_mem(usize sz)
{
    return malloc((size_t)sz);
}
static inline void hnd_free_mem(void *p)
{
    free(p);
}
static inline void hnd_lock(hnd_spinlock_t *l, hnd_irq_t *out_f)
{
    (void)l;
    *out_f = 0;
}
static inline void hnd_unlock(hnd_spinlock_t *l, hnd_irq_t f)
{
    (void)l;
    (void)f;
}
#else
#include "posix/errno.h"
#include "mm/heap.h"
#include "dlib/string.h"
typedef irq_flags_t hnd_irq_t;
static inline void *hnd_alloc_mem(usize sz)
{
    return malloc_kern(sz);
}
static inline void hnd_free_mem(void *p)
{
    mfree_kern(p);
}
static inline void hnd_lock(hnd_spinlock_t *l, hnd_irq_t *out_f)
{
    spin_lock_irqsave(l, out_f);
}
static inline void hnd_unlock(hnd_spinlock_t *l, hnd_irq_t f)
{
    spin_unlock_irqrestore(l, f);
}
#endif
static u16 hnd__next_gen__(struct hnd_table *tbl)
{
    u16 g = tbl->next_gen_++;
    if (g == 0)
        g = tbl->next_gen_++;
    if (tbl->next_gen_ == 0)
        tbl->next_gen_ = 1;
    return g;
}
// locked tbl->lock__ ->
static int hnd__grp_slot__(struct hnd_table *tbl, tin_handle h, u32 want_kind, tin_rights need_rights, struct hnd_slot **out_slot)
{
    if (!tbl || !tbl->slots_ || h == TIN_HANDLE_INVALID)
        return -err_badf;
    u32 idx = hnd__idx(h);
    u16 gen = hnd__gen(h);
    if (gen == 0 || idx >= tbl->cap_)
        return -err_badf;
    struct hnd_slot *s = &tbl->slots_[idx];
    if (!s->obj_ || s->gen_ == 0 || s->gen_ != gen)
        return -err_badf;
    if (want_kind != _tin_kind_none && (u32)s->kind_ != want_kind)
        return -err_badf;
    if ((s->rights_ & need_rights) != need_rights)
        return -err_perm;
    *out_slot = s;
    return 0;
}
// locked tbl->lock__ ->
static int hnd__grow__(struct hnd_table *tbl)
{
    if (tbl->cap_ >= TIN_HND_MAX_CAP)
        return -err_mfile;
    u32 new_cap = tbl->cap_ * 2U;
    if (new_cap > TIN_HND_MAX_CAP)
        new_cap = TIN_HND_MAX_CAP;
    usize new_bytes = (usize)new_cap * sizeof(struct hnd_slot);
    struct hnd_slot *new_slots = (struct hnd_slot *)hnd_alloc_mem(new_bytes);
    if (!new_slots)
        return -err_nomem;
    memset(new_slots, 0, new_bytes);
    if (tbl->slots_ && tbl->cap_ > 0)
    {
        memcpy(new_slots, tbl->slots_, (usize)tbl->cap_ * sizeof(struct hnd_slot));
        hnd_free_mem(tbl->slots_);
    }
    tbl->slots_ = new_slots;
    tbl->cap_ = new_cap;
    return 0;
}
// locked tbl->lock__ ->
static int hnd__insert__(struct hnd_table *tbl, struct tin_kobj *obj, tin_rights rights, u32 flags, tin_handle *out_h)
{
    if (tbl->active_count_ >= TIN_HND_MAX_CAP)
        return -err_mfile;
    u32 found = tbl->cap_;
    for (u32 step = 0; step < tbl->cap_; step++)
    {
        u32 idx = (tbl->next_hint_ + step) % tbl->cap_;
        if (!tbl->slots_[idx].obj_)
        {
            found = idx;
            break;
        }
    }
    if (found == tbl->cap_)
    {
        u32 old_cap = tbl->cap_;
        int grc = hnd__grow__(tbl);
        if (grc != 0)
            return grc;
        found = old_cap;
    }
    u16 gen = hnd__next_gen__(tbl);
    struct hnd_slot *s = &tbl->slots_[found];
    s->gen_ = gen;
    s->kind_ = (u16)obj->kind_;
    s->rights_ = rights;
    s->flags_ = flags;
    s->obj_ = obj;
    tin_kobj__ref(obj);
    tbl->active_count_++;
    tbl->next_hint_ = (found + 1U) % tbl->cap_;
    *out_h = hnd__pack(found, gen);
    return 0;
}
struct hnd_table *hnd__table_create(void)
{
    struct hnd_table *tbl = (struct hnd_table *)hnd_alloc_mem(sizeof(struct hnd_table));
    if (!tbl)
        return 0;
    memset(tbl, 0, sizeof(*tbl));
    usize slot_bytes = (usize)TIN_HND_INIT_CAP * sizeof(struct hnd_slot);
    tbl->slots_ = (struct hnd_slot *)hnd_alloc_mem(slot_bytes);
    if (!tbl->slots_)
    {
        hnd_free_mem(tbl);
        return 0;
    }
    memset(tbl->slots_, 0, slot_bytes);
    tbl->lock__ = HND_SPINLOCK_INIT;
    tbl->cap_ = TIN_HND_INIT_CAP;
    tbl->next_gen_ = 1;
    return tbl;
}
void hnd__table_destroy(struct hnd_table *tbl)
{
    if (!tbl)
        return;
    if (tbl->slots_)
    {
        for (u32 i = 0; i < tbl->cap_; i++)
        {
            if (tbl->slots_[i].obj_)
            {
                struct tin_kobj *obj = tbl->slots_[i].obj_;
                tbl->slots_[i].obj_ = 0;
                tbl->slots_[i].gen_ = 0;
                tin_kobj__unref(obj);
            }
        }
        hnd_free_mem(tbl->slots_);
        tbl->slots_ = 0;
    }
    hnd_free_mem(tbl);
}
struct hnd_table *hnd__table_clone(struct hnd_table *src)
{
    if (!src)
        return 0;
    hnd_irq_t f;
    hnd_lock(&src->lock__, &f);
    u32 cap = src->cap_;
    struct hnd_table *dst = (struct hnd_table *)hnd_alloc_mem(sizeof(struct hnd_table));
    if (!dst)
    {
        hnd_unlock(&src->lock__, f);
        return 0;
    }
    memset(dst, 0, sizeof(*dst));
    usize slot_bytes = (usize)cap * sizeof(struct hnd_slot);
    dst->slots_ = (struct hnd_slot *)hnd_alloc_mem(slot_bytes);
    if (!dst->slots_)
    {
        hnd_unlock(&src->lock__, f);
        hnd_free_mem(dst);
        return 0;
    }
    memcpy(dst->slots_, src->slots_, slot_bytes);
    dst->lock__ = HND_SPINLOCK_INIT;
    dst->cap_ = cap;
    dst->active_count_ = src->active_count_;
    dst->next_hint_ = src->next_hint_;
    dst->next_gen_ = src->next_gen_;
    for (u32 i = 0; i < cap; i++)
    {
        if (dst->slots_[i].obj_)
            tin_kobj__ref(dst->slots_[i].obj_);
    }
    hnd_unlock(&src->lock__, f);
    return dst;
}
int hnd__alloc(struct hnd_table *tbl, struct tin_kobj *obj, tin_rights rights, u32 flags, tin_handle *out_h)
{
    if (!tbl || !obj || !out_h)
        return -err_inval;
    if ((rights & ~TIN_RIGHT_ALL_VALID) != 0)
        return -err_inval;
    hnd_irq_t f;
    hnd_lock(&tbl->lock__, &f);
    int res = hnd__insert__(tbl, obj, rights, flags, out_h);
    hnd_unlock(&tbl->lock__, f);
    return res;
}
int hnd__get(struct hnd_table *tbl, tin_handle h, u32 want_kind, tin_rights need_rights, struct tin_kobj **out_obj, tin_rights *out_rights, u32 *out_flags)
{
    if (!tbl || !out_obj)
        return -err_inval;
    *out_obj = 0;
    hnd_irq_t f;
    hnd_lock(&tbl->lock__, &f);
    struct hnd_slot *s = 0;
    int rc = hnd__grp_slot__(tbl, h, want_kind, need_rights, &s);
    if (rc == 0)
    {
        tin_kobj__ref(s->obj_);
        *out_obj = s->obj_;
        if (out_rights)
            *out_rights = s->rights_;
        if (out_flags)
            *out_flags = s->flags_;
    }
    hnd_unlock(&tbl->lock__, f);
    return rc;
}
int hnd__dup(struct hnd_table *tbl, tin_handle h, tin_rights new_rights, tin_handle *out_h)
{
    if (!tbl || !out_h)
        return -err_inval;
    *out_h = TIN_HANDLE_INVALID;
    if ((new_rights & ~TIN_RIGHT_ALL_VALID) != 0)
        return -err_inval;
    hnd_irq_t f;
    hnd_lock(&tbl->lock__, &f);
    struct hnd_slot *s = 0;
    int rc = hnd__grp_slot__(tbl, h, _tin_kind_none, TIN_RIGHT_DUP, &s);
    if (rc != 0)
    {
        hnd_unlock(&tbl->lock__, f);
        return rc;
    }
    if ((new_rights & s->rights_) != new_rights)
    {
        hnd_unlock(&tbl->lock__, f);
        return -err_perm;
    }
    struct tin_kobj *obj = s->obj_;
    u32 flags = s->flags_;
    rc = hnd__insert__(tbl, obj, new_rights, flags, out_h);
    hnd_unlock(&tbl->lock__, f);
    return rc;
}
int hnd__close(struct hnd_table *tbl, tin_handle h)
{
    if (!tbl)
        return -err_badf;
    hnd_irq_t f;
    hnd_lock(&tbl->lock__, &f);
    struct hnd_slot *s = 0;
    int rc = hnd__grp_slot__(tbl, h, _tin_kind_none, 0, &s);
    if (rc != 0)
    {
        hnd_unlock(&tbl->lock__, f);
        return rc;
    }
    struct tin_kobj *obj = s->obj_;
    s->obj_ = 0;
    s->gen_ = 0;
    s->kind_ = 0;
    s->rights_ = 0;
    s->flags_ = 0;
    if (tbl->active_count_ > 0)
        tbl->active_count_--;
    hnd_unlock(&tbl->lock__, f);
    tin_kobj__unref(obj);
    return 0;
}
int hnd__info(struct hnd_table *tbl, tin_handle h, struct tin_handle_desc *out_desc)
{
    if (!tbl || !out_desc)
        return -err_inval;
    hnd_irq_t f;
    hnd_lock(&tbl->lock__, &f);
    struct hnd_slot *s = 0;
    int rc = hnd__grp_slot__(tbl, h, _tin_kind_none, 0, &s);
    if (rc == 0)
    {
        out_desc->size_ = sizeof(*out_desc);
        out_desc->kind_ = (u32)s->kind_;
        out_desc->rights_ = s->rights_;
        out_desc->flags_ = s->flags_;
        out_desc->refs_ = (u32)__atomic_load_n(&s->obj_->refcount_, __ATOMIC_RELAXED);
    }
    hnd_unlock(&tbl->lock__, f);
    return rc;
}

// end