// path_handler.h
// last updated: 17/11/2026
#pragma once
void path__norm(const char *in_path, char *out_path, int out_sz);
void path__norm_full(const char *in_path, const char *cwd, char *out_path, int out_sz);

// end