// posix_compat.h
// last updated: 17/11/2026
#pragma once
#include "errno.h"
#include "fcntl.h"
#include "stat.h"
#include "signal.h"
#include "termios.h"
#include "poll.h"
#include "core/task.h"
#ifdef __cplusplus
extern "C"
{
#endif
    int posix__check_perm(struct task *task);
    int posix__err_from_tin(int tin_err);
    int posix__err_to_tin(int posix_err);
    int posix__flags_to_tin(int posix_flags);
    int posix__flags_from_tin(int tin_flags);
    void posix__stat_from_tin(const struct stat *in_st, struct stat *out_st);
#ifdef __cplusplus
}
#endif

// end