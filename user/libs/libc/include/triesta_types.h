// triesta_types.h
// last updated: 17/11/2026
#pragma once
#include <stdbool.h>
#include <errno.h>
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef signed char i8;
typedef signed short i16;
typedef signed int i32;
typedef signed long long i64;
typedef unsigned long long usize;
typedef signed long long isize;
enum err_code
{
    err_perm = EPERM,
    err_noent = ENOENT,
    err_srch = ESRCH,
    err_intr = EINTR,
    err_io = EIO,
    err_nxio = ENXIO,
    err_2big = E2BIG,
    err_noexec = ENOEXEC,
    err_badf = EBADF,
    err_child = ECHILD,
    err_again = EAGAIN,
    err_wouldblock = EAGAIN,
    err_nomem = ENOMEM,
    err_acces = EACCES,
    err_fault = EFAULT,
    err_busy = EBUSY,
    err_exist = EEXIST,
    err_xdev = EXDEV,
    err_nodev = ENODEV,
    err_notdir = ENOTDIR,
    err_isdir = EISDIR,
    err_inval = EINVAL,
    err_nfile = ENFILE,
    err_mfile = EMFILE,
    err_notty = ENOTTY,
    err_fbig = EFBIG,
    err_nospc = ENOSPC,
    err_spipe = ESPIPE,
    err_rofs = EROFS,
    err_mlink = EMLINK,
    err_pipe = EPIPE,
    err_dom = EDOM,
    err_range = ERANGE,
    err_deadlk = EDEADLK,
    err_nametoolong = ENAMETOOLONG,
    err_nolck = ENOLCK,
    err_nosys = ENOSYS,
    err_notempty = ENOTEMPTY,
    err_loop = ELOOP,
    err_overflow = EOVERFLOW,
    err_notsock = ENOTSOCK,
    err_destaddrreq = EDESTADDRREQ,
    err_msgsize = EMSGSIZE,
    err_prototype = EPROTOTYPE,
    err_noprotoopt = ENOPROTOOPT,
    err_protonosupport = EPROTONOSUPPORT,
    err_opnotsupp = EOPNOTSUPP,
    err_pfnosupport = EPFNOSUPPORT,
    err_afnosupport = EAFNOSUPPORT,
    err_addrinuse = EADDRINUSE,
    err_addrnotavail = EADDRNOTAVAIL,
    err_netdown = ENETDOWN,
    err_netunreach = ENETUNREACH,
    err_netreset = ENETRESET,
    err_connaborted = ECONNABORTED,
    err_connreset = ECONNRESET,
    err_nobufs = ENOBUFS,
    err_isconn = EISCONN,
    err_notconn = ENOTCONN,
    err_timedout = ETIMEDOUT,
    err_connrefused = ECONNREFUSED,
    err_hostunreach = EHOSTUNREACH,
    err_already = EALREADY,
    err_inprogress = EINPROGRESS
};

// end