// rm.c
// last updated: 25/11/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static int rm_target(const char *path, bool is_recursive, bool is_force)
{
    if (path[0] == '.' && (path[1] == '\0' || (path[1] == '.' && path[2] == '\0')))
    {
        cmd__err_line("rm", "refusing to remove '.' or '..'");
        return 1;
    }
    struct stat st;
    if (lstat(path, &st) != 0)
    {
        if (!is_force)
        {
            cmd__err_errno_line("rm", errno, "cannot remove '%s'", path);
            return 1;
        }
        return 0;
    }
    if (st.is_dir)
    {
        if (!is_recursive)
        {
            cmd__err_line("rm", "cannot remove '%s': is a directory (use -r or /s)", path);
            return 1;
        }
        struct tin_dirent entries[64];
        int count = triesta_readdir(path, entries, 64);
        if (count >= 0)
        {
            for (int i = 0; i < count; i++)
            {
                if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0)
                    continue;
                char subpath[256];
                cmd__join_path(subpath, sizeof(subpath), path, entries[i].name);
                rm_target(subpath, is_recursive, is_force);
            }
        }
        // in this OS filesystem, unlink removes files and directories
        if (unlink(path) != 0 && !is_force)
        {
            cmd__err_errno_line("rm", errno, "failed to remove directory '%s'", path);
            return 1;
        }
        return 0;
    }
    if (unlink(path) != 0 && !is_force)
    {
        cmd__err_errno_line("rm", errno, "failed to delete '%s'", path);
        return 1;
    }
    return 0;
}
int main(int argc, char **argv)
{
    bool is_recursive = false;
    bool is_force = false;
    int targets_cnt = 0;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "-R") == 0 || strcmp(argv[i], "/s") == 0 || strcmp(argv[i], "/S") == 0 || strcmp(argv[i], "/r") == 0 || strcmp(argv[i], "/R") == 0)
            is_recursive = true;
        else if (strcmp(argv[i], "-f") == 0 || strcmp(argv[i], "/f") == 0 || strcmp(argv[i], "/F") == 0)
            is_force = true;
        else if (is_help_flag(argv[i]))
        {
            static const char *const usage[] = {"rm [options] <file | dir> [targets...]"};
            static const struct cmd_opt_doc opts[] = {
                {"-r, -R, /s, /r", "remove directories and contents recursively"},
                {"-f, /f, /F", "ignore nonexistent files and never prompt"},
                {"-h, --help, /?, /h", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"rm", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        else
            targets_cnt++;
    }
    if (targets_cnt == 0)
    {
        cmd__usage_err("rm", "missing operand");
        return 1;
    }
    int ret = 0;
    for (int i = 1; i < argc; i++)
    {
        if (argv[i][0] == '-' || argv[i][0] == '/')
        {
            if (strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "-R") == 0 || strcmp(argv[i], "/s") == 0 || strcmp(argv[i], "/S") == 0 || strcmp(argv[i], "/r") == 0 || strcmp(argv[i], "/R") == 0 || strcmp(argv[i], "-f") == 0 || strcmp(argv[i], "/f") == 0 || strcmp(argv[i], "/F") == 0)
                continue;
        }
        char arg_buf[256];
        int ai = 0;
        const char *p = argv[i];
        while (*p)
        {
            if (*p == ',')
            {
                arg_buf[ai] = '\0';
                if (ai > 0 && rm_target(arg_buf, is_recursive, is_force) != 0)
                    ret = 1;
                ai = 0;
                p++;
            }
            else
            {
                if (ai < 255)
                    arg_buf[ai++] = *p;
                p++;
            }
        }
        arg_buf[ai] = '\0';
        if (ai > 0 && rm_target(arg_buf, is_recursive, is_force) != 0)
            ret = 1;
    }
    if (ret != 0)
        fprintf(stderr, "\n");
    return ret;
}

// end