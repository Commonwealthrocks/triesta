// chown.c
// last updated: 26/12/2026
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {
        "chown [options] <owner>[:<group>] <file...>",
        "chown [options] <owner>[.<group>] <file...>",
        "chown [options] :<group> <file...>"};
    static const struct cmd_opt_doc opts[] = {
        {"-R, -r", "change files and directories recursively"},
        {"-v", "output a diagnostic for every file processed"},
        {"-c", "report only when a change is made"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"chown", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static struct cmd_dir_guard chown_guard__;
static int apply_chown(const char *path, u32 target_uid, u32 target_gid, bool is_recursive, bool is_verbose, bool is_changes)
{
    struct stat st;
    int fd = -1;
    if (is_recursive)
    {
        fd = open(path, O_RDONLY | O_NOFOLLOW);
        if (fd < 0)
        {
            if (errno == ELOOP)
                return 0;
            if (lstat(path, &st) != 0)
            {
                cmd__err_errno_line("chown", errno, "cannot access '%s'", path);
                return 1;
            }
            if (S_ISLNK(st.mode))
                return 0;
        }
        else if (fstat(fd, &st) != 0)
        {
            int se = errno;
            close(fd);
            cmd__err_errno_line("chown", se, "cannot access '%s'", path);
            return 1;
        }
    }
    else if (stat(path, &st) != 0)
    {
        cmd__err_errno_line("chown", errno, "cannot access '%s'", path);
        return 1;
    }
    u32 final_uid = (target_uid == (u32)-1) ? st.uid : target_uid;
    u32 final_gid = (target_gid == (u32)-1) ? st.gid : target_gid;
    bool is_changed = (st.uid != final_uid || st.gid != final_gid);
    int res = (fd >= 0) ? fchown(fd, (uid_t)final_uid, (gid_t)final_gid) : chown(path, (uid_t)final_uid, (gid_t)final_gid);
    if (fd >= 0)
        close(fd);
    int ret = 0;
    if (res < 0)
    {
        cmd__err_errno_line("chown", errno, "changing ownership of '%s'", path);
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
            cmd__info_line("chown", "changed ownership of '%s' from %s:%s to %s:%s", path, ou, og, nu, ng);
        else if (is_verbose)
            cmd__info_line("chown", "ownership of '%s' retained as %s:%s", path, ou, og);
    }
    if (is_recursive && st.is_dir && !cmd__is_drives_root_dir(path) &&
        cmd__walk_enter(&chown_guard__, path, false))
    {
        int count = 0;
        struct tin_dirent *entries = cmd__alloc_readdir("chown", path, 1024, &count, &ret);
        if (entries)
        {
            for (int i = 0; i < count; i++)
            {
                if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0 || strcmp(entries[i].name, "lost+found") == 0)
                    continue;
                char subpath[PATH_MAX];
                cmd__join_path(subpath, sizeof(subpath), path, entries[i].name);
                if (apply_chown(subpath, target_uid, target_gid, is_recursive, is_verbose, is_changes) != 0)
                    ret = 1;
            }
            free(entries);
        }
        cmd__walk_leave(&chown_guard__);
    }
    return ret;
}
int main(int argc, char **argv)
{
    bool is_recursive = false;
    bool is_verbose = false;
    bool is_changes = false;
    const char *spec_str = NULL;
    const char **files = (const char **)malloc(sizeof(char *) * (usize)(argc > 1 ? argc : 1));
    if (!files)
    {
        cmd__err_errno("chown", ENOMEM, "out of memory");
        return 1;
    }
    int num_files = 0;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (is_help_flag(arg))
        {
            print_help();
            return 0;
        }
        if (arg[0] == '-' && arg[1] != '\0' && arg[1] != '-')
        {
            bool r = is_recursive, v = is_verbose, c = is_changes, ok = true;
            for (int j = 1; arg[j]; j++)
            {
                if (arg[j] == 'R' || arg[j] == 'r')
                    r = true;
                else if (arg[j] == 'v')
                    v = true;
                else if (arg[j] == 'c')
                    c = true;
                else
                {
                    ok = false;
                    break;
                }
            }
            if (ok)
            {
                is_recursive = r;
                is_verbose = v;
                is_changes = c;
            }
            else if (!spec_str)
                spec_str = arg;
            else
                files[num_files++] = arg;
        }
        else if (!spec_str)
            spec_str = arg;
        else
            files[num_files++] = arg;
    }
    if (!spec_str || num_files == 0)
    {
        free(files);
        cmd__usage_err("chown", "missing owner or file operand");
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
        cmd__err("chown", "invalid user '%s'", owner_str);
        return 1;
    }
    if (group_str[0] != '\0' && cmd__grp_gid(group_str, &target_gid) != 0)
    {
        cmd__err("chown", "invalid group '%s'", group_str);
        return 1;
    }
    int ret = 0;
    for (int i = 0; i < num_files; i++)
    {
        if (apply_chown(files[i], target_uid, target_gid, is_recursive, is_verbose, is_changes) != 0)
            ret = 1;
    }
    if (ret == 0 && is_verbose)
        printf("\n");
    if (ret != 0)
        fprintf(stderr, "\n");
    return ret;
}

// end