// ln.c
// last updated: 20/11/2026
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static void print_usage(void)
{
    printf("Usage: ln [-sf] <target> [link_name]\n");
    printf("  -s  create symbolic link instead of hard link\n");
    printf("  -f  remove existing destination before linking\n");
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
                else
                {
                    fprintf(stderr, "ln: invalid option -- '%c'\n", a[j]);
                    return 1;
                }
            }
            continue;
        }
        if (npos >= 2)
        {
            fprintf(stderr, "ln: too many arguments\n");
            return 1;
        }
        pos[npos++] = a;
    }
    if (npos < 1)
    {
        print_usage();
        return 1;
    }
    const char *target = pos[0];
    char link_buf[256];
    const char *dest = (npos == 2) ? pos[1] : path_basename(target);
    if (!dest || dest[0] == '\0')
    {
        fprintf(stderr, "ln: invalid destination\n");
        return 1;
    }
    struct stat st;
    if (stat(dest, &st) == 0 && S_ISDIR(st.mode))
    {
        const char *b = path_basename(target);
        if (!b || b[0] == '\0')
        {
            fprintf(stderr, "ln: cannot derive link name from '%s'\n", target);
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
            fprintf(stderr, "ln: cannot remove '%s': %s\n", dest, strerror(errno));
            return 1;
        }
    }
    int res = is_symlink ? symlink(target, dest) : link(target, dest);
    if (res != 0)
    {
        fprintf(stderr, "ln: failed to create %s link '%s': %s\n", is_symlink ? "symbolic" : "hard", dest, strerror(errno));
        return 1;
    }
    return 0;
}

// end
