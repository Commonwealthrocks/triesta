// mount.c
// last updated: 26/12/2026
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#define MOUNTS_INI "/System/Configuration/mounts.ini"
#define MAX_BLK_LIST 128
struct blk_ent
{
    char name_[32];
    bool is_part_;
    bool is_efi_esp_;
    bool is_mounted_;
    u64 size_;
};
static void print_help(void)
{
    static const char *const usage[] = {
        "mount",
        "mount -a",
        "mount [-t fstype] [-o opts] <device> <mountpoint | drive: | auto>"};
    static const struct cmd_opt_doc opts[] = {
        {"-a, --all", "mount filesystems configured in /System/Configuration/mounts.ini"},
        {"-t <fstype>", "filesystem type (auto, ext4, ext2, fat32)"},
        {"-o <opts>", "comma-separated options (ro, rw, nosuid, noexec, nodev, remount)"},
        {"-h, --help", "display this help and exit"}};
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
static bool is_tok_eq_ci(const char *a, const char *b)
{
    while (*a && *b)
    {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z')
            ca += 32;
        if (cb >= 'A' && cb <= 'Z')
            cb += 32;
        if (ca != cb)
            return false;
    }
    return *a == '\0' && *b == '\0';
}
// perms ideally would just be like this
//
// perms=read|write|execute
//
// not much else to add onto it besides the ET
static void perms_to_opts(const char *perms, bool is_force_safe, char *out_opts, usize cap)
{
    bool has_read = false;
    bool has_write = false;
    bool has_exec = false;
    bool has_any = false;
    if (perms && perms[0])
    {
        char tmp[64];
        snprintf(tmp, sizeof(tmp), "%s", perms);
        char *p = tmp;
        while (*p)
        {
            char *sep = strchr(p, '|');
            if (sep)
                *sep = '\0';
            trim_str(p);
            if (p[0])
            {
                has_any = true;
                if (is_tok_eq_ci(p, "read") || is_tok_eq_ci(p, "r"))
                    has_read = true;
                else if (is_tok_eq_ci(p, "write") || is_tok_eq_ci(p, "w"))
                    has_write = true;
                else if (is_tok_eq_ci(p, "execute") || is_tok_eq_ci(p, "exec") || is_tok_eq_ci(p, "x"))
                    has_exec = true;
            }
            if (!sep)
                break;
            p = sep + 1;
        }
    }
    if (!has_any)
    {
        has_read = true;
        has_write = true;
        has_exec = true;
    }
    (void)has_read;
    out_opts[0] = '\0';
    if (!has_write)
        strncat(out_opts, "ro", cap - strlen(out_opts) - 1);
    else
        strncat(out_opts, "rw", cap - strlen(out_opts) - 1);
    if (!has_exec)
        strncat(out_opts, ",noexec", cap - strlen(out_opts) - 1);
    if (is_force_safe)
        strncat(out_opts, ",nosuid,nodev", cap - strlen(out_opts) - 1);
}
static void build_mount_spec(const char *fstype, const char *opts, char *out_spec, usize cap)
{
    const char *ft = (fstype && fstype[0]) ? fstype : "auto";
    if (opts && opts[0])
        snprintf(out_spec, cap, "%s,%s", ft, opts);
    else
        snprintf(out_spec, cap, "%s", ft);
}
static void mark_mounted_devs(struct blk_ent *devs, int n)
{
    int sfd = open("/System/Drivers/storage", O_RDONLY);
    if (sfd < 0)
        return;
    char *st_buf = cmd__read_all_fd(sfd, NULL);
    close(sfd);
    if (!st_buf)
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
            trim_str(v);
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
    free(st_buf);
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
        snprintf(devs[n].name_, sizeof(devs[n].name_), "%s", de->d_name);
        char pbuf[128];
        char val[64];
        snprintf(pbuf, sizeof(pbuf), "/System/Hardware/block/%s/size", devs[n].name_);
        if (read_small_text(pbuf, val, sizeof(val)) == 0)
            devs[n].size_ = strtoull(val, NULL, 10);
        snprintf(pbuf, sizeof(pbuf), "/System/Hardware/block/%s/partition", devs[n].name_);
        if (read_small_text(pbuf, val, sizeof(val)) == 0)
            devs[n].is_part_ = (atoi(val) != 0);
        snprintf(pbuf, sizeof(pbuf), "/System/Hardware/block/%s/efi_esp", devs[n].name_);
        if (read_small_text(pbuf, val, sizeof(val)) == 0)
            devs[n].is_efi_esp_ = (atoi(val) != 0);
        n++;
    }
    closedir(dir);
    mark_mounted_devs(devs, n);
    return n;
}
static int mount_cfg_entry(const char *cur_dev, const char *target, const char *fstype, const char *opts, const char *perms, struct blk_ent *devs, int ndevs)
{
    char eff_opts[96] = "";
    if (opts && opts[0])
        snprintf(eff_opts, sizeof(eff_opts), "%s", opts);
    else if (perms && perms[0])
        perms_to_opts(perms, true, eff_opts, sizeof(eff_opts));
    char spec[128];
    build_mount_spec(fstype, eff_opts, spec, sizeof(spec));
    i64 rc = syscall3(SYS_MOUNT, (i64)cur_dev, (i64)target, (i64)spec);
    if (rc == 0)
    {
        for (int i = 0; i < ndevs; i++)
        {
            if (strcmp(devs[i].name_, cur_dev) == 0)
                devs[i].is_mounted_ = true;
        }
        return 0;
    }
    cmd__err_errno("mount", (int)(-rc), "failed to mount %s on %s", cur_dev, target);
    return 1;
}
static int mount_all_cfg(void)
{
    struct blk_ent devs[MAX_BLK_LIST];
    int ndevs = scan_blk_devs(devs, MAX_BLK_LIST);
    bool is_do_auto = true;
    bool is_efi_auto = false;
    char efi_perms[64] = "read";
    char efi_target[128] = "auto";
    int errs = 0;
    int ifd = open(MOUNTS_INI, O_RDONLY);
    char *ini_buf = (ifd >= 0) ? cmd__read_all_fd(ifd, NULL) : NULL;
    if (ifd >= 0)
        close(ifd);
    if (ini_buf)
    {
        char cur_dev[32] = "";
        char target[128] = "auto";
        char fstype[32] = "auto";
        char opts[64] = "";
        char perms[64] = "";
        bool is_in_auto = false;
        bool is_in_efi = false;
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
                    errs += mount_cfg_entry(cur_dev, target, fstype, opts, perms, devs, ndevs);
                    cur_dev[0] = '\0';
                }
                p[strlen(p) - 1] = '\0';
                const char *sec = p + 1;
                is_in_auto = (strcmp(sec, "mount:auto") == 0);
                is_in_efi = (strcmp(sec, "efi") == 0 || strcmp(sec, "mount:efi") == 0);
                if (!is_in_auto && !is_in_efi && strncmp(sec, "mount:", 6) == 0)
                {
                    snprintf(cur_dev, sizeof(cur_dev), "%s", sec + 6);
                    snprintf(target, sizeof(target), "auto");
                    snprintf(fstype, sizeof(fstype), "auto");
                    opts[0] = '\0';
                    perms[0] = '\0';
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
                    if (is_in_auto && strcmp(k, "mode") == 0)
                        is_do_auto = (strcmp(v, "auto") == 0);
                    else if (is_in_efi && strcmp(k, "auto_mount") == 0)
                        is_efi_auto = (atoi(v) != 0);
                    else if (is_in_efi && strcmp(k, "perms") == 0)
                        snprintf(efi_perms, sizeof(efi_perms), "%s", v);
                    else if (is_in_efi && strcmp(k, "target") == 0)
                        snprintf(efi_target, sizeof(efi_target), "%s", v);
                    else if (cur_dev[0] && strcmp(k, "target") == 0)
                        snprintf(target, sizeof(target), "%s", v);
                    else if (cur_dev[0] && strcmp(k, "fstype") == 0)
                        snprintf(fstype, sizeof(fstype), "%s", v);
                    else if (cur_dev[0] && strcmp(k, "options") == 0)
                        snprintf(opts, sizeof(opts), "%s", v);
                    else if (cur_dev[0] && strcmp(k, "perms") == 0)
                        snprintf(perms, sizeof(perms), "%s", v);
                }
            }
            if (!nl)
                break;
            p = nl + 1;
        }
        if (cur_dev[0])
            errs += mount_cfg_entry(cur_dev, target, fstype, opts, perms, devs, ndevs);
        mark_mounted_devs(devs, ndevs);
    }
    free(ini_buf);
    if (!is_do_auto)
        return (errs > 0) ? 1 : 0;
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
            if (devs[i].is_efi_esp_)
            {
                if (!is_efi_auto)
                    continue;
                char eopts[96];
                perms_to_opts(efi_perms, true, eopts, sizeof(eopts));
                char espec[128];
                build_mount_spec("auto", eopts, espec, sizeof(espec));
                syscall3(SYS_MOUNT, (i64)devs[i].name_, (i64)efi_target, (i64)espec);
                continue;
            }
            syscall3(SYS_MOUNT, (i64)devs[i].name_, (i64) "auto", (i64) "auto,nosuid,nodev");
        }
    }
    return (errs > 0) ? 1 : 0;
}
static bool parse_strip_loop_opt(const char *opts, char *out_clean, usize cap)
{
    bool is_loop = false;
    out_clean[0] = '\0';
    if (!opts || !opts[0])
        return false;
    char tmp[128];
    snprintf(tmp, sizeof(tmp), "%s", opts);
    char *p = tmp;
    while (*p)
    {
        char *comma = strchr(p, ',');
        if (comma)
            *comma = '\0';
        trim_str(p);
        if (is_tok_eq_ci(p, "loop"))
        {
            is_loop = true;
        }
        else if (p[0])
        {
            if (out_clean[0] && strlen(out_clean) + 1 < cap)
                strcat(out_clean, ",");
            if (strlen(out_clean) + strlen(p) + 1 < cap)
                strcat(out_clean, p);
        }
        if (!comma)
            break;
        p = comma + 1;
    }
    return is_loop;
}
static int attach_free_loop_for_mount(const char *img_path, char *out_dev, usize cap)
{
    char *canon = realpath(img_path, NULL);
    const char *src = canon ? canon : img_path;
    for (int i = 0; i < 8; i++)
    {
        char devp[32];
        snprintf(devp, sizeof(devp), "/dev/loop%d", i);
        int fd = open(devp, O_RDWR);
        if (fd < 0)
        {
            int se = errno;
            free(canon);
            return -se;
        }
        struct loop_info_data info;
        memset(&info, 0, sizeof(info));
        int grc = ioctl(fd, LOOP_GET_INFO, &info);
        if (grc == 0 && !info.is_active_)
        {
            int arc = ioctl(fd, LOOP_SET_FILE, (void *)src);
            int se = errno;
            close(fd);
            free(canon);
            if (arc != 0)
                return -se;
            snprintf(out_dev, cap, "loop%d", i);
            return 0;
        }
        close(fd);
    }
    free(canon);
    return -EBUSY;
}
static void detach_loop_by_name(const char *loop_name)
{
    char devp[32];
    snprintf(devp, sizeof(devp), "/dev/%s", loop_name);
    int fd = open(devp, O_RDWR);
    if (fd >= 0)
    {
        ioctl(fd, LOOP_CLR_FD, 0);
        close(fd);
    }
}
int main(int argc, char **argv)
{
    if (argc == 1)
    {
        int mfd = open("/proc/mounts", O_RDONLY);
        if (mfd < 0)
        {
            cmd__err("mount", "failed to open /proc/mounts");
            return 1;
        }
        char *buf = cmd__read_all_fd(mfd, NULL);
        close(mfd);
        if (!buf)
        {
            cmd__err("mount", "out of memory");
            return 1;
        }
        char *p = buf;
        while (*p)
        {
            char *nl = strchr(p, '\n');
            if (nl)
                *nl = '\0';
            char dev[64] = {0}, mp[256] = {0}, fs[32] = {0}, mopts[128] = {0};
            if (sscanf(p, "%63s %255s %31s %127s", dev, mp, fs, mopts) >= 4)
                printf("%s on %s type %s (%s)\n", dev, mp, fs, mopts);
            if (!nl)
                break;
            p = nl + 1;
        }
        free(buf);
        cmd__tty_gap();
        return 0;
    }
    const char *fstype = "";
    const char *opts = "";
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
        {
            is_all = true;
        }
        else if (strcmp(argv[i], "-t") == 0 && i + 1 < argc)
        {
            fstype = argv[++i];
        }
        else if (strncmp(argv[i], "-t", 2) == 0 && argv[i][2])
        {
            fstype = argv[i] + 2;
        }
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc)
        {
            opts = argv[++i];
        }
        else if (strncmp(argv[i], "-o", 2) == 0 && argv[i][2])
        {
            opts = argv[i] + 2;
        }
        else if (strcmp(argv[i], "-r") == 0)
        {
            opts = opts[0] ? opts : "ro";
        }
        else if (npos < 4)
        {
            pos[npos++] = argv[i];
        }
    }
    if (is_all)
        return mount_all_cfg();
    bool is_remount = (opts[0] && strstr(opts, "remount") != NULL);
    const char *dev = "";
    const char *target = "";
    if (is_remount && npos == 1)
    {
        target = pos[0];
    }
    else if (npos >= 2)
    {
        dev = pos[0];
        target = pos[1];
        if (npos >= 3 && !fstype[0])
            fstype = pos[2];
    }
    else
    {
        cmd__usage_err("mount", "missing device or mountpoint operand");
        return 1;
    }
    char clean_opts[128];
    bool is_loop = parse_strip_loop_opt(opts, clean_opts, sizeof(clean_opts));
    char loop_dev_name[32] = {0};
    if (is_loop && dev[0])
    {
        int lrc = attach_free_loop_for_mount(dev, loop_dev_name, sizeof(loop_dev_name));
        if (lrc < 0)
        {
            cmd__err_errno("mount", -lrc, "failed to attach loop device for %s", dev);
            return 1;
        }
        dev = loop_dev_name;
    }
    char spec[128];
    build_mount_spec(fstype, clean_opts, spec, sizeof(spec));
    i64 res = syscall3(SYS_MOUNT, (i64)dev, (i64)target, (i64)spec);
    if (res < 0)
    {
        if (loop_dev_name[0])
            detach_loop_by_name(loop_dev_name);
        cmd__err_errno("mount", (int)(-res), "failed to mount %s on %s", dev[0] ? dev : target, target);
        return 1;
    }
    cmd__info("mount", "mounted %s on %s", dev[0] ? dev : target, target);
    return 0;
}

// end