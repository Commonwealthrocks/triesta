// attrib.c
// last updated: 30/11/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {"attrib [options] [+R|-R +I|-I +A|-A +H|-H +S|-S +D|-D] [file...]"};
    static const struct cmd_opt_doc opts[] = {
        {"+R / -R", "set or clear read-only flag"},
        {"+I / -I", "set or clear immutable flag (root only)"},
        {"+A / -A", "set or clear append-only flag (root only)"},
        {"+H / -H", "set or clear hidden flag"},
        {"+S / -S", "set or clear system flag"},
        {"+D / -D", "set or clear no-dump flag"},
        {"-r, /s, /S", "process subdirectories recursively"},
        {"--help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"attrib", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static u32 fetch_flag_bit(char ch)
{
    switch (ch)
    {
    case 'r':
    case 'R':
        return TRIESTA_FL_READONLY;
    case 'i':
    case 'I':
        return TRIESTA_FL_IMMUTABLE;
    case 'a':
    case 'A':
        return TRIESTA_FL_APPEND;
    case 'h':
    case 'H':
        return TRIESTA_FL_HIDDEN;
    case 's':
    case 'S':
        return TRIESTA_FL_SYSTEM;
    case 'd':
    case 'D':
        return TRIESTA_FL_NODUMP;
    default:
        return 0;
    }
}
static struct cmd_dir_guard attrib_guard__;
static int apply_attrib(const char *path, u32 add_mask, u32 clear_mask, bool is_modifying, bool is_recursive)
{
    struct stat st;
    int sres = is_recursive ? lstat(path, &st) : stat(path, &st);
    if (sres != 0)
    {
        cmd__err_errno_line("attrib", errno, "cannot access '%s'", path);
        return 1;
    }
    if (is_recursive && S_ISLNK(st.mode))
        return 0;
    int err = 0;
    if (is_modifying)
    {
        u32 cur = 0;
        if (getflags(path, &cur) != 0)
        {
            cmd__err_errno_line("attrib", errno, "cannot read flags for '%s'", path);
            err = 1;
        }
        else
        {
            u32 next = (cur | add_mask) & ~clear_mask;
            if (setflags(path, next) != 0)
            {
                cmd__err_errno_line("attrib", errno, "cannot update flags for '%s'", path);
                err = 1;
            }
        }
    }
    else
    {
        u32 cur = 0;
        if (getflags(path, &cur) != 0)
            cur = 0;
        char perm[12];
        cmd__fmt_mode(st.st_mode, st.is_dir != 0, perm);
        printf("  %c %c %c %c %c %c  %s  %s\n", (cur & TRIESTA_FL_READONLY) ? 'R' : '-', (cur & TRIESTA_FL_IMMUTABLE) ? 'I' : '-', (cur & TRIESTA_FL_APPEND) ? 'A' : '-', (cur & TRIESTA_FL_HIDDEN) ? 'H' : '-', (cur & TRIESTA_FL_SYSTEM) ? 'S' : '-', (cur & TRIESTA_FL_NODUMP) ? 'D' : '-', perm, path);
    }
    if (is_recursive && st.is_dir && !cmd__is_drives_root_dir(path) &&
        cmd__walk_enter(&attrib_guard__, path, false))
    {
        struct tin_dirent *entries = (struct tin_dirent *)malloc(1024 * sizeof(*entries));
        if (entries)
        {
            int count = triesta_readdir(path, entries, 1024);
            for (int i = 0; i < count; i++)
            {
                if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0)
                    continue;
                char sub[512];
                cmd__join_path(sub, sizeof(sub), path, entries[i].name);
                if (apply_attrib(sub, add_mask, clear_mask, is_modifying, is_recursive) != 0)
                    err = 1;
            }
            free(entries);
        }
        cmd__walk_leave(&attrib_guard__);
    }
    return err;
}
int main(int argc, char **argv)
{
    u32 add_mask = 0;
    u32 clear_mask = 0;
    bool is_modifying = false;
    bool is_recursive = false;
    const char *targets[128];
    int ntargets = 0;
    for (int i = 1; i < argc; i++)
    {
        const char *a = argv[i];
        if (strcmp(a, "/?") == 0 || strcmp(a, "--help") == 0 || strcmp(a, "/h") == 0 || strcmp(a, "/help") == 0)
        {
            print_help();
            return 0;
        }
        // bare attrib -h prints help; attrib -h file clears hidden
        if (argc == 2 && strcmp(a, "-h") == 0)
        {
            print_help();
            return 0;
        }
        if (strcmp(a, "/s") == 0 || strcmp(a, "/S") == 0 || strcmp(a, "-r") == 0 || strcmp(a, "--recursive") == 0)
        {
            is_recursive = true;
            continue;
        }
        if ((a[0] == '+' || a[0] == '-') && a[1] != '\0')
        {
            bool is_ok = true;
            u32 tmp = 0;
            for (int j = 1; a[j]; j++)
            {
                u32 bit = fetch_flag_bit(a[j]);
                if (!bit)
                {
                    is_ok = false;
                    break;
                }
                tmp |= bit;
            }
            if (is_ok)
            {
                is_modifying = true;
                if (a[0] == '+')
                    add_mask |= tmp;
                else
                    clear_mask |= tmp;
                continue;
            }
        }
        if (ntargets < 128)
            targets[ntargets++] = a;
    }
    if (ntargets == 0)
    {
        struct tin_dirent *entries = (struct tin_dirent *)malloc(1024 * sizeof(*entries));
        if (!entries)
            return 1;
        int count = triesta_readdir(".", entries, 1024);
        if (count < 0)
        {
            cmd__err_errno("attrib", errno, "cannot list current directory");
            free(entries);
            return 1;
        }
        int ret = 0;
        for (int i = 0; i < count; i++)
        {
            if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0)
                continue;
            if (apply_attrib(entries[i].name, add_mask, clear_mask, is_modifying, is_recursive) != 0)
                ret = 1;
        }
        free(entries);
        if (!is_modifying && count > 0)
            printf("\n");
        if (ret != 0)
            fprintf(stderr, "\n");
        return ret;
    }
    int ret = 0;
    for (int i = 0; i < ntargets; i++)
    {
        if (apply_attrib(targets[i], add_mask, clear_mask, is_modifying, is_recursive) != 0)
            ret = 1;
    }
    if (!is_modifying && ret == 0)
        printf("\n");
    if (ret != 0)
        fprintf(stderr, "\n");
    return ret;
}

// end