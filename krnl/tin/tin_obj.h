// tin_obj.h
// last updated: 20/11/2026
#pragma once
#include "tin/tin_abi.h"
#include "core/wait.h"
#include "fs/vfs.h"
struct task;
extern struct wait_queue tin_wait_wq__;
struct hnd_table *tin_hnd__ensure_cur_table(void);
void tin_wait__pulse(struct wait_queue *obj_wq);
int tin_vfs__wrap_node(struct hnd_table *tbl, struct vfs_node *node, u32 kind, const char *root_path, struct vfs_mount *pin_mnt, tin_rights rights, u32 flags, tin_handle *out_h);
struct vfs_node *tin_vfs__fetch_exe_node(struct tin_kobj *obj, char *out_label, usize cap);
int tin_con__wrap_node(struct hnd_table *tbl, struct vfs_node *node, tin_rights rights, u32 flags, tin_handle *out_h);
void tin_proc__notify_exit(struct task *t, int exit_code);
void tin_thread__notify_exit(struct task *t);
u64 sys_tin__io_read(u64, u64, u64);
u64 sys_tin__io_write(u64, u64, u64);
u64 sys_tin__io_pread(u64, u64, u64);
u64 sys_tin__io_pwrite(u64, u64, u64);
u64 sys_tin__pipe_create(u64, u64, u64);
u64 sys_tin__fs_open(u64, u64, u64);
u64 sys_tin__fs_stat(u64, u64, u64);
u64 sys_tin__fs_readdir(u64, u64, u64);
u64 sys_tin__fs_mkdir(u64, u64, u64);
u64 sys_tin__fs_unlink(u64, u64, u64);
u64 sys_tin__fs_rename(u64, u64, u64);
u64 sys_tin__fs_link(u64, u64, u64);
u64 sys_tin__fs_symlink(u64, u64, u64);
u64 sys_tin__fs_readlink(u64, u64, u64);
u64 sys_tin__fs_truncate(u64, u64, u64);
u64 sys_tin__fs_sync(u64, u64, u64);
u64 sys_tin__fs_chmod(u64, u64, u64);
u64 sys_tin__fs_chown(u64, u64, u64);
u64 sys_tin__fs_chflags(u64, u64, u64);
u64 sys_tin__fs_statvfs(u64, u64, u64);
u64 sys_tin__sys_mount(u64, u64, u64);
u64 sys_tin__sys_umount(u64, u64, u64);
u64 sys_tin__con_get_mode(u64, u64, u64);
u64 sys_tin__con_set_mode(u64, u64, u64);
u64 sys_tin__con_get_size(u64, u64, u64);
u64 sys_tin__wait(u64, u64, u64);
u64 sys_tin__event_create(u64, u64, u64);
u64 sys_tin__event_signal(u64, u64, u64);
u64 sys_tin__event_reset(u64, u64, u64);
u64 sys_tin__timer_create(u64, u64, u64);
u64 sys_tin__timer_set(u64, u64, u64);
u64 sys_tin__chan_create(u64, u64, u64);
u64 sys_tin__chan_send(u64, u64, u64);
u64 sys_tin__chan_recv(u64, u64, u64);
u64 sys_tin__startinfo(u64, u64, u64);
u64 sys_tin__proc_spawn(u64, u64, u64);
u64 sys_tin__proc_exit(u64, u64, u64);
u64 sys_tin__proc_exit_code(u64, u64, u64);
u64 sys_tin__proc_kill(u64, u64, u64);
u64 sys_tin__proc_self(u64, u64, u64);
u64 sys_tin__proc_list(u64, u64, u64);
u64 sys_tin__thread_create(u64, u64, u64);

// end
