// which.c
// last updated: 27/12/2026
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {"which [options] <program...>"};
    static const struct cmd_opt_doc opts[] = {
        {"-a, --all", "print all matching pathnames in PATH"},
        {"-h, --help", "display this help and exit"}};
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
        return is_alpha && colon_pos[1] == '/';
    }
    if (idx >= 3 && entry_start[0] == '_')
    {
        usize k = 1;
        while (k + 1 < idx && entry_start[k] >= '0' && entry_start[k] <= '9')
            k++;
        char c = entry_start[idx - 1];
        bool is_alpha = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        return k == idx - 1 && is_alpha && colon_pos[1] == '/';
    }
    return false;
}
static bool has_exec_file(const char *path, struct stat *out_st)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return false;
    if (st.is_dir || S_ISDIR(st.st_mode))
        return false;
    if (access(path, X_OK) != 0)
        return false;
    if (out_st)
        *out_st = st;
    return true;
}
struct which_seen_ino
{
    u32 dev_;
    u32 ino_;
};
static bool is_which_seen(struct which_seen_ino *seen, int *seen_cnt, int seen_cap, const struct stat *st)
{
    if (!st || st->st_ino == 0)
        return false;
    for (int i = 0; i < *seen_cnt; i++)
    {
        if (seen[i].dev_ == st->st_dev && seen[i].ino_ == st->st_ino)
            return true;
    }
    if (*seen_cnt < seen_cap)
    {
        seen[*seen_cnt].dev_ = st->st_dev;
        seen[*seen_cnt].ino_ = st->st_ino;
        (*seen_cnt)++;
    }
    return false;
}
static void print_which_path(const char *raw_path)
{
    char disp[PATH_MAX];
    cmd__fmt_display_path(raw_path, disp, sizeof(disp));
    printf("%s\n", disp);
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
        if (strcmp(arg, "-a") == 0 || strcmp(arg, "--all") == 0)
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
        path_env = "/usr/bin:/bin:/System/Commands";
    bool is_any_found = false;
    for (int i = args_start; i < argc; i++)
    {
        const char *target = argv[i];
        struct which_seen_ino seen[64];
        int seen_cnt = 0;
        if (strchr(target, '/'))
        {
            struct stat st;
            if (has_exec_file(target, &st))
            {
                print_which_path(target);
                is_any_found = true;
                continue;
            }
            char with_elf[PATH_MAX];
            snprintf(with_elf, sizeof(with_elf), "%s.elf", target);
            if (has_exec_file(with_elf, &st))
            {
                print_which_path(with_elf);
                is_any_found = true;
            }
            continue;
        }
        char *path_buf = strdup(path_env);
        if (!path_buf)
            continue;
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
                char try_base[PATH_MAX];
                char try_path[PATH_MAX];
                snprintf(try_base, sizeof(try_base), "%s%s", target, exts[e]);
                cmd__join_path(try_path, sizeof(try_path), dir, try_base);
                struct stat st;
                if (has_exec_file(try_path, &st))
                {
                    if (!is_which_seen(seen, &seen_cnt, 64, &st))
                        print_which_path(try_path);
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
        free(path_buf);
    }
    if (is_any_found)
        cmd__tty_gap();
    return is_any_found ? 0 : 1;
}

// end