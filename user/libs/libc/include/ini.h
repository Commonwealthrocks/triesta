// ini.h
// last updated: 17/11/2026
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C"
{
#endif
    int ini_get_string(const char *path, const char *section, const char *key, char *out_buf, size_t max_len, const char *default_val);
    int ini_get_int(const char *path, const char *section, const char *key, int default_val, int min_val, int max_val);
    int ini_get_bool(const char *path, const char *section, const char *key, int default_val);
    int ini_set_string(const char *path, const char *section, const char *key, const char *value);
    int ini_delete_section(const char *path, const char *section);
#ifdef __cplusplus
}
#endif

// end