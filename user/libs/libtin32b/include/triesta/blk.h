// blk.h
// last updated: 20/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
    typedef struct tin_blk_info_ent
    {
        usize size_;
        u64 total_sects_;
        u32 sect_sz_;
        i32 drive_;
        u32 is_part_;
        u32 is_subview_;
        char name_[16];
        char ctrl_[16];
    } tin_blk_info_ent;
    tin_status tin_blk_enum(tin_blk_info_ent *out_entries, usize cap, usize *out_n);
    tin_status tin_blk_open(const char *name, usize name_len, tin_rights rights, tin_handle *out_h);
    tin_status tin_blk_subview(tin_handle blk, u64 start_lba, u64 sect_cnt, tin_rights rights, tin_handle *out_h);
    tin_status tin_blk_info(tin_handle blk, tin_blk_info_ent *out_info);
    tin_status tin_blk_read(tin_handle blk, u64 lba, u32 cnt, void *buf);
    tin_status tin_blk_write(tin_handle blk, u64 lba, u32 cnt, const void *buf);
    tin_status tin_blk_flush(tin_handle blk);
    tin_status tin_blk_rescan(tin_handle blk);
#ifdef __cplusplus
}
#endif

// end