// custody.h
// last updated: 17/11/2026
#pragma once
#include "ext2.h"
void custody__init(void);
int custody__grp(const char *path, u32 *out_ino, struct ext2_inode *out_inode);
void custody__insert(const char *path, u32 ino, const struct ext2_inode *inode);
void custody__inval(const char *path);
void custody__inval_prefix(const char *prefix);
void custody__clear(void);

// end