// syscall.h
// last updated: 26/12/2026
#pragma once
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
struct sys_mmap_args
{
    void *addr;
    unsigned long long length;
    int prot;
    int flags;
    int fd;
    long long offset;
};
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
#define SYS_DUP3 143
#define SYS_PIPE2 144
#define SYS_ACCEPT4 145
#define SYS_SETITIMER 146
#define SYS_GETITIMER 147
#define SYS_PREAD 148
#define SYS_PWRITE 149
#define SYS_LCHOWN 150
#define SYS_FDPATH 151
#define SYS_READDIR_OFF 152
#define SYS_MADVISE 153
#define SYS_MREMAP 154
struct sys_mremap_args
{
    void *old_addr_;
    unsigned long long old_size_;
    unsigned long long new_size_;
    int flags_;
    int pad_;
    void *new_addr_;
};
struct sys_readdir_off_args
{
    const char *path_;
    void *entries_;
    unsigned long long max_entries_;
    unsigned long long offset_;
};
#define POSIX_CTRL_CHECK 1
#define POSIX_CTRL_RELOAD 2
#define POSIX_CTRL_STATUS 3
#define POSIX_CTRL_TZ_RELOAD 4
struct sys_posix_ctrl_res
{
    unsigned int size_;
    unsigned int ok_;
    int err_line_;
    unsigned int rule_cnt_;
    unsigned int enabled_;
    unsigned int allow_unpriv_;
    unsigned int req_hash_;
    int tz_offset_;
    char err_msg_[96];
};
#define FUTEX_WAIT 0
#define FUTEX_WAKE 1
struct sys_thread_args
{
    unsigned long long entry;
    unsigned long long arg;
    unsigned long long stack_top;
    unsigned long long tls_base;
    int *tid_futex;
};
struct sys_socketpair_args
{
    int domain;
    int type;
    int protocol;
    int *sv;
};
struct sys_sendto_args
{
    int fd;
    int flags;
    const void *buf;
    unsigned long long len;
    const void *dest_addr;
    unsigned int addrlen;
};
struct sys_recvfrom_args
{
    int fd;
    int flags;
    void *buf;
    unsigned long long len;
    void *src_addr;
    unsigned int *addrlen;
};
struct sys_sendmsg_args
{
    int fd;
    int flags;
    const void *buf;
    unsigned long long len;
    const int *pass_fds;
    int num_fds;
};
struct sys_recvmsg_args
{
    int fd;
    int flags;
    void *buf;
    unsigned long long len;
    int *recv_fds;
    int max_fds;
    int *num_fds_out;
    int *msg_flags_out;
};
struct sys_sockopt_args
{
    int fd;
    int level;
    int optname;
    void *optval;
    unsigned int optlen;
    unsigned int *optlen_ptr;
};
struct sys_timerfd_settime_args
{
    const void *new_val;
    void *old_val;
};
struct sys_epoll_ctl_args
{
    int epfd;
    int op;
    int fd;
    unsigned int events;
    unsigned long long data;
};
struct sys_epoll_wait_args
{
    int epfd;
    int maxevents;
    int timeout_ms;
    int pad;
    void *events;
};
struct sys_accept4_args
{
    int fd;
    int flags;
    void *addr;
    unsigned int *addrlen;
};
struct sys_pio_args
{
    int fd;
    unsigned int pad;
    void *buf;
    unsigned long long count;
    long long offset;
};
#ifndef __ASSEMBLER__
long long syscall0(long long num);
long long syscall1(long long num, long long arg1);
long long syscall2(long long num, long long arg1, long long arg2);
long long syscall3(long long num, long long arg1, long long arg2, long long arg3);
long long syscall4(long long num, long long arg1, long long arg2, long long arg3, long long arg4);
#endif

// end