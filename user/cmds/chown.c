// chown.c
// last updated: 17/11/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static void print_help(void)
{
    printf("Usage: chown [options] <owner>[:<group>] <file...>\n");
    printf("       chown [options] <owner>[.<group>] <file...>\n");
    printf("       chown [options] :<group> <file...>\n");
    printf("Change the user and/or group ownership of each FILE.\n\n");
    printf("Options (supports both UNIX; and DOS / switches):\n");
    printf("  -R, -r, /s, /S, /r, /R  Change files and directories recursively\n");
    printf("  -v, /v, /V              Output a diagnostic for every file processed\n");
    printf("  -c, /c                  Report only when a change is made\n");
    printf("  -h, --help, /?, /h      Display this help message and exit\n\n");
}
static int apply_chown(const char *path, u32 target_uid, u32 target_gid, bool is_recursive, bool is_verbose, bool is_changes)
{
    struct stat st;
    if (stat(path, &st) != 0)
    {
        printf("\033[31mchown:\033[0m cannot access '%s': %s\n", path, strerror(errno));
        return 1;
    }
    u32 final_uid = (target_uid == (u32)-1) ? st.uid : target_uid;
    u32 final_gid = (target_gid == (u32)-1) ? st.gid : target_gid;
    bool is_changed = (st.uid != final_uid || st.gid != final_gid);
    int res = chown(path, (uid_t)final_uid, (gid_t)final_gid);
    int ret = 0;
    if (res < 0)
    {
        printf("\033[31mchown:\033[0m changing ownership of '%s': %s\n\n", path, strerror(errno));
        ret = 1;
    }
    else
    {
        char ou[32], og[32], nu[32], ng[32];
        cmd__uid_to_name(st.uid, ou, sizeof(ou));
        cmd__gid_to_name(st.gid, og, sizeof(og));
        cmd__uid_to_name(final_uid, nu, sizeof(nu));
        cmd__gid_to_name(final_gid, ng, sizeof(ng));
        if (is_changed && (is_verbose || is_changes))
            printf("changed ownership of '%s' from %s:%s to %s:%s\n", path, ou, og, nu, ng);
        else if (is_verbose)
            printf("ownership of '%s' retained as %s:%s\n", path, ou, og);
    }
    if (is_recursive && st.is_dir)
    {
        struct tin_dirent entries[128];
        int count = triesta_readdir(path, entries, 128);
        if (count >= 0)
        {
            for (int i = 0; i < count; i++)
            {
                if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0 || strcmp(entries[i].name, "lost+found") == 0)
                    continue;
                char subpath[256];
                cmd__join_path(subpath, sizeof(subpath), path, entries[i].name);
                if (apply_chown(subpath, target_uid, target_gid, is_recursive, is_verbose, is_changes) != 0)
                    ret = 1;
            }
        }
    }
    return ret;
}
int main(int argc, char **argv)
{
    bool is_recursive = false;
    bool is_verbose = false;
    bool is_changes = false;
    const char *spec_str = NULL;
    const char *files[128];
    int num_files = 0;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (is_help_flag(arg))
        {
            print_help();
            return 0;
        }
        if (strcmp(arg, "-R") == 0 || strcmp(arg, "-r") == 0 || strcmp(arg, "/r") == 0 || strcmp(arg, "/R") == 0 || strcmp(arg, "/s") == 0 || strcmp(arg, "/S") == 0)
            is_recursive = true;
        else if (strcmp(arg, "-v") == 0 || strcmp(arg, "/v") == 0 || strcmp(arg, "/V") == 0)
            is_verbose = true;
        else if (strcmp(arg, "-c") == 0 || strcmp(arg, "/c") == 0)
            is_changes = true;
        else if (!spec_str)
            spec_str = arg;
        else if (num_files < 128)
            files[num_files++] = arg;
    }
    if (!spec_str || num_files == 0)
    {
        printf("chown: missing owner or file operand\n");
        printf("Try 'chown --help' or 'chown /?' for more information.\n\n");
        return 1;
    }
    char owner_str[64] = {0};
    char group_str[64] = {0};
    const char *sep = strchr(spec_str, ':');
    if (!sep)
        sep = strchr(spec_str, '.');
    if (sep)
    {
        int olen = (int)(sep - spec_str);
        if (olen >= 64)
            olen = 63;
        if (olen > 0)
        {
            memcpy(owner_str, spec_str, (usize)olen);
            owner_str[olen] = '\0';
        }
        strncpy(group_str, sep + 1, 63);
        group_str[63] = '\0';
    }
    else
    {
        strncpy(owner_str, spec_str, 63);
        owner_str[63] = '\0';
    }
    u32 target_uid = (u32)-1;
    u32 target_gid = (u32)-1;
    if (owner_str[0] != '\0' && cmd__grp_uid(owner_str, &target_uid) != 0)
    {
        printf("\033[31mchown:\033[0m invalid user '%s'\n\n", owner_str);
        return 1;
    }
    if (group_str[0] != '\0' && cmd__grp_gid(group_str, &target_gid) != 0)
    {
        printf("\033[31mchown:\033[0m invalid group '%s'\n\n", group_str);
        return 1;
    }
    int ret = 0;
    for (int i = 0; i < num_files; i++)
    {
        if (apply_chown(files[i], target_uid, target_gid, is_recursive, is_verbose, is_changes) != 0)
            ret = 1;
    }
    return ret;
}

// end