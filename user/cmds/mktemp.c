// mktemp.c
// last updated: 29/11/2026
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static u64 rng_state__ = 0;
static char rand_alnum(void)
{
    static const char alphabet[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    rng_state__ = rng_state__ * 6364136223846793005ULL + 1442695040888963407ULL;
    return alphabet[(rng_state__ >> 33) % 62];
}
int main(int argc, char **argv)
{
    bool is_dir = false;
    bool is_dry = false;
    bool is_quiet = false;
    bool use_tmpdir = false;
    const char *dir_override = NULL;
    const char *tmpl = NULL;
    for (int i = 1; i < argc; i++)
    {
        const char *a = argv[i];
        if (is_help_flag(a))
        {
            static const char *const usage[] = {"mktemp [-d] [-u] [-q] [-p dir] [template]"};
            static const struct cmd_opt_doc opts[] = {
                {"-d", "create a directory instead of a file"},
                {"-u", "dry run; print name without creating"},
                {"-q", "suppress error messages"},
                {"-p <dir>", "use dir as prefix"}};
            static const struct cmd_help_spec spec = {"mktemp", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (strcmp(a, "-p") == 0 && i + 1 < argc)
        {
            dir_override = argv[++i];
            use_tmpdir = true;
            continue;
        }
        if (a[0] == '-' && a[1] != '\0' && a[1] != '-')
        {
            for (int k = 1; a[k]; k++)
            {
                if (a[k] == 'd')
                    is_dir = true;
                else if (a[k] == 'u')
                    is_dry = true;
                else if (a[k] == 'q')
                    is_quiet = true;
                else if (a[k] == 't')
                    use_tmpdir = true;
            }
            continue;
        }
        tmpl = a;
    }
    if (!tmpl)
    {
        tmpl = "tmp.XXXXXXXXXX";
        use_tmpdir = true;
    }
    char path[1024];
    if (use_tmpdir && strchr(tmpl, '/') == NULL && strchr(tmpl, '\\') == NULL)
    {
        const char *td = dir_override ? dir_override : getenv("TMPDIR");
        if (!td || !td[0])
            td = "/tmp";
        cmd__join_path(path, sizeof(path), td, tmpl);
    }
    else
    {
        snprintf(path, sizeof(path), "%s", tmpl);
    }
    usize len = strlen(path);
    usize x_end = len;
    while (x_end > 0 && path[x_end - 1] != 'X')
        x_end--;
    usize x_start = x_end;
    while (x_start > 0 && path[x_start - 1] == 'X')
        x_start--;
    if (x_end - x_start < 3)
    {
        if (!is_quiet)
            cmd__err("mktemp", "too few X's in template '%s'", path);
        return 1;
    }
    rng_state__ = ((u64)time(NULL) << 32) ^ ((u64)getpid() * 2654435761ULL) ^ (u64)(uintptr_t)&path;
    for (int attempt = 0; attempt < 128; attempt++)
    {
        for (usize j = x_start; j < x_end; j++)
            path[j] = rand_alnum();
        if (is_dry)
        {
            struct stat st;
            if (lstat(path, &st) != 0)
            {
                printf("%s\n", path);
                return 0;
            }
            continue;
        }
        if (is_dir)
        {
            if (mkdir(path, 0700) == 0)
            {
                printf("%s\n", path);
                return 0;
            }
            if (errno != EEXIST)
                break;
        }
        else
        {
            int fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
            if (fd >= 0)
            {
                close(fd);
                printf("%s\n", path);
                return 0;
            }
            if (errno != EEXIST)
                break;
        }
    }
    if (!is_quiet)
        cmd__err_errno("mktemp", errno, "failed to create '%s'", path);
    return 1;
}

// end