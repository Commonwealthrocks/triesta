// sandbox.h
// last updated: 26/12/2026
#pragma once
#include "types.h"
#include "core/task.h"
#define PLEDGE_STDIO (1U << 0)
#define PLEDGE_RPATH (1U << 1)
#define PLEDGE_WPATH (1U << 2)
#define PLEDGE_CPATH (1U << 3)
#define PLEDGE_INET (1U << 4)
#define PLEDGE_UNIX (1U << 5)
#define PLEDGE_PROC (1U << 6)
#define PLEDGE_CONFIG (1U << 7)
#define PLEDGE_EXEC (1U << 8)
#define PLEDGE_FATTR (1U << 9)
#define PLEDGE_TTY (1U << 10)
#define PLEDGE_ID (1U << 11)
#define PLEDGE_ERROR (1U << 12)
#define UNVEIL_READ (1U << 0)
#define UNVEIL_WRITE (1U << 1)
#define UNVEIL_EXEC (1U << 2)
#define UNVEIL_CREATE (1U << 3)
#define MAX_UNVEIL_PATHS 128
struct unveil_entry
{
    char path_[256];
    u32 perms_;
};
void sandbox__free_unveil_paths(char **paths, int count);
char **sandbox__clone_unveil_paths(char *const *src, int count);
u32 sandbox__expand_legacy_mask(u32 mask);
int sandbox__parse_pledge_tokens(const char *promises, bool is_ini_mode, u32 *out_flags);
u64 sys_pledge_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_unveil_handler(u64 arg1, u64 arg2, u64 arg3);
bool is_pledge_ok(struct task *task, u64 sys_num);
bool is_open_pledge_ok(struct task *task, int flags);
bool is_ioctl_pledge_ok(struct task *task, u64 req);
bool is_unveil_ok(struct task *task, const char *path, u32 req_perms);
bool is_unveil_safe_ok(struct task *task, const char *safe_path, u32 req_perms);
bool is_unveil_canon_ok(struct task *task, const char *path, bool is_follow_last, u32 req_perms, int *out_err);

// end