// stat.h
// last updated: 17/11/2026
#pragma once
#include "../../../../krnl/posix/stat.h"
int stat(const char *path, struct stat *buf);
int fstat(int fd, struct stat *buf);
int chmod(const char *path, unsigned int mode);
int mkdir(const char *path, unsigned int mode);

// end