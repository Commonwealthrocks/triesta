// ubsan.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
struct ubsan_src_loc
{
    const char *filename_;
    u32 line_;
    u32 col_;
};
struct ubsan_type_desc
{
    u16 type_kind_;
    u16 type_info_;
    char type_name_[1];
};
struct ubsan_overflow_data
{
    struct ubsan_src_loc loc_;
    struct ubsan_type_desc *type_;
};
struct ubsan_shift_oob_data
{
    struct ubsan_src_loc loc_;
    struct ubsan_type_desc *lhs_type_;
    struct ubsan_type_desc *rhs_type_;
};
struct ubsan_oob_data
{
    struct ubsan_src_loc loc_;
    struct ubsan_type_desc *array_type_;
    struct ubsan_type_desc *index_type_;
};
struct ubsan_type_mismatch_data
{
    struct ubsan_src_loc loc_;
    struct ubsan_type_desc *type_;
    u8 log_align_;
    u8 check_kind_;
};
struct ubsan_ptr_overflow_data
{
    struct ubsan_src_loc loc_;
};
struct ubsan_invalid_builtin_data
{
    struct ubsan_src_loc loc_;
    u8 kind_;
};
struct ubsan_unreachable_data
{
    struct ubsan_src_loc loc_;
};

// end