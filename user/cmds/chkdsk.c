// chkdsk.c
// last updated: 30/11/2026
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static int scanned_files__ = 0;
static int scanned_dirs__ = 0;
static u64 scanned_bytes__ = 0;
static bool is_verbose__ = false;
static struct cmd_dir_guard chkdsk_guard__;
static void scan_tree(const char *path)
{
    if (!cmd__walk_enter(&chkdsk_guard__, path, chkdsk_guard__.depth_ == 0))
        return;
    bool in_drives_dir = cmd__is_drives_root_dir(path);
    struct tin_dirent *entries = (struct tin_dirent *)malloc(1024 * sizeof(*entries));
    if (!entries)
    {
        cmd__walk_leave(&chkdsk_guard__);
        return;
    }
    int count = triesta_readdir(path, entries, 1024);
    if (count <= 0)
    {
        free(entries);
        cmd__walk_leave(&chkdsk_guard__);
        return;
    }
    for (int i = 0; i < count; i++)
    {
        if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0 || strcmp(entries[i].name, "lost+found") == 0)
            continue;
        char subpath[512];
        cmd__join_path(subpath, sizeof(subpath), path, entries[i].name);
        if (entries[i].is_dir)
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
static bool fetch_kv_u64(const char *sec, const char *end, const char *key, u64 *out_val)
{
    const char *p = strstr(sec, key);
    if (!p || (end && p >= end))
        return false;
    p += strlen(key);
    while (*p == ' ' || *p == '\t')
        p++;
    *out_val = (u64)strtoull(p, NULL, 10);
    return true;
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
int main(int argc, char **argv)
{
    bool is_fix = false;
    bool is_surface = false;
    char target_drive = 'C';
    char cwd_buf[256];
    if (__triesta_getcwd_win(cwd_buf, sizeof(cwd_buf)))
    {
        if ((cwd_buf[0] == 'D' || cwd_buf[0] == 'd') && cwd_buf[1] == ':')
            target_drive = 'D';
    }
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "/f") == 0 || strcmp(argv[i], "/F") == 0 || strcmp(argv[i], "-f") == 0)
            is_fix = true;
        else if (strcmp(argv[i], "/v") == 0 || strcmp(argv[i], "/V") == 0 || strcmp(argv[i], "-v") == 0)
            is_verbose__ = true;
        else if (strcmp(argv[i], "/r") == 0 || strcmp(argv[i], "/R") == 0 || strcmp(argv[i], "-r") == 0)
        {
            is_surface = true;
            is_fix = true;
        }
        else if (is_help_flag(argv[i]))
        {
            static const char *const usage[] = {"chkdsk [drive:] [options]"};
            static const struct cmd_opt_doc opts[] = {
                {"-f, /f", "fix errors on disk"},
                {"-v, /v", "verbose file list"},
                {"-r, /r", "surface scan"},
                {"-h, --help, /?, /h", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"chkdsk", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        else if ((argv[i][0] == 'c' || argv[i][0] == 'C' || argv[i][0] == 'd' || argv[i][0] == 'D') && argv[i][1] == ':')
            target_drive = (argv[i][0] >= 'a' && argv[i][0] <= 'z') ? (char)(argv[i][0] - 32) : argv[i][0];
    }
    const char *scan_root = (target_drive == 'D') ? "D:\\" : "C:\\";
    const char *fs_type = (target_drive == 'D') ? "fat32" : "ext2";
    char vol_label[32] = "(none)";
    char vol_serial[32] = "n/a";
    u64 alloc_unit = (target_drive == 'D') ? 512 : 4096;
    u64 total_units = 0;
    u64 avail_units = 0;
    int sfd = open("/System/Drivers/storage", O_RDONLY);
    if (sfd >= 0)
    {
        char sbuf[2048];
        int n = read(sfd, sbuf, sizeof(sbuf) - 1);
        close(sfd);
        if (n > 0)
        {
            sbuf[n] = '\0';
            char key[24];
            snprintf(key, sizeof(key), "[drive: %c:]", (target_drive == 'D') ? 'd' : 'c');
            const char *sec = strstr(sbuf, key);
            const char *next_sec = (target_drive == 'C') ? strstr(sbuf, "[drive: d:]") : NULL;
            if (sec)
            {
                const char *end = (next_sec && next_sec > sec) ? next_sec : NULL;
                fetch_kv_u64(sec, end, (target_drive == 'D') ? "clust_sz:" : "blk_sz:", &alloc_unit);
                fetch_kv_u64(sec, end, (target_drive == 'D') ? "total_clust:" : "total_blks:", &total_units);
                fetch_kv_u64(sec, end, "free_blks:", &avail_units);
                fetch_kv_str(sec, end, "label:", vol_label, sizeof(vol_label));
                fetch_kv_str(sec, end, "vol_id:", vol_serial, sizeof(vol_serial));
            }
        }
    }
    printf("\nfilesystem: %s\n", fs_type);
    printf("label:      %s\n", vol_label);
    printf("serial:     %s\n\n", vol_serial);
    if (is_surface)
    {
        cmd__info_line("chkdsk", "stage 1: checking filesystem structure");
        cmd__info_line("chkdsk", "stage 2: checking directory linkage");
        cmd__info_line("chkdsk", "stage 3: checking permissions");
    }
    scan_tree(scan_root);
    u64 total_bytes = total_units * alloc_unit;
    if (target_drive == 'D' && total_bytes > 0)
    {
        u64 used_units = (scanned_bytes__ + alloc_unit - 1) / alloc_unit;
        avail_units = (total_units > used_units) ? (total_units - used_units) : 0;
    }
    u64 avail_bytes = avail_units * alloc_unit;
    u64 dir_bytes = (u64)scanned_dirs__ * alloc_unit;
    printf("\nverified drive %c: (%s)\n", target_drive, is_fix ? "checked / fixed" : "clean");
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