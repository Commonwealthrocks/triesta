// tin_blk.c
// last updated: 20/11/2026
#include <triesta/blk.h>
#include <triesta/raw.h>
#include "tin_abi_req.h"
tin_status tin_blk_enum(tin_blk_info_ent *out_entries, usize cap, usize *out_n)
{
    if ((cap > 0 && !out_entries) || !out_n)
        return -err_fault;
    struct tin_blk_enum_req req;
    req.size_ = sizeof(req);
    req.entries_ = out_entries;
    req.cap_ = cap;
    req.out_n_ = out_n;
    return (tin_status)tin_raw_call1(SYS_TIN_BLK_ENUM, (i64)&req);
}
tin_status tin_blk_open(const char *name, usize name_len, tin_rights rights, tin_handle *out_h)
{
    if (!name || !out_h)
        return -err_fault;
    *out_h = TIN_HANDLE_INVALID;
    struct tin_blk_open_req req;
    req.size_ = sizeof(req);
    req.name_ = name;
    req.name_len_ = name_len;
    req.rights_ = rights;
    req.out_h_ = out_h;
    return (tin_status)tin_raw_call1(SYS_TIN_BLK_OPEN, (i64)&req);
}
tin_status tin_blk_subview(tin_handle blk, u64 start_lba, u64 sect_cnt, tin_rights rights, tin_handle *out_h)
{
    if (!out_h)
        return -err_fault;
    *out_h = TIN_HANDLE_INVALID;
    struct tin_blk_subview_req req;
    req.size_ = sizeof(req);
    req.blk_ = blk;
    req.start_lba_ = start_lba;
    req.sect_cnt_ = sect_cnt;
    req.rights_ = rights;
    req.out_h_ = out_h;
    return (tin_status)tin_raw_call1(SYS_TIN_BLK_SUBVIEW, (i64)&req);
}
tin_status tin_blk_info(tin_handle blk, tin_blk_info_ent *out_info)
{
    if (!out_info)
        return -err_fault;
    out_info->size_ = sizeof(*out_info);
    return (tin_status)tin_raw_call2(SYS_TIN_BLK_INFO, (i64)blk, (i64)out_info);
}
tin_status tin_blk_read(tin_handle blk, u64 lba, u32 cnt, void *buf)
{
    if (cnt > 0 && !buf)
        return -err_fault;
    struct tin_blk_rw_req req;
    req.size_ = sizeof(req);
    req.blk_ = blk;
    req.lba_ = lba;
    req.cnt_ = cnt;
    req.buf_ = buf;
    return (tin_status)tin_raw_call1(SYS_TIN_BLK_READ, (i64)&req);
}
tin_status tin_blk_write(tin_handle blk, u64 lba, u32 cnt, const void *buf)
{
    if (cnt > 0 && !buf)
        return -err_fault;
    struct tin_blk_rw_req req;
    req.size_ = sizeof(req);
    req.blk_ = blk;
    req.lba_ = lba;
    req.cnt_ = cnt;
    req.buf_ = (void *)buf;
    return (tin_status)tin_raw_call1(SYS_TIN_BLK_WRITE, (i64)&req);
}
tin_status tin_blk_flush(tin_handle blk)
{
    return (tin_status)tin_raw_call1(SYS_TIN_BLK_FLUSH, (i64)blk);
}
tin_status tin_blk_rescan(tin_handle blk)
{
    return (tin_status)tin_raw_call1(SYS_TIN_BLK_RESCAN, (i64)blk);
}

// end