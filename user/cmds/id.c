// id.c
// last updated: 17/11/2026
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
    printf("Usage: id [options] [username]\n");
    printf("Print user and group information for the current session or specified user.\n\n");
    printf("Options:\n");
    printf("  -u, /u       Print effective user ID\n");
    printf("  -g, /g       Print effective group ID\n");
    printf("  -n, /n       Print name instead of numeric ID (with -u or -g)\n");
    printf("  -r, /r       Print real ID instead of effective ID (with -u)\n");
    printf("  -h, /?, --help  Display this help and exit\n\n");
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
        if (strcmp(argv[i], "-u") == 0 || strcmp(argv[i], "/u") == 0)
            is_only_u = true;
        else if (strcmp(argv[i], "-g") == 0 || strcmp(argv[i], "/g") == 0)
            is_only_g = true;
        else if (strcmp(argv[i], "-n") == 0 || strcmp(argv[i], "/n") == 0)
            is_name_only = true;
        else if (strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "/r") == 0)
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
            printf("id: '%s': no such user\n\n", target);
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
        return 0;
    }
    if (is_only_g)
    {
        if (is_name_only)
            printf("%s\n", gname);
        else
            printf("%u\n", gid);
        return 0;
    }
    if (euid != uid)
        printf("uid=%u(%s) gid=%u(%s) euid=%u(%s) role=%s\n", uid, uname, gid, gname, euid, euname, role);
    else
        printf("uid=%u(%s) gid=%u(%s) role=%s\n\n", uid, uname, gid, gname, role);
    return 0;
}

// end