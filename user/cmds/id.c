// id.c
// last updated: 02/12/2026
#include <ini.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#define USERS_CONF "/System/Configuration/users.ini"
static void print_help(void)
{
    static const char *const usage[] = {"id [options] [username]"};
    static const struct cmd_opt_doc opts[] = {
        {"-u, /u", "print effective user ID"},
        {"-g, /g", "print effective group ID"},
        {"-n, /n", "print name instead of numeric ID (with -u or -g)"},
        {"-r, /r", "print real ID instead of effective ID (with -u)"},
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"id", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    bool is_only_u = false;
    bool is_only_g = false;
    bool is_name_only = false;
    bool is_real_id = false;
    const char *target = NULL;
    for (int i = 1; i < argc; i++)
    {
        if (is_help_flag(argv[i]))
        {
            print_help();
            return 0;
        }
        if (strcmp(argv[i], "-u") == 0 || cmd__match_slash_ci(argv[i], "u"))
            is_only_u = true;
        else if (strcmp(argv[i], "-g") == 0 || cmd__match_slash_ci(argv[i], "g"))
            is_only_g = true;
        else if (strcmp(argv[i], "-n") == 0 || cmd__match_slash_ci(argv[i], "n"))
            is_name_only = true;
        else if (strcmp(argv[i], "-r") == 0 || cmd__match_slash_ci(argv[i], "r"))
            is_real_id = true;
        else if (strcmp(argv[i], "-un") == 0 || strcmp(argv[i], "-nu") == 0)
        {
            is_only_u = true;
            is_name_only = true;
        }
        else if (strcmp(argv[i], "-gn") == 0 || strcmp(argv[i], "-ng") == 0)
        {
            is_only_g = true;
            is_name_only = true;
        }
        else
            target = argv[i];
    }
    u32 uid = 0, euid = 0, gid = 0;
    char uname[32] = {0};
    char euname[32] = {0};
    char gname[32] = {0};
    char role[32] = {0};
    if (target)
    {
        if (cmd__grp_uid(target, &uid) != 0)
        {
            cmd__err("id", "'%s': no such user", target);
            return 1;
        }
        euid = uid;
        gid = uid;
        cmd__uid_to_name(uid, uname, sizeof(uname));
        snprintf(euname, sizeof(euname), "%s", uname);
        cmd__gid_to_name(gid, gname, sizeof(gname));
    }
    else
    {
        uid = (u32)getuid();
        euid = (u32)geteuid();
        gid = uid;
        if (getusername(uname, sizeof(uname)) != 0 || !uname[0])
            cmd__uid_to_name(uid, uname, sizeof(uname));
        cmd__uid_to_name(euid, euname, sizeof(euname));
        cmd__gid_to_name(gid, gname, sizeof(gname));
    }
    ini_get_string(USERS_CONF, euname, "role", role, sizeof(role), (euid == 0) ? "admin" : "user");
    if (is_only_u)
    {
        u32 v = is_real_id ? uid : euid;
        if (is_name_only)
            printf("%s\n", is_real_id ? uname : euname);
        else
            printf("%u\n", v);
        cmd__tty_gap();
        return 0;
    }
    if (is_only_g)
    {
        if (is_name_only)
            printf("%s\n", gname);
        else
            printf("%u\n", gid);
        cmd__tty_gap();
        return 0;
    }
    if (euid != uid)
        printf("uid=%u(%s) gid=%u(%s) euid=%u(%s) role=%s\n", uid, uname, gid, gname, euid, euname, role);
    else
        printf("uid=%u(%s) gid=%u(%s) role=%s\n", uid, uname, gid, gname, role);
    cmd__tty_gap();
    return 0;
}

// end