// mkdir.c
// last updated: 26/12/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static bool has_illegal_chars(const char *path)
{
    const char *p = path;
    while (*p == '/')
        p++;
    if (((p[0] >= 'a' && p[0] <= 'z') || (p[0] >= 'A' && p[0] <= 'Z')) && p[1] == ':' &&
        (p[2] == '\0' || p[2] == '/'))
        p += 2;
    else
        p = path;
    while (*p)
    {
        u8 c = (u8)*p;
        if (c < 32)
            return true;
        if (c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' || c == ':')
            return true;
        p++;
    }
    return false;
}
static int mk_parents(const char *path, mode_t mode)
{
    char tmp[PATH_MAX];
    usize len = strlen(path);
    if (len >= sizeof(tmp))
        return -err_nametoolong;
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
    return mkdir(tmp, mode);
}
int main(int argc, char **argv)
{
    bool is_parents = false;
    bool is_verbose = false;
    mode_t mode = 0755;
    bool end_opts = false;
    const char **dirs = (const char **)malloc(sizeof(char *) * (usize)(argc > 1 ? argc : 1));
    if (!dirs)
    {
        cmd__err_errno("mkdir", ENOMEM, "out of memory");
        return 1;
    }
    int num_dirs = 0;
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
            static const char *const usage[] = {"mkdir [options] <directory> [dirs...]"};
            static const struct cmd_opt_doc opts[] = {
                {"-p, --parents", "create intermediate parent directories as needed"},
                {"-m <mode>", "set file mode (octal)"},
                {"-v", "print a message for each created directory"},
                {"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"mkdir", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (!end_opts && strcmp(a, "--parents") == 0)
        {
            is_parents = true;
            continue;
        }
        if (!end_opts && a[0] == '-' && a[1] != '\0' && a[1] != '-')
        {
            for (int k = 1; a[k]; k++)
            {
                if (a[k] == 'p')
                    is_parents = true;
                else if (a[k] == 'v')
                    is_verbose = true;
                else if (a[k] == 'm')
                {
                    const char *mstr = a[k + 1] ? (a + k + 1) : ((i + 1 < argc) ? argv[++i] : NULL);
                    if (mstr)
                        mode = (mode_t)strtol(mstr, NULL, 8);
                    break;
                }
            }
            continue;
        }
        dirs[num_dirs++] = a;
    }
    if (num_dirs == 0)
    {
        free(dirs);
        cmd__usage_err("mkdir", "missing directory operand");
        return 1;
    }
    int ret = 0;
    for (int i = 0; i < num_dirs; i++)
    {
        if (has_illegal_chars(dirs[i]))
        {
            cmd__err_line("mkdir", "directory name '%s' cannot contain / : * ? \" < > |", dirs[i]);
            ret = 1;
            continue;
        }
        int err = is_parents ? mk_parents(dirs[i], mode) : mkdir(dirs[i], mode);
        if (err != 0)
        {
            int saved_err = errno;
            struct stat st;
            if (is_parents && stat(dirs[i], &st) == 0 && st.is_dir)
                continue;
            cmd__err_errno_line("mkdir", saved_err, "cannot create directory '%s'", dirs[i]);
            ret = 1;
        }
        else if (is_verbose)
        {
            printf("mkdir: created directory '%s'\n", dirs[i]);
        }
    }
    free(dirs);
    if (ret != 0)
        fprintf(stderr, "\n");
    return ret;
}

// end