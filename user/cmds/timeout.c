// timeout.c
// last updated: 23/12/2026
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
static void print_usage(void)
{
    static const char *const usage[] = {"timeout [options] <duration> <command> [arg...]"};
    static const struct cmd_opt_doc opts[] = {
        {"-s, --signal=SIG", "specify signal to send on timeout (default: TERM)"},
        {"-k, --kill-after=DUR", "send KILL signal if still running after DUR"},
        {"--preserve-status", "exit with the same status as command even on timeout"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"timeout", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static bool parse_duration_ms(const char *s, u64 *out_ms)
{
    if (!s || !s[0] || s[0] == '-')
        return false;
    errno = 0;
    char *end = NULL;
    double val = strtod(s, &end);
    if (errno != 0 || !end || end == s || val < 0.0)
        return false;
    double mult = 1000.0;
    if (*end == '\0' || (*end == 's' && end[1] == '\0'))
        mult = 1000.0;
    else if (*end == 'm' && end[1] == '\0')
        mult = 60.0 * 1000.0;
    else if (*end == 'h' && end[1] == '\0')
        mult = 3600.0 * 1000.0;
    else if (*end == 'd' && end[1] == '\0')
        mult = 86400.0 * 1000.0;
    else
        return false;
    double ms = val * mult;
    if (ms > 1e15)
        ms = 1e15;
    *out_ms = (u64)(ms + 0.5);
    return true;
}
static int parse_sig_spec(const char *s)
{
    if (!s || !s[0])
        return -1;
    if (isdigit((u8)s[0]))
    {
        char *end = NULL;
        long v = strtol(s, &end, 10);
        if (end && *end == '\0' && v > 0 && v < 64)
            return (int)v;
        return -1;
    }
    if ((s[0] == 'S' || s[0] == 's') && (s[1] == 'I' || s[1] == 'i') && (s[2] == 'G' || s[2] == 'g'))
        s += 3;
    struct sig_row
    {
        const char *name_;
        int num_;
    };
    static const struct sig_row tbl[] = {
        {"HUP", SIGHUP}, {"INT", SIGINT}, {"QUIT", SIGQUIT}, {"ILL", SIGILL}, {"TRAP", SIGTRAP}, {"ABRT", SIGABRT}, {"BUS", SIGBUS}, {"FPE", SIGFPE}, {"KILL", SIGKILL}, {"USR1", SIGUSR1}, {"SEGV", SIGSEGV}, {"USR2", SIGUSR2}, {"PIPE", SIGPIPE}, {"ALRM", SIGALRM}, {"TERM", SIGTERM}, {"CONT", SIGCONT}, {"STOP", SIGSTOP}, {"TSTP", SIGTSTP}};
    for (usize i = 0; i < CMD_ARRAY_LEN(tbl); i++)
    {
        if (strcasecmp(s, tbl[i].name_) == 0)
            return tbl[i].num_;
    }
    return -1;
}
static u64 now_mono_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (u64)ts.tv_sec * 1000ULL + (u64)(ts.tv_nsec / 1000000L);
}
static void sleep_short_ms(u64 ms)
{
    struct timespec req;
    req.tv_sec = (time_t)(ms / 1000ULL);
    req.tv_nsec = (long)((ms % 1000ULL) * 1000000ULL);
    nanosleep(&req, NULL);
}
int main(int argc, char **argv)
{
    int sig_num = SIGTERM;
    u64 kill_after_ms = 0;
    bool has_kill_after = false;
    bool is_preserve_status = false;
    int idx = 1;
    while (idx < argc)
    {
        const char *arg = argv[idx];
        if (strcmp(arg, "--") == 0)
        {
            idx++;
            break;
        }
        if (is_help_flag(arg))
        {
            print_usage();
            return 0;
        }
        if (strcmp(arg, "--preserve-status") == 0)
        {
            is_preserve_status = true;
            idx++;
            continue;
        }
        if (strcmp(arg, "-s") == 0 || strcmp(arg, "--signal") == 0)
        {
            if (idx + 1 >= argc)
            {
                cmd__usage_err("timeout", "option requires an argument -- 's'");
                return 125;
            }
            sig_num = parse_sig_spec(argv[++idx]);
            if (sig_num < 0)
            {
                cmd__err_line("timeout", "invalid signal '%s'", argv[idx]);
                return 125;
            }
            idx++;
            continue;
        }
        if (strncmp(arg, "-s", 2) == 0 && arg[2] != '\0')
        {
            sig_num = parse_sig_spec(arg + 2);
            if (sig_num < 0)
            {
                cmd__err_line("timeout", "invalid signal '%s'", arg + 2);
                return 125;
            }
            idx++;
            continue;
        }
        if (strncmp(arg, "--signal=", 9) == 0)
        {
            sig_num = parse_sig_spec(arg + 9);
            if (sig_num < 0)
            {
                cmd__err_line("timeout", "invalid signal '%s'", arg + 9);
                return 125;
            }
            idx++;
            continue;
        }
        if (strcmp(arg, "-k") == 0 || strcmp(arg, "--kill-after") == 0)
        {
            if (idx + 1 >= argc || !parse_duration_ms(argv[++idx], &kill_after_ms))
            {
                cmd__err_line("timeout", "invalid kill-after duration");
                return 125;
            }
            has_kill_after = true;
            idx++;
            continue;
        }
        if (strncmp(arg, "-k", 2) == 0 && arg[2] != '\0')
        {
            if (!parse_duration_ms(arg + 2, &kill_after_ms))
            {
                cmd__err_line("timeout", "invalid kill-after duration '%s'", arg + 2);
                return 125;
            }
            has_kill_after = true;
            idx++;
            continue;
        }
        if (strncmp(arg, "--kill-after=", 13) == 0)
        {
            if (!parse_duration_ms(arg + 13, &kill_after_ms))
            {
                cmd__err_line("timeout", "invalid kill-after duration '%s'", arg + 13);
                return 125;
            }
            has_kill_after = true;
            idx++;
            continue;
        }
        if (arg[0] == '-' && arg[1] != '\0')
        {
            cmd__err_line("timeout", "invalid option -- '%s'", arg);
            return 125;
        }
        break;
    }
    if (idx + 1 >= argc)
    {
        cmd__usage_err("timeout", "missing duration or command");
        return 125;
    }
    u64 dur_ms = 0;
    if (!parse_duration_ms(argv[idx], &dur_ms))
    {
        cmd__err_line("timeout", "invalid time interval '%s'", argv[idx]);
        return 125;
    }
    idx++;
    pid_t pid = fork();
    if (pid < 0)
    {
        cmd__err_errno_line("timeout", errno, "fork");
        return 125;
    }
    if (pid == 0)
    {
        execvp(argv[idx], &argv[idx]);
        int saved = errno;
        cmd__err_errno_line("timeout", saved, "%s", argv[idx]);
        _exit((saved == ENOENT) ? 127 : 126);
    }
    u64 start_ms = now_mono_ms();
    bool has_timed_out = false;
    bool has_sent_kill = false;
    u64 timeout_at_ms = 0;
    int status = 0;
    for (;;)
    {
        pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid)
            break;
        if (w < 0 && errno != EINTR)
            return 125;
        u64 now = now_mono_ms();
        if (!has_timed_out && dur_ms > 0 && now >= start_ms + dur_ms)
        {
            has_timed_out = true;
            timeout_at_ms = now;
            kill(pid, sig_num);
        }
        else if (has_timed_out && has_kill_after && !has_sent_kill && now >= timeout_at_ms + kill_after_ms)
        {
            has_sent_kill = true;
            kill(pid, SIGKILL);
        }
        u64 step = 10;
        if (!has_timed_out && dur_ms > 0 && start_ms + dur_ms > now)
        {
            u64 rem = (start_ms + dur_ms) - now;
            if (rem < step)
                step = rem;
        }
        sleep_short_ms(step);
    }
    if (has_timed_out && !is_preserve_status)
        return has_sent_kill ? (128 + SIGKILL) : 124;
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);
    return 1;
}

// end