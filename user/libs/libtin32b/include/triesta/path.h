// path.h
// last updated: 20/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
#define TIN_PATH_RAW (1U << 0)
    typedef struct tin_path_ctx
    {
        usize size_;
        const char *cwd_;
        usize cwd_len_;
        u32 flags_;
    } tin_path_ctx;
    tin_status tin_path_resolve(const char *in, usize in_len, const tin_path_ctx *ctx, char *out, usize out_cap, usize *out_len);
    tin_status tin_path_join(const char *base, usize base_len, const char *child, usize child_len, u32 flags, char *out, usize out_cap, usize *out_len);
    tin_status tin_path_split(const char *in, usize in_len, u32 flags, char *out_dir, usize dir_cap, usize *out_dir_len, char *out_base, usize base_cap, usize *out_base_len);
    bool tin_path_is_abs(const char *in, usize in_len, u32 flags);
    tin_status tin_path_to_dos(const char *in, usize in_len, char *out, usize out_cap, usize *out_len);
    tin_status tin_path_to_posix(const char *in, usize in_len, char *out, usize out_cap, usize *out_len);
#ifdef __cplusplus
}
#endif

// end