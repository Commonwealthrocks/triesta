// devfs_internal.h
// last updated: 01/12/2026
#pragma once
#include "fs/devfs.h"
int devfs__strcasecmp(const char *a, const char *b);
int devfs__blk_open(const char *name, int flags, struct vfs_node **out_node);
int devfs__blk_stat(const char *name, struct stat *out_st);
void devfs__blk_readdir(struct vfs_dirent *entries, int max_entries, int *io_count);
int devfs__fb_open(int flags, struct vfs_node **out_node);
int devfs__fb_stat(struct stat *out_st);

// end