// time.c
// last updated: 21/11/2026
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <triesta_types.h>
#include <unistd.h>
static bool parse_strict_tz_offset(const char *s, int *out_val)
{
    if (!s || !s[0])
        return false;
    int sign = 1;
    usize i = 0;
    if (s[i] == '+')
        i++;
    else if (s[i] == '-')
    {
        sign = -1;
        i++;
    }
    if (s[i] < '0' || s[i] > '9')
        return false;
    int val = 0;
    while (s[i] >= '0' && s[i] <= '9')
    {
        val = val * 10 + (s[i] - '0');
        if (val > 24)
            return false;
        i++;
    }
    if (s[i] != '\0')
        return false;
    val *= sign;
    if (val < -12 || val > 14)
        return false;
    *out_val = val;
    return true;
}
int main(int argc, char **argv)
{
    if (argc >= 2 && (strcmp(argv[1], "/?") == 0 || strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0))
    {
        printf("Usage:\n");
        printf("  time [-t | /t]               - display current local time\n");
        printf("  time -s | /s <offset>        - set timezone offset (-12..+14)\n");
        printf("  time <command> [args...]     - benchmark execution time of command\n\n");
        return 0;
    }
    if (argc >= 3 && (strcmp(argv[1], "-s") == 0 || strcmp(argv[1], "/s") == 0 || strcmp(argv[1], "/S") == 0 || strcmp(argv[1], "--set") == 0))
    {
        int tz_val = 0;
        if (!parse_strict_tz_offset(argv[2], &tz_val))
        {
            printf("\033[31mtime:\033[0m invalid timezone offset '%s' (expected integer -12..+14).\n", argv[2]);
            return 1;
        }
        int fd = open("/System/Drivers/rtc", O_WRONLY);
        if (fd < 0)
        {
            printf("\033[31mtime:\033[0m could not open /System/Drivers/rtc\n");
            return 1;
        }
        write(fd, argv[2], strlen(argv[2]));
        close(fd);
        int cfd = open("/System/Configuration/timezone.conf", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (cfd >= 0)
        {
            char conf_str[64];
            snprintf(conf_str, sizeof(conf_str), "offset=%d\nzone=UTC\n", tz_val);
            write(cfd, conf_str, strlen(conf_str));
            close(cfd);
        }
        struct sys_posix_ctrl_res res;
        memset(&res, 0, sizeof(res));
        res.size_ = sizeof(res);
        syscall3(SYS_POSIX_CTRL, POSIX_CTRL_TZ_RELOAD, (long long)&res, 0);
        printf("\033[32mtime:\033[0m system timezone offset set to `%d`.\n", tz_val);
        struct rtc_time t;
        if (getdate(&t))
            printf("Updated local time: %02d:%02d:%02d\n", t.hour, t.minute, t.second);
        return 0;
    }
    if (argc < 2 || (argc == 2 && (strcmp(argv[1], "/t") == 0 || strcmp(argv[1], "/T") == 0 || strcmp(argv[1], "-t") == 0)))
    {
        struct rtc_time t;
        if (getdate(&t))
        {
            printf("Current local time: %02d:%02d:%02d\n", t.hour, t.minute, t.second);
            return 0;
        }
        printf("\033[31mtime:\033[0m could not read system clock.\n");
        return 1;
    }
    const char *cmd = argv[1];
    char *const *cmd_argv = &argv[1];
    struct timespec ts_start, ts_end;
    clock_gettime(CLOCK_MONOTONIC, &ts_start);
    int pid = fork();
    if (pid < 0)
    {
        printf("time: failed to fork for `%s`.\n", cmd);
        return 1;
    }
    if (pid == 0)
    {
        if (strchr(cmd, '/') || strchr(cmd, '\\'))
        {
            execve(cmd, cmd_argv, environ);
            if (!strstr(cmd, ".elf") && strlen(cmd) + 5 < 512)
            {
                char elf_path[512];
                strcpy(elf_path, cmd);
                strcat(elf_path, ".elf");
                execve(elf_path, cmd_argv, environ);
            }
        }
        else
        {
            execvp(cmd, cmd_argv);
            if (strlen(cmd) + 7 < 512)
            {
                char cwd_path[512];
                strcpy(cwd_path, "./");
                strcat(cwd_path, cmd);
                execve(cwd_path, cmd_argv, environ);
                if (!strstr(cmd, ".elf"))
                {
                    strcat(cwd_path, ".elf");
                    execve(cwd_path, cmd_argv, environ);
                }
            }
        }
        printf("time: failed to execute `%s`.\n", cmd);
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0)
    {
        printf("time: failed waiting for `%s`.\n", cmd);
        return 1;
    }
    clock_gettime(CLOCK_MONOTONIC, &ts_end);
    i64 nanos = (ts_end.tv_sec - ts_start.tv_sec) * 1000000000LL + (ts_end.tv_nsec - ts_start.tv_nsec);
    if (nanos < 0)
    {
        nanos = 0;
    }
    i64 ms = nanos / 1000000LL;
    i64 us_rem = (nanos % 1000000LL) / 1000LL;
    printf("Execution time: %lld.%03lld ms (%lld ns)\n", (long long)ms, (long long)us_rem, (long long)nanos);
    if (WIFEXITED(status))
    {
        return WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status))
    {
        return 128 + WTERMSIG(status);
    }
    return 1;
}

// end