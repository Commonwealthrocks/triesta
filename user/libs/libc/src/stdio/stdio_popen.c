// stdio_popen.c
// last updated: 29/11/2026
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <sys/wait.h>
#include <triesta_types.h>
#define MAX_POPEN_PROCS 64
static struct
{
    FILE *fp_;
    int pid_;
} popen_procs__[MAX_POPEN_PROCS];
FILE *popen(const char *command, const char *type)
{
    if (!command || !type || (type[0] != 'r' && type[0] != 'w'))
    {
        errno = EINVAL;
        return NULL;
    }
    int slot = -1;
    for (int i = 0; i < MAX_POPEN_PROCS; i++)
    {
        if (!popen_procs__[i].fp_)
        {
            slot = i;
            break;
        }
    }
    if (slot < 0)
    {
        errno = EMFILE;
        return NULL;
    }
    int pfd[2];
    if (pipe(pfd) != 0)
        return NULL;
    int pid = fork();
    if (pid < 0)
    {
        close(pfd[0]);
        close(pfd[1]);
        return NULL;
    }
    if (pid == 0)
    {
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
        close(parent_fd);
        while (waitpid(pid, NULL, 0) < 0 && errno == EINTR)
        {
        }
        return NULL;
    }
    popen_procs__[slot].fp_ = fp;
    popen_procs__[slot].pid_ = pid;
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
    for (int i = 0; i < MAX_POPEN_PROCS; i++)
    {
        if (popen_procs__[i].fp_ == stream)
        {
            pid = popen_procs__[i].pid_;
            popen_procs__[i].fp_ = NULL;
            popen_procs__[i].pid_ = 0;
            break;
        }
    }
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