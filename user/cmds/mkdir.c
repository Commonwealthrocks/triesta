// mkdir.c
// last updated: 28/11/2026
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static bool has_illegal_chars(const char *path)
{
    const char *p = path;
    while (*p == '/' || *p == '\\')
        p++;
    if (((p[0] >= 'a' && p[0] <= 'z') || (p[0] >= 'A' && p[0] <= 'Z')) && p[1] == ':' &&
        (p[2] == '\0' || p[2] == '/' || p[2] == '\\'))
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
static int mk_parents(const char *path)
{
    char tmp[256];
    usize len = strlen(path);
    if (len >= sizeof(tmp))
        return -err_nametoolong;
    strcpy(tmp, path);
    for (usize i = 1; i < len; i++)
    {
        if (tmp[i] == '/' || tmp[i] == '\\')
        {
            char saved = tmp[i];
            tmp[i] = '\0';
            mkdir(tmp, 0755);
            tmp[i] = saved;
        }
    }
    return mkdir(tmp, 0755);
}
int main(int argc, char **argv)
{
    bool is_parents = false;
    const char *dirs[128];
    int num_dirs = 0;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-p") == 0 || strcmp(argv[i], "/p") == 0 || strcmp(argv[i], "/P") == 0)
        {
            is_parents = true;
        }
        else if (is_help_flag(argv[i]))
        {
            static const char *const usage[] = {"mkdir [options] <directory> [dirs...]"};
            static const struct cmd_opt_doc opts[] = {{"-p, /p, /P", "create intermediate parent directories as needed"}, {"-h, --help, /?, /h", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"mkdir", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        else if (num_dirs < 128)
        {
            dirs[num_dirs++] = argv[i];
        }
    }
    if (num_dirs == 0)
    {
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
        int err = is_parents ? mk_parents(dirs[i]) : mkdir(dirs[i], 0755);
        if (err != 0)
        {
            int saved_err = errno;
            struct stat st;
            if (is_parents && stat(dirs[i], &st) == 0 && st.is_dir)
            {
                continue;
            }
            cmd__err_errno_line("mkdir", saved_err, "cannot create directory '%s'", dirs[i]);
            ret = 1;
        }
    }
    if (ret != 0)
        fprintf(stderr, "\n");
    return ret;
}

// end