// ini.h
// last updated: 21/11/2026
#pragma once
#include "types.h"
struct ini_diag
{
    int line_;
    char msg_[96];
};
typedef int (*ini_visit_fn)(void *ctx, int line, const char *sec, const char *key, const char *val, struct ini_diag *diag);
int ini__parse(const char *text, bool require_sec, ini_visit_fn cb, void *ctx, struct ini_diag *out_diag);
bool ini__parse_bool(const char *val, bool *out_val);
bool ini__parse_i32_range(const char *val, i32 min_v, i32 max_v, i32 *out_val);
bool ini__case_eq(const char *a, const char *b);
bool ini__case_prefix(const char *s, const char *prefix);
void ini__set_diag(struct ini_diag *diag, int line, const char *a, const char *b);

// end