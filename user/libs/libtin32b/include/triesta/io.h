// io.h
// last updated: 20/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
    tin_status tin_io_read(tin_handle h, void *buf, usize len, usize *out_n);
    tin_status tin_io_write(tin_handle h, const void *buf, usize len, usize *out_n);
    tin_status tin_io_pread(tin_handle h, u64 off, void *buf, usize len, usize *out_n);
    tin_status tin_io_pwrite(tin_handle h, u64 off, const void *buf, usize len, usize *out_n);
    tin_status tin_pipe_create(u32 flags, tin_handle *out_r, tin_handle *out_w);
#ifdef __cplusplus
}
#endif

// end