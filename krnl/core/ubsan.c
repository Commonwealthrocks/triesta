// ubsan.c
// last updated: 17/11/2026
#include "core/ubsan.h"
#include "core/serial.h"
static void ubsan__log_loc(const struct ubsan_src_loc *loc, const char *title)
{
    serial__puts("\n\033[33;1m[UBSan]\033[0m ");
    if (loc && loc->filename_)
    {
        serial__puts(loc->filename_);
        serial__puts(":");
        serial__put_dec(loc->line_);
        serial__puts(":");
        serial__put_dec(loc->col_);
        serial__puts(": ");
    }
    serial__puts(title);
    serial__puts("\n");
}
void __ubsan_handle_add_overflow(struct ubsan_overflow_data *data, u64 lhs, u64 rhs)
{
    (void)lhs;
    (void)rhs;
    ubsan__log_loc(&data->loc_, "signed addition integer overflow");
}
void __ubsan_handle_add_overflow_abort(struct ubsan_overflow_data *data, u64 lhs, u64 rhs)
{
    __ubsan_handle_add_overflow(data, lhs, rhs);
}
void __ubsan_handle_sub_overflow(struct ubsan_overflow_data *data, u64 lhs, u64 rhs)
{
    (void)lhs;
    (void)rhs;
    ubsan__log_loc(&data->loc_, "signed subtraction integer overflow");
}
void __ubsan_handle_sub_overflow_abort(struct ubsan_overflow_data *data, u64 lhs, u64 rhs)
{
    __ubsan_handle_sub_overflow(data, lhs, rhs);
}
void __ubsan_handle_mul_overflow(struct ubsan_overflow_data *data, u64 lhs, u64 rhs)
{
    (void)lhs;
    (void)rhs;
    ubsan__log_loc(&data->loc_, "signed multiplication integer overflow");
}
void __ubsan_handle_mul_overflow_abort(struct ubsan_overflow_data *data, u64 lhs, u64 rhs)
{
    __ubsan_handle_mul_overflow(data, lhs, rhs);
}
void __ubsan_handle_negate_overflow(struct ubsan_overflow_data *data, u64 old_val)
{
    (void)old_val;
    ubsan__log_loc(&data->loc_, "negation integer overflow");
}
void __ubsan_handle_negate_overflow_abort(struct ubsan_overflow_data *data, u64 old_val)
{
    __ubsan_handle_negate_overflow(data, old_val);
}
void __ubsan_handle_divrem_overflow(struct ubsan_overflow_data *data, u64 lhs, u64 rhs)
{
    (void)lhs;
    (void)rhs;
    ubsan__log_loc(&data->loc_, "division by zero or signed division overflow");
}
void __ubsan_handle_divrem_overflow_abort(struct ubsan_overflow_data *data, u64 lhs, u64 rhs)
{
    __ubsan_handle_divrem_overflow(data, lhs, rhs);
}
void __ubsan_handle_shift_out_of_bounds(struct ubsan_shift_oob_data *data, u64 lhs, u64 rhs)
{
    (void)lhs;
    (void)rhs;
    ubsan__log_loc(&data->loc_, "shift exponent out of bounds");
}
void __ubsan_handle_shift_out_of_bounds_abort(struct ubsan_shift_oob_data *data, u64 lhs, u64 rhs)
{
    __ubsan_handle_shift_out_of_bounds(data, lhs, rhs);
}
void __ubsan_handle_out_of_bounds(struct ubsan_oob_data *data, u64 idx)
{
    (void)idx;
    ubsan__log_loc(&data->loc_, "index out of array bounds");
}
void __ubsan_handle_out_of_bounds_abort(struct ubsan_oob_data *data, u64 idx)
{
    __ubsan_handle_out_of_bounds(data, idx);
}
void __ubsan_handle_type_mismatch_v1(struct ubsan_type_mismatch_data *data, u64 ptr)
{
    if (ptr == 0)
        ubsan__log_loc(&data->loc_, "null pointer dereference");
    else if (data->log_align_ && (ptr & ((1ULL << data->log_align_) - 1)))
        ubsan__log_loc(&data->loc_, "misaligned pointer access");
    else
        ubsan__log_loc(&data->loc_, "type mismatch");
}
void __ubsan_handle_type_mismatch_v1_abort(struct ubsan_type_mismatch_data *data, u64 ptr)
{
    __ubsan_handle_type_mismatch_v1(data, ptr);
}
void __ubsan_handle_alignment_assumption(void *data, u64 ptr, u64 align, u64 off)
{
    (void)data;
    (void)ptr;
    (void)align;
    (void)off;
    serial__puts("\n\033[33;1m[UBSan]\033[0m alignment assumption violated\n");
}
void __ubsan_handle_alignment_assumption_abort(void *data, u64 ptr, u64 align, u64 off)
{
    __ubsan_handle_alignment_assumption(data, ptr, align, off);
}
void __ubsan_handle_builtin_unreachable(struct ubsan_unreachable_data *data)
{
    ubsan__log_loc(&data->loc_, "execution reached __builtin_unreachable()");
}
void __ubsan_handle_pointer_overflow(struct ubsan_ptr_overflow_data *data, u64 base, u64 res)
{
    (void)base;
    (void)res;
    ubsan__log_loc(&data->loc_, "pointer arithmetic overflow");
}
void __ubsan_handle_pointer_overflow_abort(struct ubsan_ptr_overflow_data *data, u64 base, u64 res)
{
    __ubsan_handle_pointer_overflow(data, base, res);
}
void __ubsan_handle_invalid_builtin(struct ubsan_invalid_builtin_data *data)
{
    ubsan__log_loc(&data->loc_, "invalid builtin argument");
}
void __ubsan_handle_invalid_builtin_abort(struct ubsan_invalid_builtin_data *data)
{
    __ubsan_handle_invalid_builtin(data);
}
void __ubsan_handle_load_invalid_value(void *data, u64 val)
{
    (void)data;
    (void)val;
    serial__puts("\n\033[33;1m[UBSan]\033[0m load of invalid boolean/enum value\n");
}
void __ubsan_handle_load_invalid_value_abort(void *data, u64 val)
{
    __ubsan_handle_load_invalid_value(data, val);
}

// end