// kill.c
// last updated: 07/12/2026
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {
        "kill [-s sig | -sig] <pid | -pgid> ...",
        "kill /pid <pid> [/f]"};
    static const struct cmd_opt_doc opts[] = {
        {"-<sig>, -s <sig>", "signal number or name (e.g. -9, -TERM, -INT, -STOP, -CONT)"},
        {"/pid <pid>", "process ID to terminate"},
        {"-f, /f, -9", "force kill with SIGKILL (9)"},
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"kill", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static int parse_sig_spec(const char *s)
{
    if (!s || !s[0])
        return -1;
    const char *p = s;
    if ((p[0] == 'S' || p[0] == 's') &&
        (p[1] == 'I' || p[1] == 'i') &&
        (p[2] == 'G' || p[2] == 'g'))
        p += 3;
    static const struct
    {
        const char *name_;
        int num_;
    } sigs[] = {
        {"HUP", 1}, {"INT", 2}, {"QUIT", 3}, {"ILL", 4}, {"TRAP", 5}, {"ABRT", 6}, {"BUS", 7}, {"FPE", 8}, {"KILL", 9}, {"USR1", 10}, {"SEGV", 11}, {"USR2", 12}, {"PIPE", 13}, {"ALRM", 14}, {"TERM", 15}, {"CHLD", 17}, {"CONT", 18}, {"STOP", 19}, {"TSTP", 20}, {"TTIN", 21}, {"TTOU", 22}, {"WINCH", 28}};
    for (usize i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++)
    {
        if (cmd__ascii_eq_ci(p, sigs[i].name_))
            return sigs[i].num_;
    }
    if (s[0] >= '0' && s[0] <= '9')
    {
        char *end = NULL;
        long n = strtol(s, &end, 10);
        if (end && *end == '\0' && n >= 0 && n < 32)
            return (int)n;
    }
    return -1;
}
static bool is_pid_token(const char *s, int *out_pid)
{
    if (!s || !s[0])
        return false;
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (!end || *end != '\0' || v == 0)
        return false;
    if (out_pid)
        *out_pid = (int)v;
    return true;
}
int main(int argc, char **argv)
{
    if (argc < 2)
    {
        cmd__usage_err("kill", "missing PID operand");
        return 1;
    }
    int sig = SIGTERM;
    bool has_sig = false;
    bool is_end_opts = false;
    int pids[64];
    int npids = 0;
    for (int i = 1; i < argc; i++)
    {
        const char *a = argv[i];
        if (!is_end_opts && is_help_flag(a))
        {
            print_help();
            return 0;
        }
        if (!is_end_opts && strcmp(a, "--") == 0)
        {
            is_end_opts = true;
            continue;
        }
        if (!is_end_opts && cmd__match_slash_ci(a, "pid") && i + 1 < argc)
        {
            int pv = 0;
            if (is_pid_token(argv[++i], &pv) && npids < 64)
                pids[npids++] = pv;
            continue;
        }
        if (!is_end_opts && (cmd__match_slash_ci(a, "f") || strcmp(a, "-f") == 0))
        {
            sig = SIGKILL;
            has_sig = true;
            continue;
        }
        if (!is_end_opts && strcmp(a, "-s") == 0 && i + 1 < argc)
        {
            int parsed = parse_sig_spec(argv[++i]);
            if (parsed < 0)
            {
                cmd__err("kill", "invalid signal specification '%s'", argv[i]);
                return 1;
            }
            sig = parsed;
            has_sig = true;
            continue;
        }
        if (!is_end_opts && a[0] == '-' && a[1] != '\0')
        {
            int parsed = parse_sig_spec(a + 1);
            if (!has_sig && npids == 0 && parsed >= 0)
            {
                sig = parsed;
                has_sig = true;
                continue;
            }
            int pv = 0;
            if (is_pid_token(a, &pv) && npids < 64)
            {
                pids[npids++] = pv;
                continue;
            }
            cmd__err("kill", "invalid signal or PID '%s'", a);
            return 1;
        }
        int pv = 0;
        if (is_pid_token(a, &pv) && npids < 64)
            pids[npids++] = pv;
        else
        {
            cmd__err("kill", "invalid PID '%s'", a);
            return 1;
        }
    }
    if (npids == 0)
    {
        cmd__err("kill", "invalid or missing PID");
        return 1;
    }
    int rc = 0;
    for (int i = 0; i < npids; i++)
    {
        int ret = kill(pids[i], sig);
        if (ret == 0)
        {
            cmd__info("kill", "signal %d sent to %s %d", sig, pids[i] < 0 ? "process group" : "process", pids[i] < 0 ? -pids[i] : pids[i]);
        }
        else if (errno == EACCES || errno == EPERM)
        {
            cmd__err("kill", "cannot signal %d: permission denied", pids[i]);
            rc = 1;
        }
        else
        {
            cmd__err("kill", "process %d was not found", pids[i]);
            rc = 1;
        }
    }
    return rc;
}

// end