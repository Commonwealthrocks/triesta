// ln.c
// last updated: 29/11/2026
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
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"ln", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static const char *path_basename(const char *path)
{
    if (!path)
        return "";
    const char *slash = strrchr(path, '/');
    const char *bslash = strrchr(path, '\\');
    const char *sep = (bslash && (!slash || bslash > slash)) ? bslash : slash;
    return sep ? (sep + 1) : path;
}
int main(int argc, char **argv)
{
    bool is_symlink = false;
    bool is_force = false;
    bool is_no_deref = false;
    bool is_verbose = false;
    const char *pos[2];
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
        if (npos >= 2)
        {
            cmd__err("ln", "too many arguments");
            return 1;
        }
        pos[npos++] = a;
    }
    if (npos < 1)
    {
        cmd__usage_err("ln", "missing target operand");
        return 1;
    }
    const char *target = pos[0];
    char link_buf[1024];
    const char *dest = (npos == 2) ? pos[1] : path_basename(target);
    if (!dest || dest[0] == '\0')
    {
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
            return 1;
        }
    }
    int res = is_symlink ? symlink(target, dest) : link(target, dest);
    if (res != 0)
    {
        cmd__err_errno("ln", errno, "failed to create %s link '%s'", is_symlink ? "symbolic" : "hard", dest);
        return 1;
    }
    if (is_verbose)
        printf("'%s' -> '%s'\n", dest, target);
    return 0;
}

// end