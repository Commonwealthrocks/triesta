// ln.c
// last updated: 26/12/2026
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static void print_usage(void)
{
    static const char *const usage[] = {"ln [-sf] <target> [link_name]"};
    static const struct cmd_opt_doc opts[] = {
        {"-s", "create symbolic link instead of hard link"},
        {"-f", "remove existing destination before linking"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"ln", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static const char *path_basename(const char *path)
{
    if (!path)
        return "";
    const char *sep = strrchr(path, '/');
    return sep ? (sep + 1) : path;
}
int main(int argc, char **argv)
{
    bool is_symlink = false;
    bool is_force = false;
    bool is_no_deref = false;
    bool is_verbose = false;
    const char **pos = (const char **)malloc(sizeof(char *) * (usize)(argc > 1 ? argc : 1));
    if (!pos)
    {
        cmd__err_errno("ln", ENOMEM, "out of memory");
        return 1;
    }
    int npos = 0;
    bool end_opts = false;
    for (int i = 1; i < argc; i++)
    {
        const char *a = argv[i];
        if (!end_opts && strcmp(a, "--") == 0)
        {
            end_opts = true;
            continue;
        }
        if (!end_opts && is_help_flag(a))
        {
            print_usage();
            return 0;
        }
        if (!end_opts && a[0] == '-' && a[1] != '\0')
        {
            for (int j = 1; a[j]; j++)
            {
                if (a[j] == 's')
                    is_symlink = true;
                else if (a[j] == 'f')
                    is_force = true;
                else if (a[j] == 'n' || a[j] == 'T')
                    is_no_deref = true;
                else if (a[j] == 'v')
                    is_verbose = true;
                else
                {
                    cmd__err("ln", "invalid option '-%c'", a[j]);
                    return 1;
                }
            }
            continue;
        }
        pos[npos++] = a;
    }
    if (npos < 1)
    {
        free(pos);
        cmd__usage_err("ln", "missing target operand");
        return 1;
    }
    int ret = 0;
    if (npos > 2)
    {
        const char *dst_dir = pos[npos - 1];
        struct stat dst_st;
        int dst_rc = is_no_deref ? lstat(dst_dir, &dst_st) : stat(dst_dir, &dst_st);
        if (dst_rc != 0 || !S_ISDIR(dst_st.mode))
        {
            cmd__err("ln", "target '%s' is not a directory", dst_dir);
            free(pos);
            return 1;
        }
        for (int idx = 0; idx < npos - 1; idx++)
        {
            const char *target = pos[idx];
            const char *b = path_basename(target);
            if (!b || b[0] == '\0')
            {
                cmd__err("ln", "cannot derive link name from '%s'", target);
                ret = 1;
                continue;
            }
            char link_buf[PATH_MAX];
            cmd__join_path(link_buf, sizeof(link_buf), dst_dir, b);
            if (is_force)
            {
                struct stat lst;
                if (lstat(link_buf, &lst) == 0 && unlink(link_buf) != 0)
                {
                    cmd__err_errno("ln", errno, "cannot remove '%s'", link_buf);
                    ret = 1;
                    continue;
                }
            }
            int res = is_symlink ? symlink(target, link_buf) : link(target, link_buf);
            if (res != 0)
            {
                cmd__err_errno("ln", errno, "failed to create %s link '%s'", is_symlink ? "symbolic" : "hard", link_buf);
                ret = 1;
            }
            else if (is_verbose)
                printf("'%s' -> '%s'\n", link_buf, target);
        }
        free(pos);
        return ret;
    }
    const char *target = pos[0];
    char link_buf[PATH_MAX];
    const char *dest = (npos == 2) ? pos[1] : path_basename(target);
    if (!dest || dest[0] == '\0')
    {
        free(pos);
        cmd__err("ln", "invalid destination");
        return 1;
    }
    struct stat st;
    int st_rc = is_no_deref ? lstat(dest, &st) : stat(dest, &st);
    if (st_rc == 0 && S_ISDIR(st.mode))
    {
        const char *b = path_basename(target);
        if (!b || b[0] == '\0')
        {
            free(pos);
            cmd__err("ln", "cannot derive link name from '%s'", target);
            return 1;
        }
        cmd__join_path(link_buf, sizeof(link_buf), dest, b);
        dest = link_buf;
    }
    if (is_force)
    {
        struct stat lst;
        if (lstat(dest, &lst) == 0 && unlink(dest) != 0)
        {
            cmd__err_errno("ln", errno, "cannot remove '%s'", dest);
            free(pos);
            return 1;
        }
    }
    int res = is_symlink ? symlink(target, dest) : link(target, dest);
    if (res != 0)
    {
        cmd__err_errno("ln", errno, "failed to create %s link '%s'", is_symlink ? "symbolic" : "hard", dest);
        free(pos);
        return 1;
    }
    if (is_verbose)
        printf("'%s' -> '%s'\n", dest, target);
    free(pos);
    return 0;
}

// end