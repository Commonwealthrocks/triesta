// vfs_internal.h
// last updated: 09/12/2026
#pragma once
#include "fs/vfs.h"
#include "core/task.h"
#include "dlib/string.h"
void vfs__norm_task_path(const char *path, const char *cwd, char *out_path, int sz);
struct vfs_mount *vfs__resolve_mount(const char *path, const char **out_rel_path);
bool vfs__mount_try_ref(struct vfs_mount *m);
void vfs__mount_dec_ref(struct vfs_mount *m);
bool is_vfs_path_valid(const char *path);
int vfs__strncasecmp(const char *s1, const char *s2, usize n);
int vfs__strcasecmp(const char *s1, const char *s2);
u8 *vfs__fetch_cur_fd_flags(void);
int vfs__install_fd(struct vfs_node *node, u8 fd_flags_val);
int vfs__check_dac_read(const char *safe_path);
int vfs__check_dac_write(const char *safe_path);
int vfs__stat_abs(const char *safe_path, struct stat *out_st);
void vfs__reset_mounts(void);
void vfs__sync_fs_mounts(void);
void vfs__flush_block_mounts(void);

// end