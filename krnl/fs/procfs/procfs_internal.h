// procfs_internal.h
// last updated: 27/12/2026
#pragma once
#include "fs/procfs.h"
#include "core/task.h"
struct proc_buf
{
    char *data_;
    u32 len_;
    u32 cap_;
};
struct proc_task_snap
{
    bool is_found_;
    int pid_;
    int ppid_;
    int pgid_;
    int sid_;
    int state_;
    bool is_stopped_;
    int assigned_cpu_;
    u32 uid_;
    u32 gid_;
    u32 euid_;
    u32 suid_;
    u64 cr3_;
    u64 kern_stack_;
    u64 heap_end_;
    bool is_ring3_;
    char cmdline_[1024];
    char exe_path_[256];
    char username_[32];
    char cwd_[256];
};
void proc__itoa(u64 num, char *out_str, int base);
int proc__buf_ensure(struct proc_buf *pb, u32 extra);
void proc__buf_append(struct proc_buf *pb, const char *s);
void proc__buf_append_num(struct proc_buf *pb, u64 num, int base);
char proc__state_char(int state, bool is_stopped);
void proc__snap_task(int pid, struct proc_task_snap *out_snap);
char *proc__gen_meminfo(u32 *out_len);
char *proc__gen_cpuinfo(u32 *out_len);
char *proc__gen_current(u32 *out_len);
char *proc__gen_tasks(u32 *out_len);
char *proc__gen_version(u32 *out_len);
char *proc__gen_uptime(u32 *out_len);
char *proc__gen_mounts(u32 *out_len);
char *proc__gen_console(u32 *out_len);
char *proc__gen_pid_status(int pid, u32 *out_len);
char *proc__gen_pid_cmdline(int pid, u32 *out_len);
char *proc__gen_pid_stat(int pid, u32 *out_len);
char *proc__gen_pid_maps(int pid, u32 *out_len, int *out_err);
char *proc__gen_pid_fd(int pid, u32 *out_len, int *out_err);

// end