// path_handler.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
void path__norm(const char *in_path, char *out_path, int out_sz);
void path__norm_full(const char *in_path, const char *cwd, char *out_path, int out_sz);
void path__set_posix_aliases(const char prefixes[][64], const char targets[][128], int count);

// end