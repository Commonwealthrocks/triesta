// rm.c
// last updated: 26/12/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#define RM_READDIR_BATCH 1024
static struct cmd_dir_guard rm_guard__;
static int rm_target(const char *path, bool is_recursive, bool is_force, bool is_verbose)
{
    if (path[0] == '.' && (path[1] == '\0' || (path[1] == '.' && path[2] == '\0')))
    {
        cmd__err_line("rm", "refusing to remove '.' or '..'");
        return 1;
    }
    struct stat st;
    if (lstat(path, &st) != 0)
    {
        if (is_force && errno == ENOENT)
            return 0;
        cmd__err_errno_line("rm", errno, "cannot remove '%s'", path);
        return 1;
    }
    if (st.is_dir && !S_ISLNK(st.mode))
    {
        if (!is_recursive)
        {
            cmd__err_line("rm", "cannot remove '%s': is a directory (use -r or /s)", path);
            return 1;
        }
        if (cmd__is_drives_root_dir(path))
        {
            cmd__err_errno_line("rm", EBUSY, "cannot remove '%s'", path);
            return 1;
        }
        if (!cmd__walk_enter(&rm_guard__, path, false))
        {
            cmd__err_line("rm", "refusing to remove cyclic directory '%s'", path);
            return 1;
        }
        struct tin_dirent *entries = (struct tin_dirent *)malloc(sizeof(struct tin_dirent) * RM_READDIR_BATCH);
        if (!entries)
        {
            cmd__walk_leave(&rm_guard__);
            cmd__err_errno_line("rm", ENOMEM, "failed to allocate directory buffer for '%s'", path);
            return 1;
        }
        int child_err = 0;
        for (;;)
        {
            int count = triesta_readdir(path, entries, RM_READDIR_BATCH);
            if (count < 0)
            {
                cmd__err_errno_line("rm", errno, "cannot read directory '%s'", path);
                child_err = 1;
                break;
            }
            if (count == 0)
                break;
            int attempted = 0;
            int pass_err = 0;
            for (int i = 0; i < count; i++)
            {
                if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0)
                    continue;
                attempted++;
                char subpath[PATH_MAX];
                cmd__join_path(subpath, sizeof(subpath), path, entries[i].name);
                if (rm_target(subpath, is_recursive, is_force, is_verbose) != 0)
                    pass_err = 1;
            }
            if (pass_err)
                child_err = 1;
            if (count < RM_READDIR_BATCH || attempted == 0 || pass_err)
                break;
        }
        free(entries);
        cmd__walk_leave(&rm_guard__);
        if (rmdir(path) != 0)
        {
            if (is_force && errno == ENOENT)
                return child_err;
            if (!(child_err && errno == ENOTEMPTY))
                cmd__err_errno_line("rm", errno, "failed to remove directory '%s'", path);
            return 1;
        }
        if (is_verbose)
            cmd__info_line("rm", "removed directory '%s'", path);
        return child_err;
    }
    if (unlink(path) != 0)
    {
        if (is_force && errno == ENOENT)
            return 0;
        cmd__err_errno_line("rm", errno, "failed to delete '%s'", path);
        return 1;
    }
    if (is_verbose)
        cmd__info_line("rm", "removed '%s'", path);
    return 0;
}
static bool is_rm_short_cluster(const char *arg, bool *is_rec, bool *is_frc, bool *is_verb)
{
    if (!arg || arg[0] != '-' || arg[1] == '\0' || arg[1] == '-')
        return false;
    bool r = *is_rec;
    bool f = *is_frc;
    bool v = *is_verb;
    for (int j = 1; arg[j]; j++)
    {
        if (arg[j] == 'r' || arg[j] == 'R')
            r = true;
        else if (arg[j] == 'f')
            f = true;
        else if (arg[j] == 'v')
            v = true;
        else
            return false;
    }
    *is_rec = r;
    *is_frc = f;
    *is_verb = v;
    return true;
}
int main(int argc, char **argv)
{
    bool is_recursive = false;
    bool is_force = false;
    bool is_verbose = false;
    bool end_opts = false;
    const char **targets = (const char **)malloc(sizeof(char *) * (usize)(argc > 1 ? argc : 1));
    if (!targets)
    {
        cmd__err_errno("rm", ENOMEM, "out of memory");
        return 1;
    }
    int targets_cnt = 0;
    for (int i = 1; i < argc; i++)
    {
        const char *a = argv[i];
        if (!end_opts && strcmp(a, "--") == 0)
        {
            end_opts = true;
            continue;
        }
        if (!end_opts)
        {
            if (is_help_flag(a))
            {
                static const char *const usage[] = {"rm [options] <file | dir> [targets...]"};
                static const struct cmd_opt_doc opts[] = {
                    {"-r, -R, --recursive", "remove directories and contents recursively"},
                    {"-f, --force", "ignore nonexistent files and never prompt"},
                    {"-v, --verbose", "explain what is being done"},
                    {"-h, --help", "display this help and exit"}};
                static const struct cmd_help_spec spec = {"rm", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
                cmd__print_help(&spec);
                return 0;
            }
            if (strcmp(a, "--recursive") == 0)
            {
                is_recursive = true;
                continue;
            }
            if (strcmp(a, "--force") == 0)
            {
                is_force = true;
                continue;
            }
            if (strcmp(a, "--verbose") == 0)
            {
                is_verbose = true;
                continue;
            }
            if (is_rm_short_cluster(a, &is_recursive, &is_force, &is_verbose))
                continue;
        }
        targets[targets_cnt++] = a;
    }
    if (targets_cnt == 0)
    {
        free(targets);
        if (is_force)
            return 0;
        cmd__usage_err("rm", "missing operand");
        return 1;
    }
    int ret = 0;
    for (int i = 0; i < targets_cnt; i++)
    {
        char arg_buf[PATH_MAX];
        int ai = 0;
        const char *p = targets[i];
        while (*p)
        {
            if (*p == ',')
            {
                arg_buf[ai] = '\0';
                if (ai > 0 && rm_target(arg_buf, is_recursive, is_force, is_verbose) != 0)
                    ret = 1;
                ai = 0;
                p++;
            }
            else
            {
                if (ai < (int)sizeof(arg_buf) - 1)
                    arg_buf[ai++] = *p;
                p++;
            }
        }
        arg_buf[ai] = '\0';
        if (ai > 0 && rm_target(arg_buf, is_recursive, is_force, is_verbose) != 0)
            ret = 1;
    }
    if (ret != 0)
        fprintf(stderr, "\n");
    return ret;
}

// end
