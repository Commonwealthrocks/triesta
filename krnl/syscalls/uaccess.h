// uaccess.h
// last updated: 12/12/2026
#pragma once
#include "types.h"
#include "mm/vmm.h"
#include "syscalls/syscall.h"
int uaccess__from_user(void *out_kdst, const void *user_src, u64 len);
int uaccess__to_user(void *user_dst, const void *kern_src, u64 len);
int uaccess__from_user_checked(void *out_kdst, const void *user_src, u64 len);
int uaccess__to_user_checked(void *user_dst, const void *kern_src, u64 len);
isize uaccess__str_from_user(char *out_kdst, const char *user_src, u64 max_len);
int uaccess__copy_ext(void *out_kdst, usize known_sz, const void *user_src, usize max_cap);

// end