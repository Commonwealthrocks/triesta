// syscall.c
// last updated: 26/12/2026
#include "syscalls/syscall.h"
#include "tin/tin_obj.h"
#include "posix/errno.h"
#include "security/sandbox.h"
#include "drivers/terminal.h"
#include "drivers/pty.h"
#include "net/socket.h"
#include "mm/vmm.h"
#include "core/task.h"
#include "core/serial.h"
#define MSR_STAR 0xC0000081U
#define MSR_LSTAR 0xC0000082U
#define MSR_FMASK 0xC0000084U
#define MSR_EFER 0xC0000080U
extern void syscall_entry(void);
extern int posix__check_perm(struct task *task);
static inline void wrmsr(u32 msr, u64 val)
{
    u32 low = (u32)(val & 0xFFFFFFFFU);
    u32 high = (u32)(val >> 32);
    __asm__ __volatile__("wrmsr" : : "c"(msr), "a"(low), "d"(high));
}
static inline u64 rdmsr(u32 msr)
{
    u32 low, high;
    __asm__ __volatile__("rdmsr" : "=a"(low), "=d"(high) : "c"(msr));
    return ((u64)high << 32) | low;
}
static syscall_fn syscall_handlers__[256];
extern u64 sys_print_handler(u64, u64, u64);
extern u64 sys_exit_handler(u64, u64, u64);
extern u64 sys_open_handler(u64, u64, u64);
extern u64 sys_read_handler(u64, u64, u64);
extern u64 sys_write_handler(u64, u64, u64);
extern u64 sys_close_handler(u64, u64, u64);
extern u64 sys_exec_handler(u64, u64, u64);
extern u64 sys_readdir_handler(u64, u64, u64);
extern u64 sys_readdir_off_handler(u64, u64, u64);
extern u64 sys_chdir_handler(u64, u64, u64);
extern u64 sys_getcwd_handler(u64, u64, u64);
extern u64 sys_brk_handler(u64, u64, u64);
extern u64 sys_mkdir_handler(u64, u64, u64);
extern u64 sys_unlink_handler(u64, u64, u64);
extern u64 sys_getargs_handler(u64, u64, u64);
extern u64 sys_time_handler(u64, u64, u64);
extern u64 sys_sysinfo_handler(u64, u64, u64);
extern u64 sys_rename_handler(u64, u64, u64);
extern u64 sys_stat_handler(u64, u64, u64);
extern u64 sys_rtc_handler(u64, u64, u64);
extern u64 sys_dup2_handler(u64, u64, u64);
extern u64 sys_getrandom_handler(u64, u64, u64);
extern u64 sys_netinfo_handler(u64, u64, u64);
extern u64 sys_isatty_handler(u64, u64, u64);
extern u64 sys_tcp_connect_handler(u64, u64, u64);
extern u64 sys_tcp_send_handler(u64, u64, u64);
extern u64 sys_tcp_recv_handler(u64, u64, u64);
extern u64 sys_tcp_close_handler(u64, u64, u64);
extern u64 sys_tcp_status_handler(u64, u64, u64);
extern u64 sys_tcp_data_available_handler(u64, u64, u64);
extern u64 sys_tcp_listen_handler(u64, u64, u64);
extern u64 sys_tcp_accept_handler(u64, u64, u64);
extern u64 sys_udp_bind_handler(u64, u64, u64);
extern u64 sys_udp_recv_handler(u64, u64, u64);
extern u64 sys_udp_close_handler(u64, u64, u64);
extern u64 sys_udp_send_handler(u64, u64, u64);
extern u64 sys_net_poll_handler(u64, u64, u64);
extern u64 sys_pipe_handler(u64, u64, u64);
extern u64 sys_sleep_handler(u64, u64, u64);
extern u64 sys_yield_handler(u64, u64, u64);
extern u64 sys_kill_handler(u64, u64, u64);
extern u64 sys_mmap_handler(u64, u64, u64);
extern u64 sys_munmap_handler(u64, u64, u64);
extern u64 sys_poll_handler(u64, u64, u64);
extern u64 sys_signal_handler(u64, u64, u64);
extern u64 sys_getuid_handler(u64, u64, u64);
extern u64 sys_setuid_handler(u64, u64, u64);
extern u64 sys_geteuid_handler(u64, u64, u64);
extern u64 sys_getuser_handler(u64, u64, u64);
extern u64 sys_shm_create_handler(u64, u64, u64);
extern u64 sys_shm_map_handler(u64, u64, u64);
extern u64 sys_shm_destroy_handler(u64, u64, u64);
extern u64 sys_getpid_handler(u64, u64, u64);
extern u64 sys_poweroff_handler(u64, u64, u64);
extern u64 sys_waitpid_handler(u64, u64, u64);
extern u64 sys_chmod_handler(u64, u64, u64);
extern u64 sys_chown_handler(u64, u64, u64);
extern u64 sys_ioctl_handler(u64, u64, u64);
extern u64 sys_access_handler(u64, u64, u64);
extern u64 sys_clock_gettime_handler(u64, u64, u64);
extern u64 sys_nanosleep_handler(u64, u64, u64);
extern u64 sys_fork_handler(u64, u64, u64);
extern u64 sys_thread_create_handler(u64, u64, u64);
extern u64 sys_thread_exit_handler(u64, u64, u64);
extern u64 sys_futex_handler(u64, u64, u64);
extern u64 sys_gettid_handler(u64, u64, u64);
extern u64 sys_set_tls_handler(u64, u64, u64);
extern u64 sys_link_handler(u64, u64, u64);
extern u64 sys_symlink_handler(u64, u64, u64);
extern u64 sys_readlink_handler(u64, u64, u64);
extern u64 sys_lstat_handler(u64, u64, u64);
extern u64 sys_tin__handle_close(u64, u64, u64);
extern u64 sys_tin__handle_dup(u64, u64, u64);
extern u64 sys_tin__handle_info(u64, u64, u64);
extern u64 sys_tin__event_create(u64, u64, u64);
extern u64 sys_tin__event_signal(u64, u64, u64);
extern u64 sys_getcpu_handler(u64, u64, u64);
extern u64 sys_lseek_handler(u64, u64, u64);
extern u64 sys_fstat_handler(u64, u64, u64);
extern u64 sys_dup_handler(u64, u64, u64);
extern u64 sys_fcntl_handler(u64, u64, u64);
extern u64 sys_rmdir_handler(u64, u64, u64);
extern u64 sys_ftruncate_handler(u64, u64, u64);
extern u64 sys_sync_handler(u64, u64, u64);
extern u64 sys_execve_handler(u64, u64, u64);
extern u64 sys_mprotect_handler(u64, u64, u64);
extern u64 sys_uname_handler(u64, u64, u64);
extern u64 sys_sigprocmask_handler(u64, u64, u64);
extern u64 sys_sigaction_handler(u64, u64, u64);
extern u64 sys_getppid_handler(u64, u64, u64);
extern u64 sys_sigreturn_handler(u64, u64, u64);
extern u64 sys_umask_handler(u64, u64, u64);
extern u64 sys_fchmod_handler(u64, u64, u64);
extern u64 sys_chflags_handler(u64, u64, u64);
extern u64 sys_msync_handler(u64, u64, u64);
extern u64 sys_utime_handler(u64, u64, u64);
extern u64 sys_fchown_handler(u64, u64, u64);
extern u64 sys_getgid_handler(u64, u64, u64);
extern u64 sys_getegid_handler(u64, u64, u64);
extern u64 sys_setgid_handler(u64, u64, u64);
extern u64 sys_setresuid_handler(u64, u64, u64);
extern u64 sys_setresgid_handler(u64, u64, u64);
extern u64 sys_getgroups_handler(u64, u64, u64);
extern u64 sys_setgroups_handler(u64, u64, u64);
extern u64 sys_setsid_handler(u64, u64, u64);
extern u64 sys_getpgrp_handler(u64, u64, u64);
extern u64 sys_chroot_handler(u64, u64, u64);
extern u64 sys_mount_handler(u64, u64, u64);
extern u64 sys_umount_handler(u64, u64, u64);
extern u64 sys_setpgid_handler(u64, u64, u64);
extern u64 sys_getpgid_handler(u64, u64, u64);
extern u64 sys_posix_ctrl_handler(u64, u64, u64);
extern u64 sys_tgkill_handler(u64, u64, u64);
extern u64 sys_sigpending_handler(u64, u64, u64);
extern u64 sys_flock_handler(u64, u64, u64);
extern u64 sys_eventfd_handler(u64, u64, u64);
extern u64 sys_timerfd_create_handler(u64, u64, u64);
extern u64 sys_timerfd_settime_handler(u64, u64, u64);
extern u64 sys_timerfd_gettime_handler(u64, u64, u64);
extern u64 sys_epoll_create_handler(u64, u64, u64);
extern u64 sys_epoll_ctl_handler(u64, u64, u64);
extern u64 sys_epoll_wait_handler(u64, u64, u64);
extern u64 sys_dup3_handler(u64, u64, u64);
extern u64 sys_pipe2_handler(u64, u64, u64);
extern u64 sys_setitimer_handler(u64, u64, u64);
extern u64 sys_getitimer_handler(u64, u64, u64);
extern u64 sys_pread_handler(u64, u64, u64);
extern u64 sys_pwrite_handler(u64, u64, u64);
extern u64 sys_lchown_handler(u64, u64, u64);
extern u64 sys_fdpath_handler(u64, u64, u64);
extern u64 sys_madvise_handler(u64, u64, u64);
extern u64 sys_mremap_handler(u64, u64, u64);
void syscall__reg(int num, syscall_fn handler)
{
    if (num >= 0 && num < 256)
        syscall_handlers__[num] = handler;
}
void syscall__init(void)
{
    for (int i = 0; i < 256; i++)
        syscall_handlers__[i] = 0;
    syscall__reg(SYS_PRINT, sys_print_handler);
    syscall__reg(SYS_EXIT, sys_exit_handler);
    syscall__reg(SYS_OPEN, sys_open_handler);
    syscall__reg(SYS_READ, sys_read_handler);
    syscall__reg(SYS_WRITE, sys_write_handler);
    syscall__reg(SYS_CLOSE, sys_close_handler);
    syscall__reg(SYS_EXEC, sys_exec_handler);
    syscall__reg(SYS_READDIR, sys_readdir_handler);
    syscall__reg(SYS_CHDIR, sys_chdir_handler);
    syscall__reg(SYS_GETCWD, sys_getcwd_handler);
    syscall__reg(SYS_BRK, sys_brk_handler);
    syscall__reg(SYS_MKDIR, sys_mkdir_handler);
    syscall__reg(SYS_UNLINK, sys_unlink_handler);
    syscall__reg(SYS_GETARGS, sys_getargs_handler);
    syscall__reg(SYS_TIME, sys_time_handler);
    syscall__reg(SYS_SYSINFO, sys_sysinfo_handler);
    syscall__reg(SYS_RENAME, sys_rename_handler);
    syscall__reg(SYS_STAT, sys_stat_handler);
    syscall__reg(SYS_RTC, sys_rtc_handler);
    syscall__reg(SYS_DUP2, sys_dup2_handler);
    syscall__reg(SYS_GETRANDOM, sys_getrandom_handler);
    syscall__reg(SYS_NETINFO, sys_netinfo_handler);
    syscall__reg(SYS_ISATTY, sys_isatty_handler);
    syscall__reg(SYS_TCP_CONNECT, sys_tcp_connect_handler);
    syscall__reg(SYS_TCP_SEND, sys_tcp_send_handler);
    syscall__reg(SYS_TCP_RECV, sys_tcp_recv_handler);
    syscall__reg(SYS_TCP_CLOSE, sys_tcp_close_handler);
    syscall__reg(SYS_TCP_STATUS, sys_tcp_status_handler);
    syscall__reg(SYS_TCP_DATA_AVAILABLE, sys_tcp_data_available_handler);
    syscall__reg(SYS_TCP_LISTEN, sys_tcp_listen_handler);
    syscall__reg(SYS_TCP_ACCEPT, sys_tcp_accept_handler);
    syscall__reg(SYS_UDP_BIND, sys_udp_bind_handler);
    syscall__reg(SYS_UDP_RECV, sys_udp_recv_handler);
    syscall__reg(SYS_UDP_CLOSE, sys_udp_close_handler);
    syscall__reg(SYS_UDP_SEND, sys_udp_send_handler);
    syscall__reg(SYS_NET_POLL, sys_net_poll_handler);
    syscall__reg(SYS_PIPE, sys_pipe_handler);
    syscall__reg(SYS_SLEEP, sys_sleep_handler);
    syscall__reg(SYS_YIELD, sys_yield_handler);
    syscall__reg(SYS_KILL, sys_kill_handler);
    syscall__reg(SYS_MMAP, sys_mmap_handler);
    syscall__reg(SYS_MUNMAP, sys_munmap_handler);
    syscall__reg(SYS_POLL, sys_poll_handler);
    syscall__reg(SYS_SIGNAL, sys_signal_handler);
    syscall__reg(SYS_GETUID, sys_getuid_handler);
    syscall__reg(SYS_SETUID, sys_setuid_handler);
    syscall__reg(SYS_GETEUID, sys_geteuid_handler);
    syscall__reg(SYS_GETUSER, sys_getuser_handler);
    syscall__reg(SYS_SHM_CREATE, sys_shm_create_handler);
    syscall__reg(SYS_SHM_MAP, sys_shm_map_handler);
    syscall__reg(SYS_SHM_DESTROY, sys_shm_destroy_handler);
    syscall__reg(SYS_GETPID, sys_getpid_handler);
    syscall__reg(SYS_POWEROFF, sys_poweroff_handler);
    syscall__reg(SYS_WAITPID, sys_waitpid_handler);
    syscall__reg(SYS_CHMOD, sys_chmod_handler);
    syscall__reg(SYS_CHOWN, sys_chown_handler);
    syscall__reg(SYS_IOCTL, sys_ioctl_handler);
    syscall__reg(SYS_PLEDGE, sys_pledge_handler);
    syscall__reg(SYS_UNVEIL, sys_unveil_handler);
    syscall__reg(SYS_ACCESS, sys_access_handler);
    syscall__reg(SYS_CLOCK_GETTIME, sys_clock_gettime_handler);
    syscall__reg(SYS_NANOSLEEP, sys_nanosleep_handler);
    syscall__reg(SYS_FORK, sys_fork_handler);
    syscall__reg(SYS_GETCPU, sys_getcpu_handler);
    syscall__reg(SYS_LSEEK, sys_lseek_handler);
    syscall__reg(SYS_FSTAT, sys_fstat_handler);
    syscall__reg(SYS_DUP, sys_dup_handler);
    syscall__reg(SYS_FCNTL, sys_fcntl_handler);
    syscall__reg(SYS_RMDIR, sys_rmdir_handler);
    syscall__reg(SYS_FTRUNCATE, sys_ftruncate_handler);
    syscall__reg(SYS_SYNC, sys_sync_handler);
    syscall__reg(SYS_EXECVE, sys_execve_handler);
    syscall__reg(SYS_MPROTECT, sys_mprotect_handler);
    syscall__reg(SYS_MSYNC, sys_msync_handler);
    syscall__reg(SYS_UNAME, sys_uname_handler);
    syscall__reg(SYS_SIGPROCMASK, sys_sigprocmask_handler);
    syscall__reg(SYS_SIGACTION, sys_sigaction_handler);
    syscall__reg(SYS_GETPPID, sys_getppid_handler);
    syscall__reg(SYS_SIGRETURN, sys_sigreturn_handler);
    syscall__reg(SYS_UMASK, sys_umask_handler);
    syscall__reg(SYS_FCHMOD, sys_fchmod_handler);
    syscall__reg(SYS_CHFLAGS, sys_chflags_handler);
    syscall__reg(SYS_UTIME, sys_utime_handler);
    syscall__reg(SYS_FCHOWN, sys_fchown_handler);
    syscall__reg(SYS_SOCKET, sys_socket_handler);
    syscall__reg(SYS_SOCKETPAIR, sys_socketpair_handler);
    syscall__reg(SYS_BIND, sys_bind_handler);
    syscall__reg(SYS_LISTEN, sys_listen_handler);
    syscall__reg(SYS_ACCEPT, sys_accept_handler);
    syscall__reg(SYS_CONNECT, sys_connect_handler);
    syscall__reg(SYS_SENDTO, sys_sendto_handler);
    syscall__reg(SYS_RECVFROM, sys_recvfrom_handler);
    syscall__reg(SYS_SENDMSG, sys_sendmsg_handler);
    syscall__reg(SYS_RECVMSG, sys_recvmsg_handler);
    syscall__reg(SYS_SHUTDOWN, sys_shutdown_handler);
    syscall__reg(SYS_SETSOCKOPT, sys_setsockopt_handler);
    syscall__reg(SYS_GETSOCKOPT, sys_getsockopt_handler);
    syscall__reg(SYS_GETSOCKNAME, sys_getsockname_handler);
    syscall__reg(SYS_GETPEERNAME, sys_getpeername_handler);
    syscall__reg(SYS_GETGID, sys_getgid_handler);
    syscall__reg(SYS_GETEGID, sys_getegid_handler);
    syscall__reg(SYS_SETGID, sys_setgid_handler);
    syscall__reg(SYS_SETRESUID, sys_setresuid_handler);
    syscall__reg(SYS_SETRESGID, sys_setresgid_handler);
    syscall__reg(SYS_GETGROUPS, sys_getgroups_handler);
    syscall__reg(SYS_SETGROUPS, sys_setgroups_handler);
    syscall__reg(SYS_SETSID, sys_setsid_handler);
    syscall__reg(SYS_GETPGRP, sys_getpgrp_handler);
    syscall__reg(SYS_CHROOT, sys_chroot_handler);
    syscall__reg(SYS_SETPGID, sys_setpgid_handler);
    syscall__reg(SYS_GETPGID, sys_getpgid_handler);
    syscall__reg(SYS_MOUNT, sys_mount_handler);
    syscall__reg(SYS_UMOUNT, sys_umount_handler);
    syscall__reg(SYS_THREAD_CREATE, sys_thread_create_handler);
    syscall__reg(SYS_THREAD_EXIT, sys_thread_exit_handler);
    syscall__reg(SYS_FUTEX, sys_futex_handler);
    syscall__reg(SYS_GETTID, sys_gettid_handler);
    syscall__reg(SYS_SET_TLS, sys_set_tls_handler);
    syscall__reg(SYS_LINK, sys_link_handler);
    syscall__reg(SYS_SYMLINK, sys_symlink_handler);
    syscall__reg(SYS_READLINK, sys_readlink_handler);
    syscall__reg(SYS_LSTAT, sys_lstat_handler);
    syscall__reg(SYS_POSIX_CTRL, sys_posix_ctrl_handler);
    syscall__reg(SYS_TGKILL, sys_tgkill_handler);
    syscall__reg(SYS_SIGPENDING, sys_sigpending_handler);
    syscall__reg(SYS_FLOCK, sys_flock_handler);
    syscall__reg(SYS_EVENTFD, sys_eventfd_handler);
    syscall__reg(SYS_TIMERFD_CREATE, sys_timerfd_create_handler);
    syscall__reg(SYS_TIMERFD_SETTIME, sys_timerfd_settime_handler);
    syscall__reg(SYS_TIMERFD_GETTIME, sys_timerfd_gettime_handler);
    syscall__reg(SYS_EPOLL_CREATE, sys_epoll_create_handler);
    syscall__reg(SYS_EPOLL_CTL, sys_epoll_ctl_handler);
    syscall__reg(SYS_EPOLL_WAIT, sys_epoll_wait_handler);
    syscall__reg(SYS_DUP3, sys_dup3_handler);
    syscall__reg(SYS_PIPE2, sys_pipe2_handler);
    syscall__reg(SYS_ACCEPT4, sys_accept4_handler);
    syscall__reg(SYS_SETITIMER, sys_setitimer_handler);
    syscall__reg(SYS_GETITIMER, sys_getitimer_handler);
    syscall__reg(SYS_PREAD, sys_pread_handler);
    syscall__reg(SYS_PWRITE, sys_pwrite_handler);
    syscall__reg(SYS_LCHOWN, sys_lchown_handler);
    syscall__reg(SYS_FDPATH, sys_fdpath_handler);
    syscall__reg(SYS_READDIR_OFF, sys_readdir_off_handler);
    syscall__reg(SYS_MADVISE, sys_madvise_handler);
    syscall__reg(SYS_MREMAP, sys_mremap_handler);
    syscall__reg(SYS_TIN_HANDLE_CLOSE, sys_tin__handle_close);
    syscall__reg(SYS_TIN_HANDLE_DUP, sys_tin__handle_dup);
    syscall__reg(SYS_TIN_HANDLE_INFO, sys_tin__handle_info);
    syscall__reg(SYS_TIN_EVENT_CREATE, sys_tin__event_create);
    syscall__reg(SYS_TIN_EVENT_SIGNAL, sys_tin__event_signal);
    syscall__reg(SYS_TIN_IO_READ, sys_tin__io_read);
    syscall__reg(SYS_TIN_IO_WRITE, sys_tin__io_write);
    syscall__reg(SYS_TIN_IO_PREAD, sys_tin__io_pread);
    syscall__reg(SYS_TIN_IO_PWRITE, sys_tin__io_pwrite);
    syscall__reg(SYS_TIN_PIPE_CREATE, sys_tin__pipe_create);
    syscall__reg(SYS_TIN_FS_OPEN, sys_tin__fs_open);
    syscall__reg(SYS_TIN_FS_STAT, sys_tin__fs_stat);
    syscall__reg(SYS_TIN_FS_READDIR, sys_tin__fs_readdir);
    syscall__reg(SYS_TIN_FS_MKDIR, sys_tin__fs_mkdir);
    syscall__reg(SYS_TIN_FS_UNLINK, sys_tin__fs_unlink);
    syscall__reg(SYS_TIN_FS_RENAME, sys_tin__fs_rename);
    syscall__reg(SYS_TIN_FS_LINK, sys_tin__fs_link);
    syscall__reg(SYS_TIN_FS_SYMLINK, sys_tin__fs_symlink);
    syscall__reg(SYS_TIN_FS_READLINK, sys_tin__fs_readlink);
    syscall__reg(SYS_TIN_FS_TRUNCATE, sys_tin__fs_truncate);
    syscall__reg(SYS_TIN_FS_SYNC, sys_tin__fs_sync);
    syscall__reg(SYS_TIN_FS_CHMOD, sys_tin__fs_chmod);
    syscall__reg(SYS_TIN_FS_CHOWN, sys_tin__fs_chown);
    syscall__reg(SYS_TIN_FS_CHFLAGS, sys_tin__fs_chflags);
    syscall__reg(SYS_TIN_FS_STATVFS, sys_tin__fs_statvfs);
    syscall__reg(SYS_TIN_SYS_MOUNT, sys_tin__sys_mount);
    syscall__reg(SYS_TIN_SYS_UMOUNT, sys_tin__sys_umount);
    syscall__reg(SYS_TIN_CON_GET_MODE, sys_tin__con_get_mode);
    syscall__reg(SYS_TIN_CON_SET_MODE, sys_tin__con_set_mode);
    syscall__reg(SYS_TIN_CON_GET_SIZE, sys_tin__con_get_size);
    syscall__reg(SYS_TIN_WAIT, sys_tin__wait);
    syscall__reg(SYS_TIN_EVENT_RESET, sys_tin__event_reset);
    syscall__reg(SYS_TIN_TIMER_CREATE, sys_tin__timer_create);
    syscall__reg(SYS_TIN_TIMER_SET, sys_tin__timer_set);
    syscall__reg(SYS_TIN_CHAN_CREATE, sys_tin__chan_create);
    syscall__reg(SYS_TIN_CHAN_SEND, sys_tin__chan_send);
    syscall__reg(SYS_TIN_CHAN_RECV, sys_tin__chan_recv);
    syscall__reg(SYS_TIN_STARTINFO, sys_tin__startinfo);
    syscall__reg(SYS_TIN_PROC_SPAWN, sys_tin__proc_spawn);
    syscall__reg(SYS_TIN_PROC_EXIT, sys_tin__proc_exit);
    syscall__reg(SYS_TIN_PROC_EXIT_CODE, sys_tin__proc_exit_code);
    syscall__reg(SYS_TIN_PROC_KILL, sys_tin__proc_kill);
    syscall__reg(SYS_TIN_PROC_SELF, sys_tin__proc_self);
    syscall__reg(SYS_TIN_PROC_LIST, sys_tin__proc_list);
    syscall__reg(SYS_TIN_THREAD_CREATE, sys_tin__thread_create);
    syscall__reg(SYS_TIN_SANDBOX_APPLY, sys_tin__sandbox_apply);
    syscall__reg(SYS_TIN_RAND_FILL, sys_tin__rand_fill);
    syscall__reg(SYS_TIN_BLK_ENUM, sys_tin__blk_enum);
    syscall__reg(SYS_TIN_BLK_OPEN, sys_tin__blk_open);
    syscall__reg(SYS_TIN_BLK_SUBVIEW, sys_tin__blk_subview);
    syscall__reg(SYS_TIN_BLK_INFO, sys_tin__blk_info);
    syscall__reg(SYS_TIN_BLK_READ, sys_tin__blk_read);
    syscall__reg(SYS_TIN_BLK_WRITE, sys_tin__blk_write);
    syscall__reg(SYS_TIN_BLK_FLUSH, sys_tin__blk_flush);
    syscall__reg(SYS_TIN_BLK_RESCAN, sys_tin__blk_rescan);
    syscall__reg(SYS_TIN_NET_TCP_LISTEN, sys_tin__net_tcp_listen);
    syscall__reg(SYS_TIN_NET_TCP_ACCEPT, sys_tin__net_tcp_accept);
    syscall__reg(SYS_TIN_NET_TCP_CONNECT, sys_tin__net_tcp_connect);
    syscall__reg(SYS_TIN_NET_UDP_OPEN, sys_tin__net_udp_open);
    syscall__reg(SYS_TIN_NET_UDP_SENDTO, sys_tin__net_udp_sendto);
    syscall__reg(SYS_TIN_NET_UDP_RECVFROM, sys_tin__net_udp_recvfrom);
    syscall__reg(SYS_TIN_MEM_MAP, sys_tin__mem_map);
    syscall__reg(SYS_TIN_MEM_UNMAP, sys_tin__mem_unmap);
    syscall__reg(SYS_TIN_MEM_PROTECT, sys_tin__mem_protect);
    syscall__reg(SYS_TIN_SHM_CREATE, sys_tin__shm_create);
    syscall__reg(SYS_TIN_SHM_SEAL, sys_tin__shm_seal);
    syscall__reg(SYS_TIN_FUTEX_WAIT, sys_tin__futex_wait);
    syscall__reg(SYS_TIN_FUTEX_WAKE, sys_tin__futex_wake);
    syscall__reg(SYS_TIN_SYS_INFO, sys_tin__sys_info);
    syscall__reg(SYS_TIN_PROC_SIGNAL, sys_tin__proc_signal);
    syscall__init_core();
}
u64 sys_getppid_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return cur_task ? (u64)cur_task->ppid_ : 0;
}
u64 sys_getcpu_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return (u64)smp__fetch_cpu_id();
}
void syscall__init_cpu(int cpu_id)
{
    u64 efer = rdmsr(MSR_EFER);
    efer |= 1ULL;
    wrmsr(MSR_EFER, efer);
    u64 star = ((u64)0x1B << 48) | ((u64)0x08 << 32);
    wrmsr(MSR_STAR, star);
    wrmsr(MSR_LSTAR, (u64)syscall_entry);
    wrmsr(MSR_FMASK, 0x47700ULL);
    struct per_cpu *my_cpu = smp__fetch_cpu(cpu_id);
    if (my_cpu)
    {
        wrmsr(0xC0000101U, (u64)my_cpu);
        wrmsr(0xC0000102U, 0);
    }
}
void syscall__init_core(void)
{
    syscall__init_cpu(smp__fetch_cpu_id());
}
static bool is_posix_subsys_syscall(u64 sys_num)
{
    if (sys_num >= 160)
        return false;
    switch (sys_num)
    {
    case SYS_EXIT:
    case SYS_SIGRETURN:
    case SYS_THREAD_EXIT:
    case SYS_SET_TLS:
        return false;
    default:
        return true;
    }
}
static void posix__abort_disallowed(struct task *task, u64 sys_num)
{
    serial__puts("\nposix: disallowed POSIX API '");
    serial__puts(task->cmdline_);
    serial__puts("' (PID ");
    serial__put_dec(task->pid_);
    serial__puts(") syscall #");
    serial__put_dec(sys_num);
    serial__puts(" (not in [omission_zone])\n");
    task__terminate_cur(128 + 9, 9);
}
u64 syscall__dispatch(u64 sys_num, u64 arg1, u64 arg2, u64 arg3, u64 arg4, u64 *frame)
{
    (void)arg4;
    if (cur_task)
    {
        if (cur_task->state_ == _task_dead)
            task__terminate_cur(cur_task->exit_code_, cur_task->exit_signal_);
        cur_task->syscall_frame_ = frame;
        cur_task->last_syscall_num_ = sys_num;
        cur_task->syscall_restartable_ =
            (sys_num == SYS_READ || sys_num == SYS_WRITE ||
             sys_num == SYS_WAITPID || sys_num == SYS_ACCEPT ||
             sys_num == SYS_ACCEPT4 ||
             sys_num == SYS_CONNECT || sys_num == SYS_RECVFROM ||
             sys_num == SYS_SENDTO || sys_num == SYS_SENDMSG ||
             sys_num == SYS_RECVMSG);
    }
    __asm__ __volatile__("sti" ::: "memory");
    u64 ret = (u64)-err_nosys;
    if (!is_pledge_ok(cur_task, sys_num) ||
        (sys_num == SYS_IOCTL && !is_ioctl_pledge_ok(cur_task, arg2)))
    {
        if (cur_task && cur_task->state_ == _task_dead)
            task__terminate_cur(128 + 9, 9);
        ret = (u64)-err_perm;
    }
    else if (is_posix_subsys_syscall(sys_num) && posix__check_perm(cur_task) != 0)
    {
        if (cur_task)
            posix__abort_disallowed(cur_task, sys_num);
        ret = (u64)-err_perm;
    }
    else if (sys_num < 256 && syscall_handlers__[sys_num])
    {
        ret = syscall_handlers__[sys_num](arg1, arg2, arg3);
        if (cur_task && cur_task->state_ == _task_dead)
            task__terminate_cur(cur_task->exit_code_, cur_task->exit_signal_);
    }
    __asm__ __volatile__("cli" ::: "memory");
    if (cur_task)
        cur_task->syscall_frame_ = 0;
    return ret;
}

// end