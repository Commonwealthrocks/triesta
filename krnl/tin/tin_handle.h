// tin_handle.h
// last updated: 21/11/2026
#pragma once
#ifdef TIN_HOST_TEST
#include <stdbool.h>
#include <stdint.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t i8;
typedef int16_t i16;
typedef int32_t i32;
typedef int64_t i64;
typedef uint64_t usize;
typedef int64_t isize;
typedef int hnd_spinlock_t;
#define HND_SPINLOCK_INIT 0
#else
#include "types.h"
#include "core/lock.h"
typedef smp_spinlock_t hnd_spinlock_t;
#define HND_SPINLOCK_INIT SMP_SPINLOCK_INIT
#endif
typedef u32 tin_handle;
typedef u32 tin_rights;
#define TIN_HANDLE_INVALID 0U
#define TIN_HND_INIT_CAP 64U
#define TIN_HND_MAX_CAP 1024U
enum tin_obj_kind
{
    _tin_kind_none = 0,
    _tin_kind_file = 1,
    _tin_kind_dir = 2,
    _tin_kind_sock = 3,
    _tin_kind_proc = 4,
    _tin_kind_thread = 5,
    _tin_kind_chan = 6,
    _tin_kind_shm = 7,
    _tin_kind_event = 8,
    _tin_kind_timer = 9,
    _tin_kind_blk = 10,
    _tin_kind_con = 11
};
#define TIN_RIGHT_READ (1U << 0)
#define TIN_RIGHT_WRITE (1U << 1)
#define TIN_RIGHT_SEEK (1U << 2)
#define TIN_RIGHT_STAT (1U << 3)
#define TIN_RIGHT_EXEC (1U << 4)
#define TIN_RIGHT_MAP_R (1U << 5)
#define TIN_RIGHT_MAP_W (1U << 6)
#define TIN_RIGHT_MAP_X (1U << 7)
#define TIN_RIGHT_LOOKUP (1U << 8)
#define TIN_RIGHT_CREATE (1U << 9)
#define TIN_RIGHT_UNLINK (1U << 10)
#define TIN_RIGHT_ADMIN (1U << 11)
#define TIN_RIGHT_CROSS_MOUNT (1U << 12)
#define TIN_RIGHT_DUP (1U << 13)
#define TIN_RIGHT_TRANSFER (1U << 14)
#define TIN_RIGHT_WAIT (1U << 15)
#define TIN_RIGHT_KILL (1U << 16)
#define TIN_RIGHT_SIGNAL (1U << 17)
#define TIN_RIGHT_ALL_VALID ((1U << 18) - 1U)
struct tin_kobj;
struct tin_kobj_ops
{
    void (*destroy_)(struct tin_kobj *obj);
    bool (*is_ready_)(struct tin_kobj *obj, u64 *out_next_tick);
};
struct tin_kobj
{
    u32 kind_;
    i32 refcount_;
    const struct tin_kobj_ops *ops_;
};
struct hnd_slot
{
    u16 gen_;
    u16 kind_;
    u32 rights_;
    u32 flags_;
    struct tin_kobj *obj_;
};
struct hnd_table
{
    hnd_spinlock_t lock__;
    u32 cap_;
    u32 active_count_;
    u32 next_hint_;
    u16 next_gen_;
    struct hnd_slot *slots_;
};
struct tin_handle_desc
{
    usize size_;
    u32 kind_;
    tin_rights rights_;
    u32 flags_;
    u32 refs_;
    i32 obj_id_;
};
static inline u32 hnd__idx(tin_handle h)
{
    return (u32)(h & 0xFFFFU);
}
static inline u16 hnd__gen(tin_handle h)
{
    return (u16)((h >> 16) & 0xFFFFU);
}
static inline tin_handle hnd__pack(u32 idx, u16 gen)
{
    return ((u32)gen << 16) | (idx & 0xFFFFU);
}
static inline void tin_kobj__ref(struct tin_kobj *obj)
{
    if (obj)
        __atomic_add_fetch(&obj->refcount_, 1, __ATOMIC_RELAXED);
}
static inline void tin_kobj__unref(struct tin_kobj *obj)
{
    if (!obj)
        return;
    if (__atomic_sub_fetch(&obj->refcount_, 1, __ATOMIC_ACQ_REL) <= 0)
    {
        if (obj->ops_ && obj->ops_->destroy_)
            obj->ops_->destroy_(obj);
    }
}
struct hnd_table *hnd__table_create(void);
void hnd__table_destroy(struct hnd_table *tbl);
struct hnd_table *hnd__table_clone(struct hnd_table *src);
int hnd__alloc(struct hnd_table *tbl, struct tin_kobj *obj, tin_rights rights, u32 flags, tin_handle *out_h);
int hnd__get(struct hnd_table *tbl, tin_handle h, u32 want_kind, tin_rights need_rights, struct tin_kobj **out_obj, tin_rights *out_rights, u32 *out_flags);
int hnd__dup(struct hnd_table *tbl, tin_handle h, tin_rights new_rights, tin_handle *out_h);
int hnd__close(struct hnd_table *tbl, tin_handle h);
int hnd__info(struct hnd_table *tbl, tin_handle h, struct tin_handle_desc *out_desc);

// end