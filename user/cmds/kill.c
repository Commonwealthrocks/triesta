// kill.c
// last updated: 24/11/2026
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {
        "kill [-sig] <pid>",
        "kill /pid <pid> [/f]"};
    static const struct cmd_opt_doc opts[] = {
        {"-<sig>", "signal number to send (e.g. -9, -15)"},
        {"/pid <pid>", "process ID to terminate"},
        {"-f, /f, -9", "force kill with SIGKILL (9)"},
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"kill", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    if (argc < 2)
    {
        cmd__usage_err("kill", "missing PID operand");
        return 1;
    }
    int sig = SIGTERM;
    int pid = 0;
    for (int i = 1; i < argc; i++)
    {
        if (is_help_flag(argv[i]))
        {
            print_help();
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
        cmd__err("kill", "invalid or missing PID");
        return 1;
    }
    int ret = kill(pid, sig);
    if (ret == 0)
    {
        cmd__info("kill", "signal %d sent to process %d", sig, pid);
        return 0;
    }
    if (errno == EACCES || errno == EPERM)
    {
        cmd__err("kill", "cannot terminate process %d: permission denied", pid);
        return 1;
    }
    cmd__err("kill", "process %d was not found", pid);
    return 1;
}

// end