// pipe.h
// last updated: 20/12/2026
#pragma once
#include "vfs.h"
int mk_pipe(int out_fds[2]);
int mk_pipe_flags(int out_fds[2], int pipe_flags);
int mk_pipe_nodes(struct vfs_node **out_r, struct vfs_node **out_w);
bool is_pipe_node(struct vfs_node *node);
int pipe__poll_events(struct vfs_node *node, i16 events);
bool has_pipe_data(struct vfs_node *node);
bool can_pipe_write(struct vfs_node *node);

// end