// rmdir.c
// last updated: 26/12/2026
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static int rm_parents(const char *path, bool is_ignore_nonempty, bool is_verbose)
{
    char tmp[PATH_MAX];
    usize len = strlen(path);
    if (len >= sizeof(tmp))
    {
        cmd__err_errno_line("rmdir", ENAMETOOLONG, "failed to remove '%s'", path);
        return 1;
    }
    memcpy(tmp, path, len + 1);
    while (len > 1 && tmp[len - 1] == '/')
        tmp[--len] = '\0';
    for (;;)
    {
        if (rmdir(tmp) != 0)
        {
            int err = errno;
            if (is_ignore_nonempty && (err == ENOTEMPTY || err == EEXIST))
                return 0;
            cmd__err_errno_line("rmdir", err, "failed to remove '%s'", tmp);
            return 1;
        }
        if (is_verbose)
            printf("rmdir: removing directory, '%s'\n", tmp);
        while (len > 0 && tmp[len - 1] != '/')
            len--;
        while (len > 0 && tmp[len - 1] == '/')
            len--;
        if (len == 0)
            break;
        tmp[len] = '\0';
    }
    return 0;
}
int main(int argc, char **argv)
{
    bool is_parents = false;
    bool is_verbose = false;
    bool is_ignore_nonempty = false;
    bool is_end_opts = false;
    const char **dirs = (const char **)malloc(sizeof(char *) * (usize)(argc > 1 ? argc : 1));
    if (!dirs)
    {
        cmd__err_errno("rmdir", ENOMEM, "out of memory");
        return 1;
    }
    int num_dirs = 0;
    for (int i = 1; i < argc; i++)
    {
        const char *a = argv[i];
        if (!is_end_opts && strcmp(a, "--") == 0)
        {
            is_end_opts = true;
            continue;
        }
        if (!is_end_opts && is_help_flag(a))
        {
            static const char *const usage[] = {"rmdir [options] <directory> [dirs...]"};
            static const struct cmd_opt_doc opts[] = {
                {"-p, --parents", "remove directory and its ancestors"},
                {"--ignore-fail-on-non-empty", "ignore failure caused by non-empty directory"},
                {"-v, --verbose", "output a diagnostic for every directory processed"},
                {"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"rmdir", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (!is_end_opts && strcmp(a, "--parents") == 0)
        {
            is_parents = true;
            continue;
        }
        if (!is_end_opts && strcmp(a, "--verbose") == 0)
        {
            is_verbose = true;
            continue;
        }
        if (!is_end_opts && strcmp(a, "--ignore-fail-on-non-empty") == 0)
        {
            is_ignore_nonempty = true;
            continue;
        }
        if (!is_end_opts && a[0] == '-' && a[1] != '\0' && a[1] != '-')
        {
            for (int k = 1; a[k]; k++)
            {
                if (a[k] == 'p')
                    is_parents = true;
                else if (a[k] == 'v')
                    is_verbose = true;
            }
            continue;
        }
        dirs[num_dirs++] = a;
    }
    if (num_dirs == 0)
    {
        free(dirs);
        cmd__usage_err("rmdir", "missing operand");
        return 1;
    }
    int ret = 0;
    for (int i = 0; i < num_dirs; i++)
    {
        if (is_parents)
        {
            if (rm_parents(dirs[i], is_ignore_nonempty, is_verbose) != 0)
                ret = 1;
            continue;
        }
        if (rmdir(dirs[i]) != 0)
        {
            int err = errno;
            if (is_ignore_nonempty && (err == ENOTEMPTY || err == EEXIST))
                continue;
            cmd__err_errno_line("rmdir", err, "failed to remove '%s'", dirs[i]);
            ret = 1;
        }
        else if (is_verbose)
            printf("rmdir: removing directory, '%s'\n", dirs[i]);
    }
    free(dirs);
    if (ret != 0)
        fprintf(stderr, "\n");
    return ret;
}

// end