// wait.h
// last updated: 17/11/2026
#pragma once
#define WNOHANG   1
#define WUNTRACED 2
#define WIFEXITED(s)   (((s) & 0x7f) == 0)
#define WEXITSTATUS(s) (((s) & 0xff00) >> 8)
#define WIFSIGNALED(s) (((signed char)(((s) & 0x7f) + 1) >> 1) > 0)
#define WTERMSIG(s)    ((s) & 0x7f)
#define WIFSTOPPED(s)  (((s) & 0xff) == 0x7f)
#define WSTOPSIG(s)    WEXITSTATUS(s)
#ifdef __cplusplus
extern "C" {
#endif
int waitpid(int pid, int* status, int options);
int wait(int* status);
#ifdef __cplusplus
}
#endif

// end