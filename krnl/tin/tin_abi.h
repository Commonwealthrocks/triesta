// tin_abi.h
// last updated: 26/12/2026
#pragma once
#include "types.h"
#include "tin/tin_handle.h"
#define TIN_ABI_NAME_MAX 64
#define TIN_ABI_PATH_MAX 256
#define TIN_ABI_MAX_MSG 65536U
#define TIN_ABI_MAX_MSG_HND 16U
#define TIN_ABI_MAX_QUEUE 64U
#define TIN_ABI_MAX_WAIT 256U
#define TIN_ABI_MAX_SLOTS 32U
#define TIN_ABI_MAX_BLOB (256U * 1024U)
#define TIN_ABI_MAX_ARGC 4096U
#define TIN_ABI_FLAG_NONBLOCK (1U << 0)
#define TIN_ABI_OPEN_READ (1U << 0)
#define TIN_ABI_OPEN_WRITE (1U << 1)
#define TIN_ABI_OPEN_CREAT (1U << 2)
#define TIN_ABI_OPEN_EXCL (1U << 3)
#define TIN_ABI_OPEN_TRUNC (1U << 4)
#define TIN_ABI_OPEN_APPEND (1U << 5)
#define TIN_ABI_OPEN_NOFOLLOW (1U << 6)
#define TIN_ABI_OPEN_STAT_ONLY (1U << 7)
#define TIN_ABI_OPEN_DIR (1U << 8)
#define TIN_ABI_OPEN_ALL ((1U << 9) - 1U)
#define TIN_ABI_EVENT_AUTO (1U << 0)
#define TIN_ABI_WAIT_FOREVER (~0ULL)
#define TIN_ABI_CON_CANON (1U << 0)
#define TIN_ABI_CON_ECHO (1U << 1)
#define TIN_ABI_CON_SIG (1U << 2)
#define TIN_ABI_CON_OPOST (1U << 3)
#define TIN_ABI_CON_ALL ((1U << 4) - 1U)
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
struct tin_fs_stat_data
{
    usize size_;
    u64 st_size_;
    u32 mode_;
    u32 uid_;
    u32 gid_;
    u32 mtime_;
    u32 dev_;
    u32 ino_;
    u32 is_dir_;
    u32 is_symlink_;
};
struct tin_fs_statvfs_data
{
    usize size_;
    u64 bsize_;
    u64 blocks_;
    u64 bfree_;
    u64 inodes_;
    u64 ifree_;
    u64 bavail_;
    u64 flags_;
    u64 fsid_;
};
struct tin_fs_dirent_data
{
    char name_[TIN_ABI_NAME_MAX];
    u32 size_;
    u32 is_dir_;
};
struct tin_fs_readdir_req
{
    usize size_;
    tin_handle dir_;
    struct tin_fs_dirent_data *entries_;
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
struct tin_con_mode_data
{
    usize size_;
    u32 flags_;
};
struct tin_con_size_data
{
    usize size_;
    u16 rows_;
    u16 cols_;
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
struct tin_spawn_inherit_data
{
    tin_handle src_;
    u32 dst_slot_;
    tin_rights rights_;
};
#define TIN_ABI_SPAWN_SETCRED (1U << 0)
#define TIN_ABI_SPAWN_NEW_PGROUP (1U << 1)
#define TIN_ABI_SPAWN_SETROOT (1U << 2)
#define TIN_ABI_SPAWN_SETCWD (1U << 3)
#define TIN_ABI_SPAWN_ALL ((1U << 4) - 1U)
#define TIN_ABI_SIG_GROUP (1U << 0)
#define TIN_ABI_SIG_ALL (1U << 0)
struct tin_spawn_opts_data
{
    usize size_;
    u32 flags_;
    u32 profile_;
    u32 argc_;
    u32 env_count_;
    const char *argv_blob_;
    usize argv_blob_len_;
    const char *env_blob_;
    usize env_blob_len_;
    const struct tin_spawn_inherit_data *inherit_;
    u32 inherit_count_;
    u32 uid_;
    u32 gid_;
    const char *root_dir_;
    usize root_dir_len_;
    const char *cwd_;
    usize cwd_len_;
};
struct tin_startinfo_data
{
    usize size_;
    u32 argc_;
    u32 env_count_;
    const char *argv_blob_;
    usize argv_blob_len_;
    const char *env_blob_;
    usize env_blob_len_;
    tin_handle slots_[TIN_ABI_MAX_SLOTS];
};
struct tin_proc_info_data
{
    i32 pid_;
    i32 ppid_;
    u32 uid_;
    u32 state_;
    char name_[TIN_ABI_NAME_MAX];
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
struct tin_blk_info_data
{
    usize size_;
    u64 total_sects_;
    u32 sect_sz_;
    i32 drive_;
    u32 is_part_;
    u32 is_subview_;
    char name_[16];
    char ctrl_[16];
};
struct tin_blk_enum_req
{
    usize size_;
    struct tin_blk_info_data *entries_;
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
struct tin_net_addr_data
{
    usize size_;
    u32 ip_;
    u16 port_;
    u16 pad_;
};
struct tin_net_listen_req
{
    usize size_;
    const struct tin_net_addr_data *addr_;
    u32 flags_;
    tin_handle *out_h_;
};
struct tin_net_accept_req
{
    usize size_;
    tin_handle listen_h_;
    struct tin_net_addr_data *out_peer_;
    u32 flags_;
    tin_handle *out_h_;
};
struct tin_net_connect_req
{
    usize size_;
    const struct tin_net_addr_data *addr_;
    u32 flags_;
    tin_handle *out_h_;
};
struct tin_net_udp_open_req
{
    usize size_;
    const struct tin_net_addr_data *bind_addr_;
    u32 flags_;
    tin_handle *out_h_;
};
struct tin_net_dgram_req
{
    usize size_;
    tin_handle sock_;
    struct tin_net_addr_data addr_;
    void *buf_;
    usize len_;
    usize *out_n_;
    u32 flags_;
};
#define TIN_ABI_PROT_NONE 0U
#define TIN_ABI_PROT_READ (1U << 0)
#define TIN_ABI_PROT_WRITE (1U << 1)
#define TIN_ABI_PROT_EXEC (1U << 2)
#define TIN_ABI_PROT_ALL ((1U << 3) - 1U)
#define TIN_ABI_MEM_PRIVATE (1U << 0)
#define TIN_ABI_MEM_SHARED (1U << 1)
#define TIN_ABI_MEM_ALL ((1U << 2) - 1U)
#define TIN_ABI_SYSINFO_MAGIC 0x54494E5F53595331ULL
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
struct tin_sysinfo_data
{
    u64 magic_;
    u32 version_;
    u32 page_size_;
    u32 cpu_count_;
    u32 tick_hz_;
    u64 tsc_khz_;
    u64 boot_tsc_;
    u64 boot_mono_ns_;
    i64 realtime_epoch_ns_;
    u8 boot_id_[16];
};

// end
