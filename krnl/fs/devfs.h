// devfs.h
// last updated: 28/11/2026
#pragma once
#include "vfs.h"
extern struct vfs_fs_ops dev_fs_ops__;
bool dev__is_tty(const struct vfs_node *node);
struct vfs_node *dev__mk_console_node(int std_fd);

// end