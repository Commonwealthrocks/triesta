// stat.c
// last updated: 26/12/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {"stat [options] <file...>"};
    static const struct cmd_opt_doc opts[] = {
        {"-t, --terse", "print information in terse single-line form"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"stat", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static const char *fetch_type_label(const struct stat *st)
{
    if (S_ISDIR(st->st_mode) || st->is_dir)
        return "directory";
    if (S_ISCHR(st->st_mode))
        return "character device";
    if (S_ISBLK(st->st_mode))
        return "block device";
    if (S_ISFIFO(st->st_mode))
        return "fifo";
    if (S_ISLNK(st->st_mode))
        return "symbolic link";
    if (S_ISSOCK(st->st_mode))
        return "socket";
    if (st->size == 0)
        return "regular empty file";
    return "regular file";
}
int main(int argc, char **argv)
{
    bool is_terse = false;
    const char **targets = (const char **)malloc(sizeof(char *) * (usize)(argc > 1 ? argc : 1));
    if (!targets)
        return 1;
    int ntargets = 0;
    for (int i = 1; i < argc; i++)
    {
        if (is_help_flag(argv[i]))
        {
            free(targets);
            print_help();
            return 0;
        }
        if (strcmp(argv[i], "-t") == 0 || strcmp(argv[i], "--terse") == 0)
            is_terse = true;
        else
            targets[ntargets++] = argv[i];
    }
    if (ntargets == 0)
    {
        free(targets);
        cmd__usage_err("stat", "missing operand");
        return 1;
    }
    int ret = 0;
    bool had_terse = false;
    for (int i = 0; i < ntargets; i++)
    {
        const char *path = targets[i];
        struct stat st;
        if (stat(path, &st) != 0)
        {
            cmd__err_errno_line("stat", errno, "cannot stat '%s'", path);
            ret = 1;
            continue;
        }
        u32 fl = 0;
        if (getflags(path, &fl) != 0)
            fl = 0;
        char mode_str[12];
        char uid_name[32], gid_name[32];
        char fl_short[16], fl_long[128];
        char mtime_str[40];
        cmd__fmt_mode(st.st_mode, st.is_dir != 0, mode_str);
        cmd__uid_to_name((u32)st.st_uid, uid_name, sizeof(uid_name));
        cmd__gid_to_name((u32)st.st_gid, gid_name, sizeof(gid_name));
        cmd__fmt_flags_short(fl, fl_short, sizeof(fl_short));
        cmd__fmt_flags_long(fl, fl_long, sizeof(fl_long));
        cmd__fmt_unix_time((u32)st.st_mtime, mtime_str, sizeof(mtime_str));
        if (is_terse)
        {
            printf("%s %u %04o %s %s %s %s\n", path, (u32)st.st_size, (u32)(st.st_mode & 07777U), mode_str, uid_name, gid_name, fl_short);
            had_terse = true;
        }
        else
        {
            printf("  File: %s\n", path);
            printf("  Size: %-10u Blocks: %-8u %s\n", (u32)st.st_size, (u32)st.st_blocks, fetch_type_label(&st));
            printf("Device: %-10u Inode:  %-8u Links: %u\n", (u32)st.st_dev, (u32)st.st_ino, (u32)st.st_nlink);
            printf("Access: (%04o/%s)  Uid: (%5u/%8s)  Gid: (%5u/%8s)\n", (u32)(st.st_mode & 07777U), mode_str, (u32)st.st_uid, uid_name, (u32)st.st_gid, gid_name);
            printf(" Flags: 0x%08x (%s)\n", fl, fl_long);
            printf("Modify: %s\n\n", mtime_str);
        }
    }
    if (had_terse && isatty(1))
        printf("\n");
    if (ret != 0)
        fprintf(stderr, "\n");
    return ret;
}

// end