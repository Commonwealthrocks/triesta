// custody.h
// last updated: 03/12/2026
#pragma once
#include "ext2.h"
void custody__init(void);
int custody__grp(const void *fs, const char *path, u32 *out_ino, struct ext2_inode *out_inode);
void custody__insert(const void *fs, const char *path, u32 ino, const struct ext2_inode *inode);
void custody__insert_neg(const void *fs, const char *path);
void custody__update_ino(const void *fs, u32 ino, const struct ext2_inode *inode);
void custody__inval(const void *fs, const char *path);
void custody__inval_prefix(const void *fs, const char *prefix);
void custody__clear(void);

// end