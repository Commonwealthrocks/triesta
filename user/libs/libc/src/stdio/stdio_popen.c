// stdio_popen.c
// last updated: 26/12/2026
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <triesta_types.h>
#include <unistd.h>
#define MAX_POPEN_PROCS 512
static pthread_mutex_t popen_lock__ = PTHREAD_MUTEX_INITIALIZER;
static struct
{
    FILE *fp_;
    int pid_;
    int fd_;
} popen_procs__[MAX_POPEN_PROCS];
FILE *popen(const char *command, const char *type)
{
    if (!command || !type || (type[0] != 'r' && type[0] != 'w'))
    {
        errno = EINVAL;
        return NULL;
    }
    int pfd[2];
    if (pipe2(pfd, O_CLOEXEC) != 0)
        return NULL;
    pthread_mutex_lock(&popen_lock__);
    int slot = -1;
    for (int i = 0; i < MAX_POPEN_PROCS; i++)
    {
        if (!popen_procs__[i].fp_ && popen_procs__[i].pid_ == 0)
        {
            slot = i;
            break;
        }
    }
    if (slot < 0)
    {
        pthread_mutex_unlock(&popen_lock__);
        close(pfd[0]);
        close(pfd[1]);
        errno = EMFILE;
        return NULL;
    }
    int pid = fork();
    if (pid < 0)
    {
        pthread_mutex_unlock(&popen_lock__);
        close(pfd[0]);
        close(pfd[1]);
        return NULL;
    }
    if (pid == 0)
    {
        for (int i = 0; i < MAX_POPEN_PROCS; i++)
        {
            if (popen_procs__[i].fp_ && popen_procs__[i].fd_ >= 0 && popen_procs__[i].fd_ != pfd[0] && popen_procs__[i].fd_ != pfd[1])
                close(popen_procs__[i].fd_);
        }
        if (type[0] == 'r')
            dup2(pfd[1], 1);
        else
            dup2(pfd[0], 0);
        close(pfd[0]);
        close(pfd[1]);
        const char *sh = (access("/bin/sh", X_OK) == 0) ? "/bin/sh" : "/System/shell.elf";
        char *c_argv[] = {(char *)sh, "-c", (char *)command, NULL};
        execve(sh, c_argv, environ);
        _exit(127);
    }
    int parent_fd = (type[0] == 'r') ? pfd[0] : pfd[1];
    int unused_fd = (type[0] == 'r') ? pfd[1] : pfd[0];
    close(unused_fd);
    FILE *fp = fdopen(parent_fd, (type[0] == 'r') ? "r" : "w");
    if (!fp)
    {
        pthread_mutex_unlock(&popen_lock__);
        close(parent_fd);
        while (waitpid(pid, NULL, 0) < 0 && errno == EINTR)
        {
            // do_nathan()
        }
        return NULL;
    }
    popen_procs__[slot].fp_ = fp;
    popen_procs__[slot].pid_ = pid;
    popen_procs__[slot].fd_ = parent_fd;
    pthread_mutex_unlock(&popen_lock__);
    return fp;
}
int pclose(FILE *stream)
{
    if (!stream)
    {
        errno = EINVAL;
        return -1;
    }
    int pid = -1;
    pthread_mutex_lock(&popen_lock__);
    for (int i = 0; i < MAX_POPEN_PROCS; i++)
    {
        if (popen_procs__[i].fp_ == stream)
        {
            pid = popen_procs__[i].pid_;
            popen_procs__[i].fp_ = NULL;
            popen_procs__[i].pid_ = 0;
            popen_procs__[i].fd_ = -1;
            break;
        }
    }
    pthread_mutex_unlock(&popen_lock__);
    fclose(stream);
    if (pid < 0)
    {
        errno = ECHILD;
        return -1;
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0)
    {
        if (errno != EINTR)
            return -1;
    }
    return status;
}

// end