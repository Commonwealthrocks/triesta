// which.c
// last updated: 06/12/2026
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {"which [options] <program...>"};
    static const struct cmd_opt_doc opts[] = {
        {"-a, /a, /all", "print all matching pathnames in PATH"},
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"which", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static bool is_which_drive_colon(const char *entry_start, const char *colon_pos)
{
    if (!entry_start || !colon_pos || *colon_pos != ':')
        return false;
    usize idx = (usize)(colon_pos - entry_start);
    if (idx == 1)
    {
        char c = entry_start[0];
        bool is_alpha = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        return is_alpha && (colon_pos[1] == '/' || colon_pos[1] == '\\');
    }
    if (idx >= 3 && entry_start[0] == '_')
    {
        usize k = 1;
        while (k + 1 < idx && entry_start[k] >= '0' && entry_start[k] <= '9')
            k++;
        char c = entry_start[idx - 1];
        bool is_alpha = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        return k == idx - 1 && is_alpha && (colon_pos[1] == '/' || colon_pos[1] == '\\');
    }
    return false;
}
static bool has_file(const char *path)
{
    int fd = open(path, 0);
    if (fd >= 0)
    {
        close(fd);
        return true;
    }
    return false;
}
int main(int argc, char **argv)
{
    if (argc < 2)
    {
        cmd__usage_err("which", "missing argument");
        return 1;
    }
    bool is_all = false;
    int args_start = 0;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (is_help_flag(arg))
        {
            print_help();
            return 0;
        }
        if (strcmp(arg, "-a") == 0 || cmd__match_slash_ci(arg, "a") || cmd__match_slash_ci(arg, "all"))
            is_all = true;
        else
        {
            args_start = i;
            break;
        }
    }
    if (args_start == 0)
    {
        cmd__usage_err("which", "missing argument");
        return 1;
    }
    const char *path_env = getenv("PATH");
    if (!path_env || path_env[0] == '\0')
        path_env = "\\System\\Commands;C:\\System\\Commands";
    bool is_any_found = false;
    for (int i = args_start; i < argc; i++)
    {
        const char *target = argv[i];
        if (strchr(target, '/') || strchr(target, '\\'))
        {
            if (has_file(target))
            {
                printf("%s\n", target);
                is_any_found = true;
                continue;
            }
            char with_elf[256];
            snprintf(with_elf, sizeof(with_elf), "%s.elf", target);
            if (has_file(with_elf))
            {
                printf("%s\n", with_elf);
                is_any_found = true;
            }
            continue;
        }
        char path_buf[512];
        strncpy(path_buf, path_env, sizeof(path_buf) - 1);
        path_buf[sizeof(path_buf) - 1] = '\0';
        char *dir = path_buf;
        while (*dir)
        {
            while (*dir == ' ' || *dir == ';' || *dir == ':')
            {
                dir++;
            }
            if (*dir == '\0')
            {
                break;
            }
            char *next = dir;
            while (*next && *next != ';')
            {
                if (*next == ':' && !is_which_drive_colon(dir, next))
                    break;
                next++;
            }
            char save = *next;
            *next = '\0';
            static const char *exts[] = {"", ".elf", ".exe"};
            bool is_hit = false;
            for (usize e = 0; e < sizeof(exts) / sizeof(exts[0]); e++)
            {
                char try_base[256];
                char try_path[256];
                snprintf(try_base, sizeof(try_base), "%s%s", target, exts[e]);
                cmd__join_path(try_path, sizeof(try_path), dir, try_base);
                if (has_file(try_path))
                {
                    printf("%s\n", try_path);
                    is_any_found = true;
                    is_hit = true;
                    if (!is_all)
                    {
                        break;
                    }
                }
            }
            if (is_hit && !is_all)
            {
                break;
            }
            if (save == '\0')
            {
                break;
            }
            dir = next + 1;
        }
    }
    if (is_any_found)
        cmd__tty_gap();
    return is_any_found ? 0 : 1;
}

// end