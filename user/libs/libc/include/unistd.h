// unistd.h
// last updated: 27/12/2026
#pragma once
#define _POSIX_VERSION 200809L
#define _POSIX_THREADS 200809L
#define _POSIX_TIMERS 200809L
#define _POSIX_MONOTONIC_CLOCK 200809L
#define _POSIX_THREAD_SAFE_FUNCTIONS 200809L
#ifndef _POSIX_VDISABLE
#define _POSIX_VDISABLE 0
#endif
#include <stdint.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <sys/select.h>
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif
#define _SC_ARG_MAX 0
#define _SC_CHILD_MAX 1
#define _SC_CLK_TCK 2
#define _SC_NGROUPS_MAX 3
#define _SC_OPEN_MAX 4
#define _SC_PAGESIZE 30
#define _SC_PAGE_SIZE _SC_PAGESIZE
#define _SC_LINE_MAX 43
#define _SC_IOV_MAX 60
#define _SC_GETGR_R_SIZE_MAX 69
#define _SC_GETPW_R_SIZE_MAX 70
#define _SC_LOGIN_NAME_MAX 71
#define _SC_TTY_NAME_MAX 72
#define _SC_NPROCESSORS_CONF 83
#define _SC_NPROCESSORS_ONLN 84
#define _SC_SYMLOOP_MAX 173
#define _SC_HOST_NAME_MAX 180
#define _PC_LINK_MAX 0
#define _PC_MAX_CANON 1
#define _PC_MAX_INPUT 2
#define _PC_NAME_MAX 3
#define _PC_PATH_MAX 4
#define _PC_PIPE_BUF 5
#ifdef __cplusplus
extern "C"
{
#endif
    int exec(const char *path);
    int exec2(const char *path, const char *args);
    int spawn(const char *path, const char *args);
    ssize_t read(int fd, void *buf, size_t count);
    ssize_t write(int fd, const void *buf, size_t count);
    int fsync(int fd);
    int link(const char *oldpath, const char *newpath);
    int symlink(const char *target, const char *linkpath);
    ssize_t readlink(const char *pathname, char *buf, size_t bufsiz);
    char *crypt(const char *phrase, const char *setting);
    int open(const char *path, int flags, ...);
    int close(int fd);
    int dup2(int oldfd, int newfd);
    int pipe(int fds[2]);
    int chdir(const char *path);
    int fchdir(int fd);
    char *getcwd(char *buf, int size);
    char *__triesta_getcwd_win(char *buf, int size);
    void *sbrk(long long increment);
    int unlink(const char *path);
    int unlinkat(int dirfd, const char *pathname, int flags);
    int linkat(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, int flags);
    int symlinkat(const char *target, int newdirfd, const char *linkpath);
    int rename(const char *old_path, const char *new_path);
    int execve(const char *path, char *const argv[], char *const envp[]);
    int execv(const char *path, char *const argv[]);
    int execvp(const char *file, char *const argv[]);
    int execl(const char *path, const char *arg, ...);
    int execlp(const char *file, const char *arg, ...);
    extern char **environ;
    int fchown(int fd, uid_t owner, gid_t group);
    int gethostname(char *name, size_t len);
    int dup(int oldfd);
    long long lseek(int fd, long long offset, int whence);
    ssize_t pread(int fd, void *buf, size_t count, off_t offset);
    ssize_t pwrite(int fd, const void *buf, size_t count, off_t offset);
    int lchown(const char *path, uid_t owner, gid_t group);
    int rmdir(const char *path);
    int ftruncate(int fd, unsigned long long length);
    int truncate(const char *path, off_t length);
    void sync(void);
    int fsync(int fd);
    int fdatasync(int fd);
    int stat(const char *path, struct stat *st);
    unsigned long long uptime(void);
    unsigned int sleep(unsigned int seconds);
    int usleep(useconds_t usec);
    int pause(void);
    unsigned int alarm(unsigned int seconds);
    useconds_t ualarm(useconds_t usecs, useconds_t interval);
    void yield(void);
    void sysinfo(unsigned int *info); // info must be array of 3 ints; [uptime_ticks, total_mb, free_mb]
    int getentropy(void *buf, size_t len);
    int getmac(unsigned char *mac_out);
    int isatty(int fd);
    char *ttyname(int fd);
    int ttyname_r(int fd, char *buf, size_t buflen);
    int kill(int pid, int sig);
    uid_t getuid(void);
    uid_t geteuid(void);
    int setuid(uid_t uid);
    int setuser(int uid, const char *username);
    int getusername(char *buf, int size);
    char *getlogin(void);
    int getlogin_r(char *buf, size_t bufsize);
    void _exit(int status) __attribute__((__noreturn__));
    int getpid(void);
    int getppid(void);
    int sched_getcpu(void);
    int fork(void);
    int vfork(void);
    int poweroff(void);
    int reboot(void);
    long sysconf(int name);
    long pathconf(const char *path, int name);
    long fpathconf(int fd, int name);
    int getpagesize(void);
#ifndef WNOHANG
#define WNOHANG 1
#endif
    int waitpid(int pid, int *status, int options);
    int ioctl(int fd, unsigned long request, ...);
    int pledge(const char *promises, const char *execpromises);
    int unveil(const char *path, const char *permissions);
    gid_t getgid(void);
    gid_t getegid(void);
    int setgid(gid_t gid);
    int seteuid(uid_t euid);
    int setegid(gid_t egid);
    int setreuid(uid_t ruid, uid_t euid);
    int setregid(gid_t rgid, gid_t egid);
    int setresuid(uid_t ruid, uid_t euid, uid_t suid);
    int setresgid(gid_t rgid, gid_t egid, gid_t sgid);
    int getgroups(int size, gid_t list[]);
    int setgroups(size_t size, const gid_t *list);
    pid_t setsid(void);
    pid_t getpgrp(void);
    int setpgid(pid_t pid, pid_t pgid);
    pid_t getpgid(pid_t pid);
    int chroot(const char *path);
    int pipe2(int pipefd[2], int flags);
    int dup3(int oldfd, int newfd, int flags);
    int daemon(int nochdir, int noclose);
    int tcsetpgrp(int fd, pid_t pgrp);
    pid_t tcgetpgrp(int fd);
#define R_OK 4
#define W_OK 2
#define X_OK 1
#define F_OK 0
#define F_ULOCK 0
#define F_LOCK 1
#define F_TLOCK 2
#define F_TEST 3
    int access(const char *pathname, int mode);
    int lockf(int fd, int cmd, off_t len);
    struct tin_dirent
    {
        char name[256];
        unsigned int size;
        unsigned char is_dir;
    };
    int triesta_readdir(const char *path, struct tin_dirent *entries, int max_entries);
    int triesta_readdir_off(const char *path, unsigned long long offset, struct tin_dirent *entries, int max_entries);
#ifdef __cplusplus
}
#endif

// end