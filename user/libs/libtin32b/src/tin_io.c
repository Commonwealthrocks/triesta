// tin_io.c
// last updated: 20/11/2026
#include <triesta/io.h>
#include <triesta/raw.h>
#include "tin_abi_req.h"
static tin_status do_io_rw(i64 sysno, tin_handle h, u64 off, void *buf, usize len, usize *out_n)
{
    if (len > 0 && !buf)
        return -err_fault;
    struct tin_io_req req;
    req.size_ = sizeof(req);
    req.h_ = h;
    req.off_ = off;
    req.buf_ = buf;
    req.len_ = len;
    req.out_n_ = out_n;
    return (tin_status)tin_raw_call1(sysno, (i64)&req);
}
tin_status tin_io_read(tin_handle h, void *buf, usize len, usize *out_n)
{
    return do_io_rw(SYS_TIN_IO_READ, h, 0ULL, buf, len, out_n);
}
tin_status tin_io_write(tin_handle h, const void *buf, usize len, usize *out_n)
{
    return do_io_rw(SYS_TIN_IO_WRITE, h, 0ULL, (void *)buf, len, out_n);
}
tin_status tin_io_pread(tin_handle h, u64 off, void *buf, usize len, usize *out_n)
{
    return do_io_rw(SYS_TIN_IO_PREAD, h, off, buf, len, out_n);
}
tin_status tin_io_pwrite(tin_handle h, u64 off, const void *buf, usize len, usize *out_n)
{
    return do_io_rw(SYS_TIN_IO_PWRITE, h, off, (void *)buf, len, out_n);
}
tin_status tin_pipe_create(u32 flags, tin_handle *out_r, tin_handle *out_w)
{
    if (!out_r || !out_w)
        return -err_fault;
    *out_r = TIN_HANDLE_INVALID;
    *out_w = TIN_HANDLE_INVALID;
    return (tin_status)tin_raw_call3(SYS_TIN_PIPE_CREATE, (i64)flags, (i64)out_r, (i64)out_w);
}

// end