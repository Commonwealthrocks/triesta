// ipcfs.h
// last updated: 17/11/2026
#pragma once
#include "vfs.h"
extern struct vfs_fs_ops ipc_fs_ops__;
void ipcfs__init(void);
bool has_ipc_data(struct vfs_node *node);
bool can_ipc_write(struct vfs_node *node);

// end