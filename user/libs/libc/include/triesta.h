// triesta.h
// last updated: 26/12/2026
#pragma once
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <triesta_types.h>
#include <unistd.h>
#ifdef __cplusplus
extern "C"
{
#endif
    static inline void tin_exit(int status)
    {
        exit(status);
    }
    static inline int tin_exec(const char *path, const char *args)
    {
        if (args)
            return exec2(path, args);
        return exec(path);
    }
    int getargs(char *buf, int size);
    static inline int tin_getargs(char *buf, int size)
    {
        return getargs(buf, size);
    }
    static inline u32 tin_sleep(u32 ms)
    {
        syscall1(SYS_SLEEP, (i64)ms);
        return 0;
    }
    static inline void tin_yield(void)
    {
        yield();
    }
    static inline void *tin_sbrk(i64 increment)
    {
        return sbrk(increment);
    }
    static inline int tin_fs_open(const char *path, int flags)
    {
        return open(path, flags);
    }
    static inline int tin_fs_read(int fd, void *buf, int count)
    {
        return read(fd, (char *)buf, count);
    }
    static inline int tin_fs_write(int fd, const void *buf, int count)
    {
        return write(fd, buf, count);
    }
    static inline int tin_fs_close(int fd)
    {
        return close(fd);
    }
    static inline int tin_fs_readdir(const char *path, struct tin_dirent *out_entries, int max_entries)
    {
        return triesta_readdir(path, out_entries, max_entries);
    }
    static inline int tin_fs_chdir(const char *path)
    {
        return chdir(path);
    }
    static inline char *tin_fs_getcwd(char *out_buf, int size)
    {
        return __triesta_getcwd_win(out_buf, size);
    }
    static inline int tin_fs_mkdir(const char *path)
    {
        return mkdir(path, 0755);
    }
    static inline int tin_fs_unlink(const char *path)
    {
        return unlink(path);
    }
    static inline int tin_fs_rename(const char *old_path, const char *new_path)
    {
        return rename(old_path, new_path);
    }
    static inline int tin_fs_stat(const char *path, struct stat *out_st)
    {
        return stat(path, out_st);
    }
    static inline int tin_fs_dup2(int oldfd, int newfd)
    {
        return dup2(oldfd, newfd);
    }
    static inline int tin_fs_pipe(int out_fds[2])
    {
        return pipe(out_fds);
    }
    static inline int tin_fs_isatty(int fd)
    {
        return isatty(fd);
    }
    static inline int tin_fs_chmod(const char *path, mode_t mode)
    {
        return chmod(path, mode);
    }
    static inline int tin_fs_chown(const char *path, uid_t owner, gid_t group)
    {
        return chown(path, owner, group);
    }
    static inline int tin_fs_access(const char *path, int mode)
    {
        return access(path, mode);
    }
    static inline int tin_net_dns_resolve(const char *hostname, u32 *out_ip)
    {
        return (int)syscall2(SYS_DNS_RESOLVE, (i64)hostname, (i64)out_ip);
    }
    static inline i64 tin_net_tcp_connect(u32 dest_ip, u16 dest_port)
    {
        return tcp_connect(dest_ip, dest_port);
    }
    static inline i64 tin_net_tcp_send(i64 sock, const void *data, u16 len)
    {
        return tcp_send(sock, data, len);
    }
    static inline i64 tin_net_tcp_recv(i64 sock, void *buf, u16 max_len)
    {
        return tcp_recv(sock, buf, max_len);
    }
    static inline i64 tin_net_tcp_close(i64 sock)
    {
        return tcp_close(sock);
    }
    static inline i64 tin_net_tcp_status(i64 sock)
    {
        return tcp_status(sock);
    }
    static inline i64 tin_net_tcp_data_available(i64 sock)
    {
        return tcp_data_available(sock);
    }
    static inline i64 tin_net_udp_bind(u16 port)
    {
        return udp_bind(port);
    }
    static inline i64 tin_net_udp_recv(i64 sock_idx, void *buf, u16 max_len, u32 *out_src_ip, u16 *out_src_port)
    {
        return udp_recv(sock_idx, buf, max_len, out_src_ip, out_src_port);
    }
    static inline i64 tin_net_udp_send(u32 dest_ip, u16 dest_port, u16 src_port, const void *buf, u16 len)
    {
        return udp_send(dest_ip, dest_port, src_port, buf, len);
    }
    static inline void tin_net_udp_close(i64 sock_idx)
    {
        udp_close(sock_idx);
    }
    static inline void tin_net_poll(void)
    {
        net_poll();
    }
    static inline int tin_net_getmac(u8 *out_mac)
    {
        return getmac(out_mac);
    }
    static inline int tin_sec_getuid(void)
    {
        return getuid();
    }
    static inline int tin_sec_geteuid(void)
    {
        return geteuid();
    }
    static inline int tin_sec_setuid(int uid)
    {
        return setuid(uid);
    }
    static inline int tin_sec_setuser(int uid, const char *username)
    {
        return setuser(uid, username);
    }
    static inline int tin_sec_getusername(char *out_buf, int size)
    {
        return getusername(out_buf, size);
    }
    static inline int tin_sec_getrandom(void *buf, int len)
    {
        if (len < 0)
            return -1;
        return (int)getrandom(buf, (size_t)len, 0);
    }
    static inline int tin_sec_pledge(const char *promises, const char *execpromises)
    {
        return pledge(promises, execpromises);
    }
    static inline int tin_sec_unveil(const char *path, const char *permissions)
    {
        return unveil(path, permissions);
    }
    static inline int tin_sec_is_admin(void)
    {
        return geteuid() == 0 || getuid() == 0;
    }
    static inline void tin_sys_info(u32 *out_info)
    {
        sysinfo(out_info);
    }
    static inline u64 tin_sys_uptime(void)
    {
        return uptime();
    }
    static inline int tin_sys_kill(int pid, int sig)
    {
        return kill(pid, sig);
    }
    static inline sighandler_t tin_sys_signal(int signum, sighandler_t handler)
    {
        return signal(signum, handler);
    }
    static inline void *tin_sys_mmap(void *addr, u64 length, int prot, int flags, int fd, i64 offset)
    {
        return mmap(addr, length, prot, flags, fd, offset);
    }
    static inline int tin_sys_munmap(void *addr, u64 length)
    {
        return munmap(addr, length);
    }
    static inline int tin_sys_poll(struct pollfd *fds, unsigned long nfds, int timeout)
    {
        return poll(fds, nfds, timeout);
    }
#define TIN_PROFILE_ISOLATED 0
#define TIN_PROFILE_TEXT_PROCESSOR 1
#define TIN_PROFILE_FILE_EDITOR 2
#define TIN_PROFILE_NETWORK_CLIENT 3
#define TIN_PROFILE_NETWORK_SERVER 4
    int tin_file_read_all(const char *path, void **out_buf, size_t *out_size);
    int tin_file_write_all(const char *path, const void *data, size_t size);
    int tin_file_append(const char *path, const void *data, size_t size);
    int tin_legacy_path_resolve(const char *in_path, char *out_canonical, size_t max_len);
    static inline int tin_path_resolve(const char *in_path, char *out_canonical, size_t max_len)
    {
        return tin_legacy_path_resolve(in_path, out_canonical, max_len);
    }
    int tin_sandbox_apply(int profile_id, const char **allowed_paths, int path_count);
    int tin_tcp_connect_stream(const char *host_or_ip, u16 port);
    int tin_tcp_send_all(int fd, const void *buf, size_t len);
#define tin_open tin_fs_open
#define tin_read tin_fs_read
#define tin_write tin_fs_write
#define tin_close tin_fs_close
#define tin_readdir tin_fs_readdir
#define tin_chdir tin_fs_chdir
#define tin_getcwd tin_fs_getcwd
#define tin_mkdir tin_fs_mkdir
#define tin_unlink tin_fs_unlink
#define tin_rename tin_fs_rename
#define tin_stat tin_fs_stat
#define tin_dup2 tin_fs_dup2
#define tin_pipe tin_fs_pipe
#define tin_chmod tin_fs_chmod
#define tin_chown tin_fs_chown
#define tin_access tin_fs_access
#define tin_getuid tin_sec_getuid
#define tin_geteuid tin_sec_geteuid
#define tin_setuid tin_sec_setuid
#define tin_getuser tin_sec_getusername
#define tin_getusername tin_sec_getusername
#define tin_is_admin tin_sec_is_admin
#define tin_getrandom tin_sec_getrandom
#define tin_pledge tin_sec_pledge
#define tin_unveil tin_sec_unveil
#define tin_sysinfo tin_sys_info
#define tin_uptime tin_sys_uptime
#ifdef __cplusplus
}
#endif

// end