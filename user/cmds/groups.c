// groups.c
// last updated: 26/12/2026
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
#include <grp.h>
#include <pwd.h>
#include <unistd.h>
static void print_usage(void)
{
    static const char *const usage[] = {"groups [username...]"};
    static const struct cmd_opt_doc opts[] = {{"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"groups", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static void print_gid_name(gid_t g)
{
    struct group *gr = getgrgid(g);
    if (gr && gr->gr_name && gr->gr_name[0])
        fputs(gr->gr_name, stdout);
    else
        printf("%u", (unsigned)g);
}
static void print_gid_list(const gid_t *gids, int cnt)
{
    for (int i = 0; i < cnt; i++)
    {
        if (i > 0)
            putchar(' ');
        print_gid_name(gids[i]);
    }
    putchar('\n');
}
int main(int argc, char **argv)
{
    int arg_start = argc;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "--") == 0)
        {
            arg_start = i + 1;
            break;
        }
        if (is_help_flag(argv[i]))
        {
            print_usage();
            return 0;
        }
        if (argv[i][0] == '-' && argv[i][1] != '\0')
        {
            cmd__err_line("groups", "invalid option -- '%s'", argv[i]);
            return 1;
        }
        arg_start = i;
        break;
    }
    if (arg_start >= argc)
    {
        gid_t list[256];
        gid_t egid = getegid();
        int n = getgroups(255, list);
        if (n <= 0)
        {
            print_gid_name(egid);
            putchar('\n');
            return 0;
        }
        bool has_egid = false;
        for (int i = 0; i < n; i++)
        {
            if (list[i] == egid)
                has_egid = true;
        }
        if (!has_egid && n < 256)
        {
            memmove(&list[1], &list[0], (usize)n * sizeof(gid_t));
            list[0] = egid;
            n++;
        }
        print_gid_list(list, n);
        return 0;
    }
    int rc = 0;
    bool is_multi = (argc - arg_start) > 1;
    for (int i = arg_start; i < argc; i++)
    {
        struct passwd *pw = getpwnam(argv[i]);
        if (!pw)
        {
            cmd__err_line("groups", "'%s': no such user", argv[i]);
            rc = 1;
            continue;
        }
        gid_t list[256];
        int ng = 256;
        if (getgrouplist(pw->pw_name, pw->pw_gid, list, &ng) < 0)
        {
            list[0] = pw->pw_gid;
            ng = 1;
        }
        if (is_multi)
            printf("%s : ", pw->pw_name);
        print_gid_list(list, ng);
    }
    return rc;
}

// end