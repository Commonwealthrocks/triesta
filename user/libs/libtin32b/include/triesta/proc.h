// proc.h
// last updated: 24/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
#define TIN_PROFILE_STDIO (1U << 0)
#define TIN_PROFILE_RPATH (1U << 1)
#define TIN_PROFILE_WPATH (1U << 2)
#define TIN_PROFILE_CPATH (1U << 3)
#define TIN_PROFILE_INET (1U << 4)
#define TIN_PROFILE_UNIX (1U << 5)
#define TIN_PROFILE_PROC (1U << 6)
#define TIN_PROFILE_CONFIG (1U << 7)
#define TIN_SPAWN_SETCRED (1U << 0)
#define TIN_SPAWN_NEW_PGROUP (1U << 1)
#define TIN_SPAWN_SETROOT (1U << 2)
#define TIN_SPAWN_SETCWD (1U << 3)
#define TIN_SIG_GROUP (1U << 0)
#define TIN_SIG_HUP 1U
#define TIN_SIG_INT 2U
#define TIN_SIG_KILL 9U
#define TIN_SIG_USR1 10U
#define TIN_SIG_USR2 12U
#define TIN_SIG_TERM 15U
#define TIN_SIG_CONT 18U
    typedef struct tin_spawn_inherit
    {
        tin_handle src_;
        u32 dst_slot_;
        tin_rights rights_;
    } tin_spawn_inherit;
    typedef struct tin_spawn_opts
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
        const tin_spawn_inherit *inherit_;
        u32 inherit_count_;
        u32 uid_;
        u32 gid_;
        const char *root_dir_;
        usize root_dir_len_;
        const char *cwd_;
        usize cwd_len_;
    } tin_spawn_opts;
    typedef struct tin_startinfo
    {
        usize size_;
        u32 argc_;
        u32 env_count_;
        const char *argv_blob_;
        usize argv_blob_len_;
        const char *env_blob_;
        usize env_blob_len_;
        tin_handle slots_[TIN_SLOT_MAX];
    } tin_startinfo;
    typedef struct tin_proc_info
    {
        i32 pid_;
        i32 ppid_;
        u32 uid_;
        u32 state_;
        char name_[64];
    } tin_proc_info;
    const tin_startinfo *tin_startinfo_get(void);
    tin_status tin_proc_spawn(tin_handle exe_h, const tin_spawn_opts *opts, tin_handle *out_proc);
    void tin_proc_exit(i32 code) __attribute__((noreturn));
    tin_status tin_proc_exit_code(tin_handle proc_h, i32 *out_code);
    tin_status tin_proc_kill(tin_handle proc_h);
    tin_status tin_proc_signal(tin_handle proc_h, u32 signum, u32 flags);
    tin_status tin_proc_self(tin_handle *out_proc);
    tin_status tin_proc_list(tin_proc_info *out_buf, usize max_count, usize *out_n);
    tin_status tin_thread_create(void (*fn)(void *), void *arg, tin_handle *out_h);
#ifdef __cplusplus
}
#endif

// end