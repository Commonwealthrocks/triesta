// mv.c
// last updated: 29/11/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static const char *fetch_basename(const char *path)
{
    const char *base = path;
    for (int i = 0; path[i]; i++)
    {
        if (is_path_sep(path[i]))
            base = &path[i + 1];
    }
    return base;
}
int main(int argc, char **argv)
{
    bool is_force = false;
    bool is_verbose = false;
    bool end_opts = false;
    const char *targets[128];
    int num_targets = 0;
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
                static const char *const usage[] = {"mv [options] <source...> <destination>"};
                static const struct cmd_opt_doc opts[] = {
                    {"-f, -y, --force, /f, /y", "force overwrite destination files"},
                    {"-v, --verbose, /v, /V", "explain what is being done"},
                    {"-h, --help, /?, /h", "display this help and exit"}};
                static const struct cmd_help_spec spec = {"mv", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
                cmd__print_help(&spec);
                return 0;
            }
            if (strcmp(a, "--force") == 0 || strcmp(a, "/f") == 0 || strcmp(a, "/y") == 0 || strcmp(a, "/Y") == 0 || strcmp(a, "/F") == 0)
            {
                is_force = true;
                continue;
            }
            if (strcmp(a, "--verbose") == 0 || strcmp(a, "/v") == 0 || strcmp(a, "/V") == 0)
            {
                is_verbose = true;
                continue;
            }
            if (a[0] == '-' && a[1] != '\0' && a[1] != '-')
            {
                bool f = is_force, v = is_verbose, ok = true;
                for (int j = 1; a[j]; j++)
                {
                    if (a[j] == 'f' || a[j] == 'y')
                        f = true;
                    else if (a[j] == 'v')
                        v = true;
                    else
                    {
                        ok = false;
                        break;
                    }
                }
                if (ok)
                {
                    is_force = f;
                    is_verbose = v;
                    continue;
                }
            }
        }
        if (num_targets < 128)
            targets[num_targets++] = a;
    }
    if (num_targets < 2)
    {
        cmd__usage_err("mv", "missing file operand");
        return 1;
    }
    (void)is_force;
    const char *dst = targets[num_targets - 1];
    struct stat st_dst;
    bool is_dst_dir = (stat(dst, &st_dst) == 0 && st_dst.is_dir);
    if (num_targets > 2 && !is_dst_dir)
    {
        cmd__err("mv", "target '%s' is not a directory", dst);
        return 1;
    }
    int errs = 0;
    bool printed_info = false;
    for (int s = 0; s < num_targets - 1; s++)
    {
        const char *src = targets[s];
        char final_dst[256];
        if (is_dst_dir)
            cmd__join_path(final_dst, sizeof(final_dst), dst, fetch_basename(src));
        else
            snprintf(final_dst, sizeof(final_dst), "%s", dst);
        if (rename(src, final_dst) != 0)
        {
            cmd__err_errno_line("mv", errno, "cannot move '%s' to '%s'", src, final_dst);
            errs++;
        }
        else if (is_verbose)
        {
            cmd__info_line("mv", "moved '%s' -> '%s'", src, final_dst);
            printed_info = true;
        }
    }
    if (printed_info)
        printf("\n");
    if (errs > 0)
        fprintf(stderr, "\n");
    return errs > 0 ? 1 : 0;
}

// end