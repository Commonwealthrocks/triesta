// userdel.c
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
    printf("Usage: userdel [-r] <username>\n");
    printf("Delete a user account from TriestaOS.\n\n");
    printf("Options:\n");
    printf("  -r, --remove-home  Remove the user's home directory (/Users/<user>)\n");
    printf("  -h, /?             Display this help information\n\n");
}
static int rm_recursive(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return 0;
    if (st.is_dir)
    {
        struct tin_dirent entries[64];
        int count = triesta_readdir(path, entries, 64);
        if (count > 0)
        {
            for (int i = 0; i < count; i++)
            {
                if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0)
                    continue;
                char subpath[256];
                cmd__join_path(subpath, sizeof(subpath), path, entries[i].name);
                rm_recursive(subpath);
            }
        }
    }
    return unlink(path);
}
int main(int argc, char **argv)
{
    if (argc < 2)
    {
        print_help();
        return 1;
    }
    bool should_rm_home = false;
    const char *target_user = NULL;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "/?") == 0 || strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0)
        {
            print_help();
            return 0;
        }
        if (strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "--remove") == 0 || strcmp(argv[i], "--remove-home") == 0 || strcmp(argv[i], "/r") == 0 || strcmp(argv[i], "/s") == 0)
            should_rm_home = true;
        else if (argv[i][0] != '-' && argv[i][0] != '/')
            target_user = argv[i];
    }
    if (!target_user)
    {
        print_help();
        return 1;
    }
    if (getuid() != 0)
    {
        printf("userdel: permission denied; root privileges required (try 'krnl userdel').\n\n");
        return 1;
    }
    if (strcmp(target_user, "root") == 0)
    {
        printf("userdel: cannot delete user 'root'.\n\n");
        return 1;
    }
    char cur_user[32] = {0};
    getusername(cur_user, sizeof(cur_user));
    if (strcmp(target_user, cur_user) == 0)
    {
        printf("userdel: cannot delete currently logged in user '%s'.\n\n", target_user);
        return 1;
    }
    int uid = ini_get_int(USERS_CONF, target_user, "uid", -1, 0, 65535);
    if (uid < 0)
    {
        printf("userdel: user '%s' does not exist.\n\n", target_user);
        return 1;
    }
    if (ini_delete_section(USERS_CONF, target_user) != 0)
    {
        printf("userdel: failed to remove section from %s\n\n", USERS_CONF);
        return 1;
    }
    printf("userdel: user '%s' (UID %d) deleted successfully.\n\n", target_user, uid);
    if (should_rm_home)
    {
        char home_path[128];
        snprintf(home_path, sizeof(home_path), "/Users/%s", target_user);
        rm_recursive(home_path);
        printf("userdel: removed home directory '%s'.\n\n", home_path);
    }
    else
        printf("userdel: note: home directory '/Users/%s' preserved (use 'userdel -r' to remove).\n\n", target_user);
    return 0;
}

// end