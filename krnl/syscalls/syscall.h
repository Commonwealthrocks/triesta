// syscall.h
// last updated: 12/12/2026
#pragma once
#include "types.h"
#include "core/task.h"
#include "arch/cpu.h"
#define SYS_PRINT 1
#define SYS_EXIT 2
#define SYS_OPEN 3
#define SYS_READ 4
#define SYS_WRITE 5
#define SYS_CLOSE 6
#define SYS_EXEC 7
#define SYS_READDIR 8
#define SYS_CHDIR 9
#define SYS_GETCWD 10
#define SYS_BRK 11
#define SYS_MKDIR 12
#define SYS_UNLINK 13
#define SYS_GETARGS 14
#define SYS_TIME 15
#define SYS_SYSINFO 21
#define SYS_RENAME 22
#define SYS_STAT 23
#define SYS_RTC 24
#define SYS_DUP2 25
#define SYS_GETRANDOM 26
#define SYS_NETINFO 27
#define SYS_DNS_RESOLVE 28
#define SYS_TCP_CONNECT 29
#define SYS_TCP_SEND 30
#define SYS_TCP_RECV 31
#define SYS_TCP_CLOSE 32
#define SYS_TCP_STATUS 33
#define SYS_TCP_DATA_AVAILABLE 34
#define SYS_UDP_BIND 35
#define SYS_UDP_RECV 36
#define SYS_UDP_CLOSE 37
#define SYS_UDP_SEND 38
#define SYS_NET_POLL 39
#define SYS_PIPE 40
#define SYS_SLEEP 41
#define SYS_YIELD 42
#define SYS_ISATTY 45
#define SYS_KILL 46
#define SYS_MMAP 47
#define SYS_MUNMAP 48
#define SYS_POLL 49
#define SYS_SIGNAL 50
#define SYS_GETUID 51
#define SYS_SETUID 52
#define SYS_GETEUID 53
#define SYS_GETUSER 54
#define SYS_SHM_CREATE 55
#define SYS_SHM_MAP 56
#define SYS_SHM_DESTROY 57
#define SYS_GETPID 58
#define SYS_POWEROFF 59
#define SYS_WAITPID 60
#define SYS_TCP_LISTEN 61
#define SYS_TCP_ACCEPT 62
#define SYS_CHMOD 63
#define SYS_CHOWN 64
// 65 reserved
#define SYS_IOCTL 66
#define SYS_PLEDGE 67
#define SYS_UNVEIL 68
#define SYS_ACCESS 69
#define SYS_CLOCK_GETTIME 70
#define SYS_NANOSLEEP 71
#define SYS_FORK 72
#define SYS_GETCPU 73
#define SYS_LSEEK 74
#define SYS_FSTAT 75
#define SYS_DUP 76
#define SYS_FCNTL 77
#define SYS_RMDIR 78
#define SYS_FTRUNCATE 79
#define SYS_SYNC 80
#define SYS_EXECVE 81
#define SYS_MPROTECT 82
#define SYS_UNAME 83
#define SYS_SIGPROCMASK 84
#define SYS_SIGACTION 85
#define SYS_GETPPID 86
#define SYS_SIGRETURN 87
#define SYS_UMASK 88
#define SYS_FCHMOD 89
#define SYS_CHFLAGS 90
#define SYS_UTIME 91
#define SYS_FCHOWN 92
#define SYS_SOCKET 93
#define SYS_SOCKETPAIR 94
#define SYS_BIND 95
#define SYS_LISTEN 96
#define SYS_ACCEPT 97
#define SYS_CONNECT 98
#define SYS_SENDTO 99
#define SYS_RECVFROM 100
#define SYS_SHUTDOWN 101
#define SYS_SETSOCKOPT 102
#define SYS_GETSOCKOPT 103
#define SYS_GETSOCKNAME 104
#define SYS_GETPEERNAME 105
#define SYS_GETGID 106
#define SYS_GETEGID 107
#define SYS_SETGID 108
#define SYS_SETRESUID 109
#define SYS_SETRESGID 110
#define SYS_GETGROUPS 111
#define SYS_SETGROUPS 112
#define SYS_SETSID 113
#define SYS_GETPGRP 114
#define SYS_CHROOT 115
#define SYS_SETPGID 116
#define SYS_GETPGID 117
#define SYS_SENDMSG 118
#define SYS_RECVMSG 119
#define SYS_MOUNT 120
#define SYS_UMOUNT 121
#define SYS_THREAD_CREATE 122
#define SYS_THREAD_EXIT 123
#define SYS_FUTEX 124
#define SYS_GETTID 125
#define SYS_SET_TLS 126
#define SYS_LINK 127
#define SYS_SYMLINK 128
#define SYS_READLINK 129
#define SYS_LSTAT 130
#define SYS_POSIX_CTRL 131
#define SYS_MSYNC 132
#define SYS_TGKILL 133
#define SYS_SIGPENDING 134
#define SYS_FLOCK 135
#define SYS_EVENTFD 136
#define SYS_TIMERFD_CREATE 137
#define SYS_TIMERFD_SETTIME 138
#define SYS_TIMERFD_GETTIME 139
#define SYS_EPOLL_CREATE 140
#define SYS_EPOLL_CTL 141
#define SYS_EPOLL_WAIT 142
#define POSIX_CTRL_CHECK 1
#define POSIX_CTRL_RELOAD 2
#define POSIX_CTRL_STATUS 3
#define POSIX_CTRL_TZ_RELOAD 4
struct sys_posix_ctrl_res
{
    u32 size_;
    u32 ok_;
    i32 err_line_;
    u32 rule_cnt_;
    u32 enabled_;
    u32 allow_unpriv_;
    u32 req_hash_;
    i32 tz_offset_;
    char err_msg_[96];
};
#define SYS_TIN_HANDLE_CLOSE 160
#define SYS_TIN_HANDLE_DUP 161
#define SYS_TIN_HANDLE_INFO 162
#define SYS_TIN_EVENT_CREATE 163
#define SYS_TIN_EVENT_SIGNAL 164
#define SYS_TIN_IO_READ 165
#define SYS_TIN_IO_WRITE 166
#define SYS_TIN_IO_PREAD 167
#define SYS_TIN_IO_PWRITE 168
#define SYS_TIN_PIPE_CREATE 169
#define SYS_TIN_FS_OPEN 170
#define SYS_TIN_FS_STAT 171
#define SYS_TIN_FS_READDIR 172
#define SYS_TIN_FS_MKDIR 173
#define SYS_TIN_FS_UNLINK 174
#define SYS_TIN_FS_RENAME 175
#define SYS_TIN_FS_LINK 176
#define SYS_TIN_FS_SYMLINK 177
#define SYS_TIN_FS_READLINK 178
#define SYS_TIN_FS_TRUNCATE 179
#define SYS_TIN_FS_SYNC 180
#define SYS_TIN_FS_CHMOD 181
#define SYS_TIN_FS_CHOWN 182
#define SYS_TIN_FS_CHFLAGS 183
#define SYS_TIN_FS_STATVFS 184
#define SYS_TIN_SYS_MOUNT 185
#define SYS_TIN_SYS_UMOUNT 186
#define SYS_TIN_CON_GET_MODE 187
#define SYS_TIN_CON_SET_MODE 188
#define SYS_TIN_CON_GET_SIZE 189
#define SYS_TIN_WAIT 190
#define SYS_TIN_EVENT_RESET 191
#define SYS_TIN_TIMER_CREATE 192
#define SYS_TIN_TIMER_SET 193
#define SYS_TIN_CHAN_CREATE 194
#define SYS_TIN_CHAN_SEND 195
#define SYS_TIN_CHAN_RECV 196
#define SYS_TIN_STARTINFO 197
#define SYS_TIN_PROC_SPAWN 198
#define SYS_TIN_PROC_EXIT 199
#define SYS_TIN_PROC_EXIT_CODE 200
#define SYS_TIN_PROC_KILL 201
#define SYS_TIN_PROC_SELF 202
#define SYS_TIN_PROC_LIST 203
#define SYS_TIN_THREAD_CREATE 204
#define SYS_TIN_SANDBOX_APPLY 205
#define SYS_TIN_RAND_FILL 206
#define SYS_TIN_BLK_ENUM 207
#define SYS_TIN_BLK_OPEN 208
#define SYS_TIN_BLK_SUBVIEW 209
#define SYS_TIN_BLK_INFO 210
#define SYS_TIN_BLK_READ 211
#define SYS_TIN_BLK_WRITE 212
#define SYS_TIN_BLK_FLUSH 213
#define SYS_TIN_BLK_RESCAN 214
#define SYS_TIN_NET_TCP_LISTEN 215
#define SYS_TIN_NET_TCP_ACCEPT 216
#define SYS_TIN_NET_TCP_CONNECT 217
#define SYS_TIN_NET_UDP_OPEN 218
#define SYS_TIN_NET_UDP_SENDTO 219
#define SYS_TIN_NET_UDP_RECVFROM 220
#define SYS_TIN_MEM_MAP 221
#define SYS_TIN_MEM_UNMAP 222
#define SYS_TIN_MEM_PROTECT 223
#define SYS_TIN_SHM_CREATE 224
#define SYS_TIN_SHM_SEAL 225
#define SYS_TIN_FUTEX_WAIT 226
#define SYS_TIN_FUTEX_WAKE 227
#define SYS_TIN_SYS_INFO 228
#define SYS_TIN_PROC_SIGNAL 229
struct sys_thread_args
{
    u64 entry_;
    u64 arg_;
    u64 stack_top_;
    u64 tls_base_;
    int *tid_futex_;
};
struct sys_socketpair_args
{
    i32 domain_;
    i32 type_;
    i32 protocol_;
    i32 *sv_;
};
struct sys_sendto_args
{
    i32 fd_;
    i32 flags_;
    const void *buf_;
    u64 len_;
    const void *dest_addr_;
    u32 addrlen_;
};
struct sys_recvfrom_args
{
    i32 fd_;
    i32 flags_;
    void *buf_;
    u64 len_;
    void *src_addr_;
    u32 *addrlen_;
};
struct sys_sendmsg_args
{
    i32 fd_;
    i32 flags_;
    const void *buf_;
    u64 len_;
    const i32 *pass_fds_;
    i32 num_fds_;
};
struct sys_recvmsg_args
{
    i32 fd_;
    i32 flags_;
    void *buf_;
    u64 len_;
    i32 *recv_fds_;
    i32 max_fds_;
    i32 *num_fds_out_;
    i32 *msg_flags_out_;
};
struct sys_sockopt_args
{
    i32 fd_;
    i32 level_;
    i32 optname_;
    void *optval_;
    u32 optlen_;
    u32 *optlen_ptr_;
};
struct sys_timerfd_settime_args
{
    const void *new_val_;
    void *old_val_;
};
struct sys_epoll_ctl_args
{
    i32 epfd_;
    i32 op_;
    i32 fd_;
    u32 events_;
    u64 data_;
};
struct sys_epoll_wait_args
{
    i32 epfd_;
    i32 maxevents_;
    i32 timeout_ms_;
    i32 pad_;
    void *events_;
};
struct sys_mmap_args
{
    void *addr_;
    u64 length_;
    i32 prot_;
    i32 flags_;
    i32 fd_;
    i64 offset_;
};
extern bool is_user_mem_ok(u64 *pml4, u64 vaddr, u64 len, bool is_write);
static inline bool is_user_ptr_valid(const void *ptr, u64 len)
{
    if (!ptr)
        return false;
    if (!cur_task || !cur_task->is_ring3_)
        return true;
    u64 addr = (u64)ptr;
    if (addr < 0x400000000ULL)
        return false;
    if (addr + len < addr)
        return false;
    if (addr + len > 0x8000000000ULL)
        return false;
    if (len == 0)
        return true;
    if (!cur_task->cr3_)
        return false;
    return is_user_mem_ok((u64 *)cur_task->cr3_, addr, len, false);
}
static inline bool is_user_str_valid(const char *str, u64 max_len)
{
    if (!str)
        return false;
    if (!cur_task || !cur_task->is_ring3_)
    {
        for (u64 i = 0; i < max_len; i++)
        {
            if (str[i] == '\0')
                return true;
        }
        return false;
    }
    u64 *pml4 = (u64 *)cur_task->cr3_;
    if (!pml4)
        return false;
    u64 addr = (u64)str;
    if (addr < 0x400000000ULL || addr >= 0x8000000000ULL)
        return false;
    bool has_smap = has_cpu_smap();
    for (u64 i = 0; i < max_len; i++)
    {
        u64 curr = addr + i;
        if (curr >= 0x8000000000ULL)
            return false;
        if (i == 0 || (curr & 0xFFFULL) == 0)
        {
            if (!is_user_mem_ok(pml4, curr, 1, false))
                return false;
        }
        if (has_smap)
            __asm__ __volatile__("stac" ::: "memory");
        char ch = str[i];
        if (has_smap)
            __asm__ __volatile__("clac" ::: "memory");
        if (ch == '\0')
            return true;
    }
    return false;
}
typedef u64 (*syscall_fn)(u64 arg1, u64 arg2, u64 arg3);
void syscall__init(void);
void syscall__init_core(void);
void syscall__init_cpu(int cpu_id);
void syscall__reg(int num, syscall_fn handler);

// end