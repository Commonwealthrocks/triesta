// losetup.c
// last updated: 06/12/2026
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#define LOOP_MAX_DEV 8
static void print_help(void)
{
    static const char *const usage[] = {
        "losetup [-a]",
        "losetup -f [file]",
        "losetup /dev/loopN <file>",
        "losetup -d /dev/loopN"};
    static const struct cmd_opt_doc opts[] = {
        {"-a, --all", "list all active loop devices"},
        {"-f, --find", "find first unused loop device (and attach file if given)"},
        {"-d, --detach <dev>", "detach backing file from loop device"},
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"losetup", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static int grp_free_loop(char *out_path, usize cap)
{
    for (int i = 0; i < LOOP_MAX_DEV; i++)
    {
        char devp[32];
        snprintf(devp, sizeof(devp), "/dev/loop%d", i);
        int fd = open(devp, O_RDONLY);
        if (fd < 0)
            return -errno;
        struct loop_info_data info;
        memset(&info, 0, sizeof(info));
        int rc = ioctl(fd, LOOP_GET_INFO, &info);
        close(fd);
        if (rc == 0 && !info.is_active_)
        {
            snprintf(out_path, cap, "%s", devp);
            return 0;
        }
    }
    return -EBUSY;
}
static int list_loops(void)
{
    bool has_any = false;
    for (int i = 0; i < LOOP_MAX_DEV; i++)
    {
        char devp[32];
        snprintf(devp, sizeof(devp), "/dev/loop%d", i);
        int fd = open(devp, O_RDONLY);
        if (fd < 0)
        {
            if (i == 0)
            {
                cmd__err_errno("losetup", errno, "cannot open %s", devp);
                return 1;
            }
            continue;
        }
        struct loop_info_data info;
        memset(&info, 0, sizeof(info));
        if (ioctl(fd, LOOP_GET_INFO, &info) == 0 && info.is_active_)
        {
            printf("%s: %s (%llu bytes, %s)\n", devp, info.backing_,
                   (unsigned long long)info.size_, info.is_ro_ ? "ro" : "rw");
            has_any = true;
        }
        close(fd);
    }
    if (has_any)
        cmd__tty_gap();
    return 0;
}
static int attach_loop(const char *dev_path, const char *file_path)
{
    char canon[256];
    const char *src = realpath(file_path, canon) ? canon : file_path;
    int fd = open(dev_path, O_RDWR);
    if (fd < 0)
    {
        cmd__err_errno("losetup", errno, "cannot open %s", dev_path);
        return 1;
    }
    int rc = ioctl(fd, LOOP_SET_FILE, (void *)src);
    int se = errno;
    close(fd);
    if (rc != 0)
    {
        cmd__err_errno("losetup", se, "failed to attach %s to %s", src, dev_path);
        return 1;
    }
    return 0;
}
static int detach_loop(const char *dev_path)
{
    int fd = open(dev_path, O_RDWR);
    if (fd < 0)
    {
        cmd__err_errno("losetup", errno, "cannot open %s", dev_path);
        return 1;
    }
    int rc = ioctl(fd, LOOP_CLR_FD, 0);
    int se = errno;
    close(fd);
    if (rc != 0)
    {
        cmd__err_errno("losetup", se, "failed to detach %s", dev_path);
        return 1;
    }
    return 0;
}
int main(int argc, char **argv)
{
    if (argc == 1)
        return list_loops();
    bool is_find = false;
    bool is_detach = false;
    bool is_all = false;
    const char *pos[4];
    int npos = 0;
    for (int i = 1; i < argc; i++)
    {
        if (is_help_flag(argv[i]))
        {
            print_help();
            return 0;
        }
        if (strcmp(argv[i], "-a") == 0 || strcmp(argv[i], "--all") == 0)
            is_all = true;
        else if (strcmp(argv[i], "-f") == 0 || strcmp(argv[i], "--find") == 0)
            is_find = true;
        else if (strcmp(argv[i], "-d") == 0 || strcmp(argv[i], "--detach") == 0)
            is_detach = true;
        else if (npos < 4)
            pos[npos++] = argv[i];
    }
    if (is_all)
        return list_loops();
    if (is_detach)
    {
        if (npos < 1)
        {
            cmd__usage_err("losetup", "missing loop device to detach");
            return 1;
        }
        return detach_loop(pos[0]);
    }
    if (is_find)
    {
        char devp[32];
        int rc = grp_free_loop(devp, sizeof(devp));
        if (rc < 0)
        {
            cmd__err_errno("losetup", -rc, "no free loop device");
            return 1;
        }
        if (npos >= 1)
        {
            if (attach_loop(devp, pos[0]) != 0)
                return 1;
        }
        printf("%s\n", devp);
        return 0;
    }
    if (npos >= 2)
        return attach_loop(pos[0], pos[1]);
    cmd__usage_err("losetup", "invalid arguments");
    return 1;
}

// end