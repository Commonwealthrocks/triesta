// install.c
// last updated: 26/12/2026
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static int mk_parents(const char *path, mode_t mode)
{
    char tmp[PATH_MAX];
    usize len = strlen(path);
    if (len >= sizeof(tmp))
        return -1;
    strcpy(tmp, path);
    for (usize i = 1; i < len; i++)
    {
        if (tmp[i] == '/')
        {
            tmp[i] = '\0';
            mkdir(tmp, 0755);
            tmp[i] = '/';
        }
    }
    if (mkdir(tmp, mode) != 0 && errno != EEXIST)
        return -1;
    chmod(tmp, mode);
    return 0;
}
static const char *path_base(const char *p)
{
    const char *sep = strrchr(p, '/');
    return sep ? (sep + 1) : p;
}
static int install_file(const char *src, const char *dst, mode_t mode, bool is_verbose)
{
    int in_fd = open(src, O_RDONLY);
    if (in_fd < 0)
    {
        cmd__err_errno("install", errno, "cannot open '%s'", src);
        return 1;
    }
    unlink(dst);
    int out_fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (out_fd < 0)
    {
        cmd__err_errno("install", errno, "cannot create '%s'", dst);
        close(in_fd);
        return 1;
    }
    u8 buf[8192];
    int n;
    int ret = 0;
    while ((n = read(in_fd, buf, sizeof(buf))) > 0)
    {
        int off = 0;
        while (off < n)
        {
            int w = write(out_fd, buf + off, (u32)(n - off));
            if (w <= 0)
            {
                cmd__err_errno("install", errno, "write error on '%s'", dst);
                ret = 1;
                break;
            }
            off += w;
        }
        if (ret != 0)
            break;
    }
    close(in_fd);
    close(out_fd);
    chmod(dst, mode);
    if (ret == 0 && is_verbose)
        printf("'%s' -> '%s'\n", src, dst);
    return ret;
}
int main(int argc, char **argv)
{
    bool is_dir_mode = false;
    bool is_create_leading = false;
    bool is_verbose = false;
    mode_t mode = 0755;
    const char *target_dir = NULL;
    const char **args = (const char **)malloc(sizeof(char *) * (usize)(argc > 1 ? argc : 1));
    if (!args)
    {
        cmd__err_errno("install", ENOMEM, "out of memory");
        return 1;
    }
    int nargs = 0;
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
            static const char *const usage[] = {"install [-d] [-D] [-m mode] [-v] [-t dir] <src...> [dst]"};
            static const struct cmd_opt_doc opts[] = {
                {"-d", "create all components of specified directories"},
                {"-D", "create leading components of destination"},
                {"-m <mode>", "set permission mode (octal, default 0755)"},
                {"-t <dir>", "copy all source arguments into dir"},
                {"-v", "print each installed file or directory"}};
            static const struct cmd_help_spec spec = {"install", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (!end_opts && a[0] == '-' && a[1] != '\0' && a[1] != '-')
        {
            for (int k = 1; a[k]; k++)
            {
                if (a[k] == 'd')
                    is_dir_mode = true;
                else if (a[k] == 'D')
                    is_create_leading = true;
                else if (a[k] == 'v')
                    is_verbose = true;
                else if (a[k] == 'c' || a[k] == 'C' || a[k] == 'p' || a[k] == 's')
                    continue;
                else if (a[k] == 'm')
                {
                    const char *ms = a[k + 1] ? (a + k + 1) : ((i + 1 < argc) ? argv[++i] : NULL);
                    if (ms)
                        mode = (mode_t)strtol(ms, NULL, 8);
                    break;
                }
                else if (a[k] == 't')
                {
                    target_dir = a[k + 1] ? (a + k + 1) : ((i + 1 < argc) ? argv[++i] : NULL);
                    break;
                }
                else if (a[k] == 'o' || a[k] == 'g' || a[k] == 'S')
                {
                    if (!a[k + 1] && i + 1 < argc)
                        i++;
                    break;
                }
            }
            continue;
        }
        args[nargs++] = a;
    }
    if (is_dir_mode)
    {
        int ret = 0;
        for (int i = 0; i < nargs; i++)
        {
            if (mk_parents(args[i], mode) != 0)
            {
                cmd__err_errno("install", errno, "cannot create directory '%s'", args[i]);
                ret = 1;
            }
            else if (is_verbose)
                printf("install: created directory '%s'\n", args[i]);
        }
        free(args);
        return ret;
    }
    if (target_dir)
    {
        mk_parents(target_dir, 0755);
        int ret = 0;
        for (int i = 0; i < nargs; i++)
        {
            char dst[PATH_MAX];
            cmd__join_path(dst, sizeof(dst), target_dir, path_base(args[i]));
            if (install_file(args[i], dst, mode, is_verbose) != 0)
                ret = 1;
        }
        free(args);
        return ret;
    }
    if (nargs < 2)
    {
        free(args);
        cmd__usage_err("install", "missing file operand");
        return 1;
    }
    const char *dst = args[nargs - 1];
    struct stat st;
    bool dst_is_dir = (stat(dst, &st) == 0 && (st.is_dir || S_ISDIR(st.st_mode)));
    if (nargs > 2 && !dst_is_dir)
    {
        cmd__err("install", "target '%s' is not a directory", dst);
        free(args);
        return 1;
    }
    int ret = 0;
    for (int i = 0; i < nargs - 1; i++)
    {
        char full[PATH_MAX];
        const char *out_path = dst;
        if (dst_is_dir)
        {
            cmd__join_path(full, sizeof(full), dst, path_base(args[i]));
            out_path = full;
        }
        else if (is_create_leading)
        {
            snprintf(full, sizeof(full), "%s", dst);
            char *sl = strrchr(full, '/');
            if (sl && sl > full)
            {
                *sl = '\0';
                mk_parents(full, 0755);
            }
        }
        if (install_file(args[i], out_path, mode, is_verbose) != 0)
            ret = 1;
    }
    free(args);
    return ret;
}

// end