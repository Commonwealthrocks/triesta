// spawn.c
// last updated: 26/12/2026
#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
enum spawn_act_kind
{
    _act_open = 1,
    _act_close,
    _act_dup2,
    _act_chdir
};
int posix_spawnattr_init(posix_spawnattr_t *attr)
{
    if (!attr)
        return EINVAL;
    memset(attr, 0, sizeof(*attr));
    return 0;
}
int posix_spawnattr_destroy(posix_spawnattr_t *attr)
{
    return attr ? 0 : EINVAL;
}
int posix_spawnattr_getflags(const posix_spawnattr_t *attr, short *flags)
{
    if (!attr || !flags)
        return EINVAL;
    *flags = attr->flags_;
    return 0;
}
int posix_spawnattr_setflags(posix_spawnattr_t *attr, short flags)
{
    if (!attr)
        return EINVAL;
    attr->flags_ = flags;
    return 0;
}
int posix_spawnattr_getpgroup(const posix_spawnattr_t *attr, pid_t *pgroup)
{
    if (!attr || !pgroup)
        return EINVAL;
    *pgroup = attr->pgroup_;
    return 0;
}
int posix_spawnattr_setpgroup(posix_spawnattr_t *attr, pid_t pgroup)
{
    if (!attr)
        return EINVAL;
    attr->pgroup_ = pgroup;
    return 0;
}
int posix_spawnattr_getsigdefault(const posix_spawnattr_t *attr, sigset_t *sigdefault)
{
    if (!attr || !sigdefault)
        return EINVAL;
    *sigdefault = attr->sd_;
    return 0;
}
int posix_spawnattr_setsigdefault(posix_spawnattr_t *attr, const sigset_t *sigdefault)
{
    if (!attr || !sigdefault)
        return EINVAL;
    attr->sd_ = *sigdefault;
    return 0;
}
int posix_spawnattr_getsigmask(const posix_spawnattr_t *attr, sigset_t *sigmask)
{
    if (!attr || !sigmask)
        return EINVAL;
    *sigmask = attr->sm_;
    return 0;
}
int posix_spawnattr_setsigmask(posix_spawnattr_t *attr, const sigset_t *sigmask)
{
    if (!attr || !sigmask)
        return EINVAL;
    attr->sm_ = *sigmask;
    return 0;
}
int posix_spawn_file_actions_init(posix_spawn_file_actions_t *fa)
{
    if (!fa)
        return EINVAL;
    memset(fa, 0, sizeof(*fa));
    return 0;
}
int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *fa)
{
    if (!fa)
        return EINVAL;
    if (fa->acts_)
    {
        for (int i = 0; i < fa->count_; i++)
            free(fa->acts_[i].path_);
        free(fa->acts_);
        fa->acts_ = NULL;
    }
    fa->count_ = 0;
    fa->cap_ = 0;
    return 0;
}
static int spawn__add_act(posix_spawn_file_actions_t *fa, const struct __triesta_spawn_action *act)
{
    if (!fa)
        return EINVAL;
    if (fa->count_ >= fa->cap_)
    {
        int ncap = fa->cap_ ? (fa->cap_ * 2) : 16;
        struct __triesta_spawn_action *na = (struct __triesta_spawn_action *)realloc(fa->acts_, (size_t)ncap * sizeof(struct __triesta_spawn_action));
        if (!na)
            return ENOMEM;
        fa->acts_ = na;
        fa->cap_ = ncap;
    }
    fa->acts_[fa->count_++] = *act;
    return 0;
}
int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *fa, int fildes, const char *path, int oflag, mode_t mode)
{
    if (!fa || !path || fildes < 0)
        return EINVAL;
    size_t plen = strlen(path) + 1;
    char *pdup = (char *)malloc(plen);
    if (!pdup)
        return ENOMEM;
    memcpy(pdup, path, plen);
    struct __triesta_spawn_action a;
    memset(&a, 0, sizeof(a));
    a.type_ = _act_open;
    a.fd_ = fildes;
    a.oflag_ = oflag;
    a.mode_ = mode;
    a.path_ = pdup;
    int rc = spawn__add_act(fa, &a);
    if (rc != 0)
        free(pdup);
    return rc;
}
int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *fa, int fildes)
{
    if (!fa || fildes < 0)
        return EINVAL;
    struct __triesta_spawn_action a;
    memset(&a, 0, sizeof(a));
    a.type_ = _act_close;
    a.fd_ = fildes;
    return spawn__add_act(fa, &a);
}
int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *fa, int fildes, int newfildes)
{
    if (!fa || fildes < 0 || newfildes < 0)
        return EINVAL;
    struct __triesta_spawn_action a;
    memset(&a, 0, sizeof(a));
    a.type_ = _act_dup2;
    a.fd_ = fildes;
    a.newfd_ = newfildes;
    return spawn__add_act(fa, &a);
}
int posix_spawn_file_actions_addchdir_np(posix_spawn_file_actions_t *fa, const char *path)
{
    if (!fa || !path)
        return EINVAL;
    size_t plen = strlen(path) + 1;
    char *pdup = (char *)malloc(plen);
    if (!pdup)
        return ENOMEM;
    memcpy(pdup, path, plen);
    struct __triesta_spawn_action a;
    memset(&a, 0, sizeof(a));
    a.type_ = _act_chdir;
    a.path_ = pdup;
    int rc = spawn__add_act(fa, &a);
    if (rc != 0)
        free(pdup);
    return rc;
}
static int spawn_common(pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *attrp, char *const argv[], char *const envp[], bool use_path)
{
    if (!path || !argv)
        return EINVAL;
    int err_pipe[2];
    if (pipe(err_pipe) != 0)
        return errno ? errno : EAGAIN;
    int hi_r = fcntl(err_pipe[0], F_DUPFD_CLOEXEC, 200);
    if (hi_r >= 0)
    {
        close(err_pipe[0]);
        err_pipe[0] = hi_r;
    }
    else
        fcntl(err_pipe[0], F_SETFD, FD_CLOEXEC);
    int hi_w = fcntl(err_pipe[1], F_DUPFD_CLOEXEC, 200);
    if (hi_w >= 0)
    {
        close(err_pipe[1]);
        err_pipe[1] = hi_w;
    }
    else
        fcntl(err_pipe[1], F_SETFD, FD_CLOEXEC);
    int child = fork();
    if (child < 0)
    {
        int e = errno ? errno : EAGAIN;
        close(err_pipe[0]);
        close(err_pipe[1]);
        return e;
    }
    if (child == 0)
    {
        close(err_pipe[0]);
        if (attrp)
        {
            if (attrp->flags_ & POSIX_SPAWN_SETSID)
                setsid();
            if (attrp->flags_ & POSIX_SPAWN_SETPGROUP)
                setpgid(0, attrp->pgroup_);
            if (attrp->flags_ & POSIX_SPAWN_SETSIGMASK)
                sigprocmask(SIG_SETMASK, &attrp->sm_, NULL);
            if (attrp->flags_ & POSIX_SPAWN_RESETIDS)
            {
                setgid(getgid());
                setuid(getuid());
            }
        }
        if (fa)
        {
            for (int i = 0; i < fa->count_; i++)
            {
                const struct __triesta_spawn_action *a = &fa->acts_[i];
                if (a->type_ == _act_open)
                {
                    int ofd = open(a->path_, a->oflag_, a->mode_);
                    if (ofd < 0)
                        goto child_err;
                    if (ofd != a->fd_)
                    {
                        if (dup2(ofd, a->fd_) < 0)
                            goto child_err;
                        close(ofd);
                    }
                }
                else if (a->type_ == _act_close)
                {
                    close(a->fd_);
                }
                else if (a->type_ == _act_dup2)
                {
                    if (dup2(a->fd_, a->newfd_) < 0)
                        goto child_err;
                }
                else if (a->type_ == _act_chdir)
                {
                    if (chdir(a->path_) != 0)
                        goto child_err;
                }
            }
        }
        if (use_path && !strchr(path, '/') && !strchr(path, '\\'))
            execvp(path, argv);
        else
            execve(path, argv, envp ? envp : environ);
    child_err:
        int ce = errno ? errno : ENOENT;
        write(err_pipe[1], &ce, sizeof(ce));
        close(err_pipe[1]);
        _exit(127);
    }
    close(err_pipe[1]);
    int child_err = 0;
    ssize_t n = read(err_pipe[0], &child_err, sizeof(child_err));
    close(err_pipe[0]);
    if (n == (ssize_t)sizeof(child_err) && child_err != 0)
    {
        waitpid(child, NULL, 0);
        return child_err;
    }
    if (pid)
        *pid = child;
    return 0;
}
int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *file_actions, const posix_spawnattr_t *attrp, char *const argv[], char *const envp[])
{
    return spawn_common(pid, path, file_actions, attrp, argv, envp, false);
}
int posix_spawnp(pid_t *pid, const char *file, const posix_spawn_file_actions_t *file_actions, const posix_spawnattr_t *attrp, char *const argv[], char *const envp[])
{
    return spawn_common(pid, file, file_actions, attrp, argv, envp, true);
}

// end