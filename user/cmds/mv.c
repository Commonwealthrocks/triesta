// mv.c
// last updated: 17/11/2026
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
    const char *targets[128];
    int num_targets = 0;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-f") == 0 || strcmp(argv[i], "/f") == 0 || strcmp(argv[i], "-y") == 0 || strcmp(argv[i], "/y") == 0 || strcmp(argv[i], "/Y") == 0 || strcmp(argv[i], "/F") == 0)
            is_force = true;
        else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "/v") == 0 || strcmp(argv[i], "/V") == 0)
            is_verbose = true;
        else if (is_help_flag(argv[i]))
        {
            printf("usage: mv [options] <source...> <destination>\n\n");
            printf("Options:\n");
            printf("  -f, /y, /f, -y  Force overwrite destination files\n");
            printf("  -v, /v          Explain what is being done\n");
            printf("  -h, /?, --help  Show this help message\n\n");
            return 0;
        }
        else if (num_targets < 128)
            targets[num_targets++] = argv[i];
    }
    if (num_targets < 2)
    {
        printf("Usage: mv [-f | /y] [-v | /v] <source...> <destination>\n");
        printf("move or rename files and directories.\n\n");
        return 1;
    }
    (void)is_force;
    const char *dst = targets[num_targets - 1];
    struct stat st_dst;
    bool is_dst_dir = (stat(dst, &st_dst) == 0 && st_dst.is_dir);
    if (num_targets > 2 && !is_dst_dir)
    {
        printf("\033[31mmv:\033[0m target '%s' is not a directory.\n\n", dst);
        return 1;
    }
    int errs = 0;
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
            printf("\033[31mmv:\033[0m cannot move '%s' to '%s': %s.\n\n", src, final_dst, strerror(errno));
            errs++;
        }
        else if (is_verbose)
            printf("\033[32mmv:\033[0m moved '%s' -> '%s'.\n\n", src, final_dst);
    }
    return errs > 0 ? 1 : 0;
}

// end