// kill.c
// last updated: 17/11/2026
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
int main(int argc, char **argv)
{
    if (argc < 2)
    {
        printf("Usage:\n");
        printf("  kill [-sig] <pid>\n");
        printf("  kill /pid <pid> [/f]\n\n");
        return 1;
    }
    int sig = SIGTERM;
    int pid = 0;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "/?") == 0 || strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "/h") == 0)
        {
            printf("usage: kill [options] <pid>\n\n");
            printf("Options:\n");
            printf("  -[sig]          Signal number to send (e.g. -9, -15)\n");
            printf("  /pid <pid>      Process ID to terminate (Windows style)\n");
            printf("  /f, -f          Force kill (SIGKILL 9)\n");
            printf("  -h, /?, --help  Show this help message\n\n");
            return 0;
        }
        if ((strcmp(argv[i], "/pid") == 0 || strcmp(argv[i], "/PID") == 0) && i + 1 < argc)
            pid = atoi(argv[++i]);
        else if (strcmp(argv[i], "/f") == 0 || strcmp(argv[i], "/F") == 0 || strcmp(argv[i], "-9") == 0 || strcmp(argv[i], "-f") == 0)
            sig = SIGKILL;
        else if (argv[i][0] == '-' && argv[i][1] >= '0' && argv[i][1] <= '9')
            sig = atoi(&argv[i][1]);
        else if (pid == 0 && argv[i][0] >= '0' && argv[i][0] <= '9')
            pid = atoi(argv[i]);
    }
    if (pid <= 0)
    {
        printf("\033[31mkill:\033[0m invalid or missing PID.\n\n");
        return 1;
    }
    int ret = kill(pid, sig);
    if (ret == 0)
    {
        printf("Signal %d sent to process %d.\n", sig, pid);
        return 0;
    }
    if (errno == EACCES || errno == EPERM)
    {
        printf("\033[31mkill:\033[0m cannot terminate process %d: permission denied (operation not permitted).\n\n", pid);
        return 1;
    }
    printf("\033[31mkill:\033[0m process %d not found.\n\n", pid);
    return 1;
}

// end