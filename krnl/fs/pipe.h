// pipe.h
// last updated: 17/11/2026
#pragma once
#include "vfs.h"
int mk_pipe(int out_fds[2]);
bool has_pipe_data(struct vfs_node *node);
bool can_pipe_write(struct vfs_node *node);

// end