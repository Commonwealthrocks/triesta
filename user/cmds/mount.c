// mount.c
// last updated: 01/12/2026
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#define MOUNTS_INI "/System/Configuration/mounts.ini"
#define MAX_BLK_LIST 32
struct blk_ent
{
    char name_[32];
    bool is_part_;
    bool is_mounted_;
    u64 size_;
};
static void print_help(void)
{
    static const char *const usage[] = {
        "mount",
        "mount -a",
        "mount <device> <mountpoint | drive: | auto> [ext2 | fat32]"};
    static const struct cmd_opt_doc opts[] = {
        {"-a, --all", "mount filesystems configured in /System/Configuration/mounts.ini"},
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"mount", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static int read_small_text(const char *path, char *out, usize cap)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    usize tot = 0;
    while (tot + 1 < cap)
    {
        isize r = read(fd, out + tot, cap - 1 - tot);
        if (r <= 0)
            break;
        tot += (usize)r;
    }
    close(fd);
    out[tot] = '\0';
    return 0;
}
static void mark_mounted_devs(struct blk_ent *devs, int n)
{
    char st_buf[4096];
    if (read_small_text("/System/Drivers/storage", st_buf, sizeof(st_buf)) != 0)
        return;
    char *p = st_buf;
    while (*p)
    {
        char *nl = strchr(p, '\n');
        if (nl)
            *nl = '\0';
        if (strncmp(p, "dev:", 4) == 0)
        {
            char *v = p + 4;
            while (*v == ' ' || *v == '\t')
                v++;
            for (int i = 0; i < n; i++)
            {
                if (strcmp(devs[i].name_, v) == 0)
                    devs[i].is_mounted_ = true;
            }
        }
        if (!nl)
            break;
        p = nl + 1;
    }
}
static int scan_blk_devs(struct blk_ent *devs, int max_n)
{
    DIR *dir = opendir("/System/Hardware/block");
    if (!dir)
        return 0;
    int n = 0;
    struct dirent *de;
    while (n < max_n && (de = readdir(dir)) != NULL)
    {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        memset(&devs[n], 0, sizeof(devs[n]));
        strncpy(devs[n].name_, de->d_name, sizeof(devs[n].name_) - 1);
        char pbuf[128];
        char val[64];
        snprintf(pbuf, sizeof(pbuf), "/System/Hardware/block/%s/size", devs[n].name_);
        if (read_small_text(pbuf, val, sizeof(val)) == 0)
            devs[n].size_ = strtoull(val, NULL, 10);
        snprintf(pbuf, sizeof(pbuf), "/System/Hardware/block/%s/partition", devs[n].name_);
        if (read_small_text(pbuf, val, sizeof(val)) == 0)
            devs[n].is_part_ = (atoi(val) != 0);
        n++;
    }
    closedir(dir);
    mark_mounted_devs(devs, n);
    return n;
}
static void trim_str(char *s)
{
    char *p = s;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    if (p != s)
        memmove(s, p, strlen(p) + 1);
    usize len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r' || s[len - 1] == '\n'))
        s[--len] = '\0';
}
static int mount_all_cfg(void)
{
    struct blk_ent devs[MAX_BLK_LIST];
    int ndevs = scan_blk_devs(devs, MAX_BLK_LIST);
    bool do_auto = true;
    char ini_buf[4096];
    if (read_small_text(MOUNTS_INI, ini_buf, sizeof(ini_buf)) == 0)
    {
        char cur_dev[32] = "";
        char target[128] = "auto";
        char fstype[32] = "auto";
        bool in_auto = false;
        char *p = ini_buf;
        while (*p)
        {
            char *nl = strchr(p, '\n');
            if (nl)
                *nl = '\0';
            trim_str(p);
            if (p[0] == '[' && p[strlen(p) - 1] == ']')
            {
                if (cur_dev[0])
                {
                    if (syscall3(SYS_MOUNT, (i64)cur_dev, (i64)target, (i64)fstype) == 0)
                    {
                        for (int i = 0; i < ndevs; i++)
                        {
                            if (strcmp(devs[i].name_, cur_dev) == 0)
                                devs[i].is_mounted_ = true;
                        }
                    }
                    cur_dev[0] = '\0';
                }
                p[strlen(p) - 1] = '\0';
                const char *sec = p + 1;
                if (strcmp(sec, "mount:auto") == 0)
                {
                    in_auto = true;
                }
                else if (strncmp(sec, "mount:", 6) == 0)
                {
                    in_auto = false;
                    strncpy(cur_dev, sec + 6, sizeof(cur_dev) - 1);
                    strcpy(target, "auto");
                    strcpy(fstype, "auto");
                }
                else
                {
                    in_auto = false;
                }
            }
            else if (p[0] && p[0] != '#' && p[0] != ';')
            {
                char *eq = strchr(p, '=');
                if (eq)
                {
                    *eq = '\0';
                    char *k = p;
                    char *v = eq + 1;
                    trim_str(k);
                    trim_str(v);
                    if (in_auto && strcmp(k, "mode") == 0)
                        do_auto = (strcmp(v, "auto") == 0);
                    else if (cur_dev[0] && strcmp(k, "target") == 0)
                        strncpy(target, v, sizeof(target) - 1);
                    else if (cur_dev[0] && strcmp(k, "fstype") == 0)
                        strncpy(fstype, v, sizeof(fstype) - 1);
                }
            }
            if (!nl)
                break;
            p = nl + 1;
        }
        if (cur_dev[0])
            syscall3(SYS_MOUNT, (i64)cur_dev, (i64)target, (i64)fstype);
        mark_mounted_devs(devs, ndevs);
    }
    if (!do_auto)
        return 0;
    for (int pass = 0; pass < 2; pass++)
    {
        for (int i = 0; i < ndevs; i++)
        {
            if (devs[i].is_mounted_ || devs[i].size_ == 0)
                continue;
            if (devs[i].is_part_ != (pass == 0))
                continue;
            if (pass == 1)
            {
                bool has_part = false;
                usize nlen = strlen(devs[i].name_);
                for (int k = 0; k < ndevs; k++)
                {
                    if (devs[k].is_part_ && strncmp(devs[k].name_, devs[i].name_, nlen) == 0 && devs[k].name_[nlen] == 'p')
                    {
                        has_part = true;
                        break;
                    }
                }
                if (has_part)
                    continue;
            }
            syscall3(SYS_MOUNT, (i64)devs[i].name_, (i64) "auto", (i64) "auto");
        }
    }
    return 0;
}
int main(int argc, char **argv)
{
    if (argc == 1)
    {
        int fd = open("/System/Drivers/storage", O_RDONLY);
        if (fd < 0)
        {
            cmd__err("mount", "failed to open /System/Drivers/storage");
            return 1;
        }
        char buf[1024];
        isize n;
        while ((n = read(fd, buf, sizeof(buf) - 1)) > 0)
        {
            buf[n] = '\0';
            printf("%s", buf);
        }
        close(fd);
        printf("\n");
        return 0;
    }
    if (argc >= 2 && (strcmp(argv[1], "-a") == 0 || strcmp(argv[1], "--all") == 0))
        return mount_all_cfg();
    if (argc >= 2 && is_help_flag(argv[1]))
    {
        print_help();
        return 0;
    }
    if (argc < 3)
    {
        cmd__usage_err("mount", "missing device or mountpoint operand");
        return 1;
    }
    const char *fstype = (argc >= 4) ? argv[3] : "";
    i64 res = syscall3(SYS_MOUNT, (i64)argv[1], (i64)argv[2], (i64)fstype);
    if (res < 0)
    {
        cmd__err_errno("mount", (int)(-res), "failed to mount %s on %s", argv[1], argv[2]);
        return 1;
    }
    cmd__info("mount", "mounted %s on %s", argv[1], argv[2]);
    return 0;
}

// end