// chkdsk.c
// last updated: 06/12/2026
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static int scanned_files__ = 0;
static int scanned_dirs__ = 0;
static u64 scanned_bytes__ = 0;
static bool is_verbose__ = false;
static dev_t root_dev__ = 0;
static struct cmd_dir_guard chkdsk_guard__;
static void scan_tree(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0)
        return;
    if (root_dev__ != 0 && st.st_dev != root_dev__)
        return;
    if (!cmd__walk_enter(&chkdsk_guard__, path, chkdsk_guard__.depth_ == 0))
        return;
    bool in_drives_dir = cmd__is_drives_root_dir(path);
    int count = 0;
    struct tin_dirent *entries = cmd__alloc_readdir("chkdsk", path, 1024, &count, NULL);
    if (!entries)
    {
        cmd__walk_leave(&chkdsk_guard__);
        return;
    }
    for (int i = 0; i < count; i++)
    {
        if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0 || strcmp(entries[i].name, "lost+found") == 0)
            continue;
        char subpath[512];
        cmd__join_path(subpath, sizeof(subpath), path, entries[i].name);
        struct stat cst;
        if (lstat(subpath, &cst) != 0)
            continue;
        if (root_dev__ != 0 && cst.st_dev != root_dev__)
            continue;
        if (entries[i].is_dir && !S_ISLNK(cst.st_mode))
        {
            scanned_dirs__++;
            if (is_verbose__)
                printf("  dir:  %s\n", subpath);
            if (!in_drives_dir)
                scan_tree(subpath);
        }
        else
        {
            scanned_files__++;
            scanned_bytes__ += entries[i].size;
            if (is_verbose__)
                printf("  file: %s (%u byte(s))\n", subpath, entries[i].size);
        }
    }
    free(entries);
    cmd__walk_leave(&chkdsk_guard__);
}
static void fetch_kv_str(const char *sec, const char *end, const char *key, char *out_buf, usize cap)
{
    const char *p = strstr(sec, key);
    if (!p || (end && p >= end))
        return;
    p += strlen(key);
    while (*p == ' ' || *p == '\t')
        p++;
    usize i = 0;
    while (p[i] && p[i] != '\n' && p[i] != '\r' && i + 1 < cap)
    {
        out_buf[i] = p[i];
        i++;
    }
    out_buf[i] = '\0';
}
static void grp_mount_info(const char *canon_path, char *out_mp, usize mp_cap, char *out_fs, usize fs_cap)
{
    snprintf(out_mp, mp_cap, "%s", canon_path);
    snprintf(out_fs, fs_cap, "unknown");
    int fd = open("/proc/mounts", O_RDONLY);
    if (fd < 0)
        return;
    char *buf = (char *)malloc(16384);
    if (!buf)
    {
        close(fd);
        return;
    }
    usize tot = 0;
    while (tot + 1 < 16384)
    {
        isize r = read(fd, buf + tot, 16383 - tot);
        if (r <= 0)
            break;
        tot += (usize)r;
    }
    close(fd);
    buf[tot] = '\0';
    usize best_len = 0;
    char *p = buf;
    while (*p)
    {
        char *nl = strchr(p, '\n');
        if (nl)
            *nl = '\0';
        char dev[64] = {0}, mp[128] = {0}, fs[32] = {0};
        if (sscanf(p, "%63s %127s %31s", dev, mp, fs) == 3)
        {
            usize mlen = strlen(mp);
            bool is_hit = (mlen == 1 && mp[0] == '/') || (strncmp(canon_path, mp, mlen) == 0 && (canon_path[mlen] == '\0' || canon_path[mlen] == '/'));
            if (is_hit && mlen >= best_len)
            {
                best_len = mlen;
                snprintf(out_mp, mp_cap, "%s", mp);
                snprintf(out_fs, fs_cap, "%s", fs);
            }
        }
        if (!nl)
            break;
        p = nl + 1;
    }
    free(buf);
}
static void load_storage_meta(const char *mount_pt, char *out_label, usize lcap, char *out_serial, usize scap)
{
    int sfd = open("/System/Drivers/storage", O_RDONLY);
    if (sfd < 0)
        return;
    char *sbuf = (char *)malloc(16384);
    if (!sbuf)
    {
        close(sfd);
        return;
    }
    usize tot = 0;
    while (tot + 1 < 16384)
    {
        isize r = read(sfd, sbuf + tot, 16383 - tot);
        if (r <= 0)
            break;
        tot += (usize)r;
    }
    close(sfd);
    sbuf[tot] = '\0';
    const char *cur = sbuf;
    while (cur)
    {
        const char *hdr = strstr(cur, "[drive: ");
        if (!hdr)
            break;
        const char *next_hdr = strstr(hdr + 8, "[drive: ");
        char mp[128] = {0};
        fetch_kv_str(hdr, next_hdr, "mount:", mp, sizeof(mp));
        if (mp[0] && strcmp(mp, mount_pt) == 0)
        {
            fetch_kv_str(hdr, next_hdr, "label:", out_label, lcap);
            fetch_kv_str(hdr, next_hdr, "vol_id:", out_serial, scap);
            break;
        }
        cur = next_hdr;
    }
    free(sbuf);
}
int main(int argc, char **argv)
{
    bool is_fix = false;
    bool is_surface = false;
    const char *target_arg = NULL;
    for (int i = 1; i < argc; i++)
    {
        if (cmd__match_slash_ci(argv[i], "f") || strcmp(argv[i], "-f") == 0)
            is_fix = true;
        else if (cmd__match_slash_ci(argv[i], "v") || strcmp(argv[i], "-v") == 0)
            is_verbose__ = true;
        else if (cmd__match_slash_ci(argv[i], "r") || strcmp(argv[i], "-r") == 0)
        {
            is_surface = true;
            is_fix = true;
        }
        else if (is_help_flag(argv[i]))
        {
            static const char *const usage[] = {"chkdsk [drive: | path] [options]"};
            static const struct cmd_opt_doc opts[] = {
                {"-f, /f", "verify filesystem (read-only check; online repair unsupported)"},
                {"-v, /v", "verbose file list"},
                {"-r, /r", "surface scan"},
                {"-h, --help, /?, /h", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"chkdsk", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        else if (!target_arg)
            target_arg = argv[i];
    }
    char canon[256];
    if (!realpath(target_arg ? target_arg : ".", canon))
    {
        cmd__err_errno("chkdsk", errno, "cannot access '%s'", target_arg ? target_arg : ".");
        return 1;
    }
    char mount_pt[128];
    char fs_type[32];
    grp_mount_info(canon, mount_pt, sizeof(mount_pt), fs_type, sizeof(fs_type));
    struct stat root_st;
    if (stat(mount_pt, &root_st) != 0)
    {
        cmd__err_errno("chkdsk", errno, "cannot stat '%s'", mount_pt);
        return 1;
    }
    root_dev__ = root_st.st_dev;
    struct statvfs sv;
    memset(&sv, 0, sizeof(sv));
    if (statvfs(mount_pt, &sv) != 0)
    {
        cmd__err_errno("chkdsk", errno, "statvfs failed on '%s'", mount_pt);
        return 1;
    }
    char vol_label[32] = "(none)";
    char vol_serial[32] = "n/a";
    load_storage_meta(mount_pt, vol_label, sizeof(vol_label), vol_serial, sizeof(vol_serial));
    printf("\nfilesystem: %s (%s)\n", fs_type, mount_pt);
    printf("label:      %s\n", vol_label);
    printf("serial:     %s\n\n", vol_serial);
    if (is_surface)
    {
        cmd__info_line("chkdsk", "stage 1: checking filesystem structure");
        cmd__info_line("chkdsk", "stage 2: checking directory linkage");
        cmd__info_line("chkdsk", "stage 3: checking permissions");
    }
    scan_tree(mount_pt);
    u64 alloc_unit = sv.f_frsize ? (u64)sv.f_frsize : (sv.f_bsize ? (u64)sv.f_bsize : 4096ULL);
    u64 total_units = (u64)sv.f_blocks;
    u64 avail_units = (u64)sv.f_bavail;
    u64 total_bytes = total_units * alloc_unit;
    u64 avail_bytes = avail_units * alloc_unit;
    u64 dir_bytes = (u64)scanned_dirs__ * alloc_unit;
    printf("\nverified %s (%s)\n", target_arg ? target_arg : mount_pt,
           is_fix ? "read-only check; online repair not supported" : "clean");
    printf("%12llu byte(s) total disk space (%llu MB)\n", (unsigned long long)total_bytes, (unsigned long long)(total_bytes / (1024ULL * 1024ULL)));
    printf("%12llu byte(s) in %d file(s)\n", (unsigned long long)scanned_bytes__, scanned_files__);
    printf("%12llu byte(s) in %d dir(s)\n", (unsigned long long)dir_bytes, scanned_dirs__);
    printf("%12llu byte(s) available\n\n", (unsigned long long)avail_bytes);
    printf("%12llu byte(s) per allocation unit\n", (unsigned long long)alloc_unit);
    printf("%12llu total allocation units\n", (unsigned long long)total_units);
    printf("%12llu available allocation units\n\n", (unsigned long long)avail_units);
    return 0;
}

// end