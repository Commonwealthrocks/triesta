// tin_abi_req.h
// last updated: 20/11/2026
#pragma once
#include <triesta/types.h>
#define TIN_ABI_MAX_BLOB (256U * 1024U)
struct tin_io_req
{
    usize size_;
    tin_handle h_;
    u64 off_;
    void *buf_;
    usize len_;
    usize *out_n_;
};
struct tin_fs_open_req
{
    usize size_;
    tin_handle dir_;
    const char *path_;
    usize path_len_;
    u32 flags_;
    tin_rights rights_;
    u32 mode_;
    tin_handle *out_h_;
};
struct tin_fs_readdir_req
{
    usize size_;
    tin_handle dir_;
    void *entries_;
    usize cap_;
    u64 *cookie_;
    usize *out_n_;
};
struct tin_fs_path_req
{
    usize size_;
    tin_handle dir_;
    const char *path_;
    usize path_len_;
    u32 mode_;
    u32 flags_;
};
struct tin_fs_two_path_req
{
    usize size_;
    tin_handle old_dir_;
    const char *old_path_;
    usize old_len_;
    tin_handle new_dir_;
    const char *new_path_;
    usize new_len_;
    u32 flags_;
};
struct tin_fs_readlink_req
{
    usize size_;
    tin_handle dir_;
    const char *path_;
    usize path_len_;
    char *out_buf_;
    usize cap_;
    usize *out_len_;
};
struct tin_fs_meta_req
{
    usize size_;
    tin_handle dir_;
    const char *path_;
    usize path_len_;
    u32 mode_;
    u32 uid_;
    u32 gid_;
    u32 flags_;
};
struct tin_mount_req
{
    usize size_;
    const char *dev_;
    usize dev_len_;
    const char *target_;
    usize target_len_;
    const char *fstype_;
    usize fstype_len_;
    u32 flags_;
};
struct tin_wait_req
{
    usize size_;
    const tin_handle *hs_;
    usize count_;
    u64 timeout_ns_;
    usize *out_idx_;
};
struct tin_timer_set_req
{
    usize size_;
    tin_handle h_;
    u64 delay_ns_;
    u32 is_periodic_;
};
struct tin_chan_msg_req
{
    usize size_;
    tin_handle h_;
    void *msg_;
    usize msg_cap_;
    usize *out_msg_len_;
    tin_handle *hs_;
    usize nh_cap_;
    usize *out_nh_;
    u32 flags_;
};
struct tin_thread_req
{
    usize size_;
    void (*fn_)(void *);
    void *arg_;
    u64 stack_top_;
    u64 tls_base_;
    tin_handle *out_h_;
};
struct tin_blk_enum_req
{
    usize size_;
    void *entries_;
    usize cap_;
    usize *out_n_;
};
struct tin_blk_open_req
{
    usize size_;
    const char *name_;
    usize name_len_;
    tin_rights rights_;
    tin_handle *out_h_;
};
struct tin_blk_subview_req
{
    usize size_;
    tin_handle blk_;
    u64 start_lba_;
    u64 sect_cnt_;
    tin_rights rights_;
    tin_handle *out_h_;
};
struct tin_blk_rw_req
{
    usize size_;
    tin_handle blk_;
    u64 lba_;
    u32 cnt_;
    void *buf_;
};
struct tin_net_listen_req
{
    usize size_;
    const void *addr_;
    u32 flags_;
    tin_handle *out_h_;
};
struct tin_net_accept_req
{
    usize size_;
    tin_handle listen_h_;
    void *out_peer_;
    u32 flags_;
    tin_handle *out_h_;
};
struct tin_net_connect_req
{
    usize size_;
    const void *addr_;
    u32 flags_;
    tin_handle *out_h_;
};
struct tin_net_udp_open_req
{
    usize size_;
    const void *bind_addr_;
    u32 flags_;
    tin_handle *out_h_;
};
struct tin_net_dgram_req
{
    usize size_;
    tin_handle sock_;
    usize addr_size_;
    u32 ip_;
    u16 port_;
    u16 pad_;
    void *buf_;
    usize len_;
    usize *out_n_;
    u32 flags_;
};
struct tin_mem_map_req
{
    usize size_;
    u64 len_;
    u32 prot_;
    u32 flags_;
    tin_handle shm_h_;
    u64 off_;
    void **out_addr_;
};

// end