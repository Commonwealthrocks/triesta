// pipe.h
// last updated: 20/11/2026
#pragma once
#include "vfs.h"
int mk_pipe(int out_fds[2]);
int mk_pipe_nodes(struct vfs_node **out_r, struct vfs_node **out_w);
bool has_pipe_data(struct vfs_node *node);
bool can_pipe_write(struct vfs_node *node);

// end