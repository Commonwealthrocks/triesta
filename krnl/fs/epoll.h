// epoll.h
// last updated: 12/12/2026
#pragma once
#include "types.h"
#include "fs/vfs.h"
void epoll__on_node_release(struct vfs_node *node);
u64 sys_epoll_create_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_epoll_ctl_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_epoll_wait_handler(u64 arg1, u64 arg2, u64 arg3);

// end