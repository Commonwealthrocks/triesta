// path_handler.h
// last updated: 24/11/2026
#pragma once
#include "types.h"
bool path__parse_drive_prefix(const char *path, int *out_prefix_len, char *out_label, int label_cap, char *out_id, int id_cap);
void path__norm(const char *in_path, char *out_path, int out_sz);
void path__norm_full(const char *in_path, const char *cwd, char *out_path, int out_sz);
void path__set_posix_aliases(const char prefixes[][64], const char targets[][128], int count);

// end