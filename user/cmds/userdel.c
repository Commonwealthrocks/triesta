// userdel.c
// last updated: 21/12/2026
#include <errno.h>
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
    static const char *const usage[] = {"userdel [options] <username>"};
    static const struct cmd_opt_doc opts[] = {
        {"-r, --remove-home", "remove user home directory (/Users/<user>)"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"userdel", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static int rm_recursive(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0)
    {
        if (errno == ENOENT)
            return 0;
        cmd__err_errno_line("userdel", errno, "cannot stat '%s'", path);
        return -1;
    }
    if ((st.mode & 0170000U) == 0120000U)
    {
        if (unlink(path) != 0)
        {
            cmd__err_errno_line("userdel", errno, "failed to delete '%s'", path);
            return -1;
        }
        return 0;
    }
    if (st.is_dir)
    {
        struct tin_dirent *entries = (struct tin_dirent *)malloc(sizeof(struct tin_dirent) * 1024);
        if (!entries)
        {
            cmd__err_errno_line("userdel", ENOMEM, "cannot read directory '%s'", path);
            return -1;
        }
        int err = 0;
        for (;;)
        {
            int count = triesta_readdir(path, entries, 1024);
            if (count < 0)
            {
                cmd__err_errno_line("userdel", errno, "cannot read directory '%s'", path);
                err = -1;
                break;
            }
            if (count == 0)
                break;
            int attempted = 0;
            int had_err = 0;
            for (int i = 0; i < count; i++)
            {
                if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0)
                    continue;
                attempted++;
                char subpath[512];
                cmd__join_path(subpath, sizeof(subpath), path, entries[i].name);
                if (rm_recursive(subpath) != 0)
                    had_err = 1;
            }
            if (had_err)
                err = -1;
            if (count < 1024 || attempted == 0 || had_err)
                break;
        }
        free(entries);
        if (err != 0)
            return -1;
        if (rmdir(path) != 0)
        {
            cmd__err_errno_line("userdel", errno, "failed to remove '%s'", path);
            return -1;
        }
        return 0;
    }
    if (unlink(path) != 0)
    {
        cmd__err_errno_line("userdel", errno, "failed to remove '%s'", path);
        return -1;
    }
    return 0;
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
        if (is_help_flag(argv[i]))
        {
            print_help();
            return 0;
        }
        if (strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "--remove") == 0 || strcmp(argv[i], "--remove-home") == 0)
            should_rm_home = true;
        else if (!is_switch_or_flag(argv[i]))
            target_user = argv[i];
    }
    if (!target_user)
    {
        cmd__usage_err("userdel", "missing username operand");
        return 1;
    }
    if (getuid() != 0)
    {
        cmd__err("userdel", "permission denied; root privileges required (try 'krnl userdel')");
        return 1;
    }
    if (strcmp(target_user, "root") == 0)
    {
        cmd__err("userdel", "cannot delete user 'root'");
        return 1;
    }
    char cur_user[32] = {0};
    getusername(cur_user, sizeof(cur_user));
    if (strcmp(target_user, cur_user) == 0)
    {
        cmd__err("userdel", "cannot delete currently logged in user '%s'", target_user);
        return 1;
    }
    int uid = ini_get_int(USERS_CONF, target_user, "uid", -1, 0, 65535);
    if (uid < 0)
    {
        cmd__err("userdel", "user '%s' does not exist", target_user);
        return 1;
    }
    if (ini_delete_section(USERS_CONF, target_user) != 0)
    {
        cmd__err("userdel", "failed to remove section from %s", USERS_CONF);
        return 1;
    }
    cmd__info_line("userdel", "user '%s' (UID %d) deleted successfully", target_user, uid);
    if (should_rm_home)
    {
        char home_path[128];
        snprintf(home_path, sizeof(home_path), "/Users/%s", target_user);
        if (rm_recursive(home_path) != 0)
        {
            cmd__err("userdel", "failed to remove home directory '%s'", home_path);
            return 1;
        }
        cmd__info("userdel", "removed home directory '%s'", home_path);
    }
    else
        cmd__info("userdel", "home directory '/Users/%s' preserved (use 'userdel -r' to remove)", target_user);
    return 0;
}

// end