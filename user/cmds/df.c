// df.c
// last updated: 01/12/2026
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#define DF_MAX_ENTRIES 64
struct fs_entry
{
    char dev_[32];
    char type_[16];
    u64 total_bytes_;
    u64 used_bytes_;
    u64 avail_bytes_;
    u32 total_inodes_;
    u32 used_inodes_;
    u32 free_inodes_;
    char mount_[64];
    bool is_virtual_;
};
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
static bool fetch_kv_str(const char *sec, const char *end, const char *key, char *out_buf, usize cap)
{
    const char *p = strstr(sec, key);
    if (!p || (end && p >= end))
        return false;
    p += strlen(key);
    while (*p == ' ' || *p == '\t')
        p++;
    usize i = 0;
    while (p[i] && p[i] != '\n' && p[i] != '\r' && i < cap - 1)
    {
        if (end && p + i >= end)
            break;
        out_buf[i] = p[i];
        i++;
    }
    out_buf[i] = '\0';
    return i > 0;
}
static void to_upper_str(char *s)
{
    for (usize i = 0; s[i]; i++)
    {
        if (s[i] >= 'a' && s[i] <= 'z')
            s[i] = (char)(s[i] - 32);
    }
}
static void fmt_human_bytes(u64 bytes, char *out_buf, usize out_sz)
{
    if (bytes >= 1024ULL * 1024ULL * 1024ULL)
    {
        u64 g_int = bytes / (1024ULL * 1024ULL * 1024ULL);
        u64 g_dec = (bytes % (1024ULL * 1024ULL * 1024ULL)) * 10 / (1024ULL * 1024ULL * 1024ULL);
        if (g_dec > 0)
            snprintf(out_buf, out_sz, "%u.%uG", (u32)g_int, (u32)g_dec);
        else
            snprintf(out_buf, out_sz, "%uG", (u32)g_int);
    }
    else if (bytes >= 1024ULL * 1024ULL)
    {
        u64 m_int = bytes / (1024ULL * 1024ULL);
        u64 m_dec = (bytes % (1024ULL * 1024ULL)) * 10 / (1024ULL * 1024ULL);
        if (m_dec > 0 && m_int < 100)
            snprintf(out_buf, out_sz, "%u.%uM", (u32)m_int, (u32)m_dec);
        else
            snprintf(out_buf, out_sz, "%uM", (u32)m_int);
    }
    else if (bytes >= 1024ULL)
        snprintf(out_buf, out_sz, "%uK", (u32)(bytes / 1024ULL));
    else
        snprintf(out_buf, out_sz, "%uB", (u32)bytes);
}
static void load_storage_entries(struct fs_entry *entries, int *out_cnt, int max_entries)
{
    int sfd = open("/System/Drivers/storage", O_RDONLY);
    if (sfd < 0)
        return;
    char *sbuf = (char *)malloc(8192);
    if (!sbuf)
    {
        close(sfd);
        return;
    }
    int total = 0;
    while (total < 8191)
    {
        int n = read(sfd, sbuf + total, 8191 - total);
        if (n <= 0)
            break;
        total += n;
    }
    close(sfd);
    sbuf[total] = '\0';
    const char *cur = sbuf;
    while (*out_cnt < max_entries)
    {
        const char *hdr = strstr(cur, "[drive: ");
        if (!hdr)
            break;
        const char *name_start = hdr + 8;
        const char *name_end = strchr(name_start, ']');
        if (!name_end)
            break;
        const char *next_hdr = strstr(name_end + 1, "[drive: ");
        struct fs_entry *e = &entries[*out_cnt];
        memset(e, 0, sizeof(*e));
        usize dlen = (usize)(name_end - name_start);
        if (dlen >= sizeof(e->dev_))
            dlen = sizeof(e->dev_) - 1;
        memcpy(e->dev_, name_start, dlen);
        e->dev_[dlen] = '\0';
        to_upper_str(e->dev_);
        if (!fetch_kv_str(name_end, next_hdr, "mount:", e->mount_, sizeof(e->mount_)))
            strcpy(e->mount_, "/");
        if (!fetch_kv_str(name_end, next_hdr, "fs:", e->type_, sizeof(e->type_)))
            strcpy(e->type_, "unknown");
        if (strcmp(e->type_, "ext2") == 0)
        {
            u64 bsz = 0, btot = 0, bfree = 0, itot = 0, ifree = 0;
            if (fetch_kv_u64(name_end, next_hdr, "blk_sz:", &bsz) &&
                fetch_kv_u64(name_end, next_hdr, "total_blks:", &btot) &&
                fetch_kv_u64(name_end, next_hdr, "free_blks:", &bfree))
            {
                e->total_bytes_ = btot * bsz;
                e->avail_bytes_ = bfree * bsz;
                e->used_bytes_ = (e->total_bytes_ >= e->avail_bytes_) ? (e->total_bytes_ - e->avail_bytes_) : 0;
                fetch_kv_u64(name_end, next_hdr, "total_inodes:", &itot);
                fetch_kv_u64(name_end, next_hdr, "free_inodes:", &ifree);
                e->total_inodes_ = (u32)itot;
                e->free_inodes_ = (u32)ifree;
                e->used_inodes_ = (itot >= ifree) ? (u32)(itot - ifree) : 0;
                (*out_cnt)++;
            }
        }
        else if (strcmp(e->type_, "fat32") == 0)
        {
            u64 csz = 0, ctot = 0, cfree = 0;
            if (fetch_kv_u64(name_end, next_hdr, "clust_sz:", &csz) &&
                fetch_kv_u64(name_end, next_hdr, "total_clust:", &ctot))
            {
                e->total_bytes_ = ctot * csz;
                if (fetch_kv_u64(name_end, next_hdr, "free_clust:", &cfree))
                    e->avail_bytes_ = cfree * csz;
                else
                    e->avail_bytes_ = e->total_bytes_;
                e->used_bytes_ = (e->total_bytes_ >= e->avail_bytes_) ? (e->total_bytes_ - e->avail_bytes_) : 0;
                (*out_cnt)++;
            }
        }
        if (!next_hdr)
            break;
        cur = next_hdr;
    }
    free(sbuf);
}
static bool is_entry_match(const struct fs_entry *e, const char *target)
{
    if (!target || !target[0])
        return true;
    char norm[64];
    strncpy(norm, target, sizeof(norm) - 1);
    norm[sizeof(norm) - 1] = '\0';
    usize len = strlen(norm);
    while (len > 1 && (norm[len - 1] == '\\' || norm[len - 1] == '/'))
        norm[--len] = '\0';
    if (strcasecmp(norm, e->dev_) == 0 || strcasecmp(norm, e->mount_) == 0)
        return true;
    if (strncasecmp(norm, "/mnt/", 5) == 0 && strncasecmp(e->mount_, "/System/Drives/", 15) == 0)
    {
        if (strcasecmp(norm + 5, e->mount_ + 15) == 0)
            return true;
    }
    return false;
}
int main(int argc, char **argv)
{
    bool is_human = true;
    bool is_inodes = false;
    bool show_type = true;
    bool is_show_all = false;
    int block_size_kb = 0;
    const char *filter_target = NULL;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "/h") == 0 || strcmp(argv[i], "/H") == 0)
        {
            is_human = true;
            block_size_kb = 0;
        }
        else if (strcmp(argv[i], "-k") == 0 || strcmp(argv[i], "/k") == 0 || strcmp(argv[i], "/K") == 0)
        {
            is_human = false;
            block_size_kb = 1;
        }
        else if (strcmp(argv[i], "-m") == 0 || strcmp(argv[i], "/m") == 0 || strcmp(argv[i], "/M") == 0)
        {
            is_human = false;
            block_size_kb = 1024;
        }
        else if (strcmp(argv[i], "-i") == 0 || strcmp(argv[i], "/i") == 0 || strcmp(argv[i], "/I") == 0)
            is_inodes = true;
        else if (strcmp(argv[i], "-T") == 0 || strcmp(argv[i], "/t") == 0 || strcmp(argv[i], "/T") == 0)
            show_type = true;
        else if (strcmp(argv[i], "-a") == 0 || strcmp(argv[i], "/a") == 0 || strcmp(argv[i], "--all") == 0)
            is_show_all = true;
        else if (strcmp(argv[i], "/?") == 0 || strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "/help") == 0)
        {
            static const char *const usage[] = {"df [options] [target]"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, /h", "show human readable sizes"},
                {"-k, /k", "use 1024-byte blocks"},
                {"-m, /m", "use 1048576-byte blocks"},
                {"-i, /i", "show inode usage"},
                {"-T, /t", "show filesystem type"},
                {"-a, /a, --all", "include virtual filesystems"},
                {"--help, /?, /help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"df", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        else if (!filter_target)
            filter_target = argv[i];
    }
    struct fs_entry entries[DF_MAX_ENTRIES];
    int num_entries = 0;
    load_storage_entries(entries, &num_entries, DF_MAX_ENTRIES);
    if (is_show_all)
    {
        static const struct
        {
            const char *dev_;
            const char *type_;
            const char *mount_;
        } vfs_list[] =
            {
                {"procfs", "procfs", "/System/Process"},
                {"devfs", "devfs", "/System/Drivers"},
                {"hwfs", "hwfs", "/System/Hardware"},
                {"drivefs", "drivefs", "/System/Drives"},
                {"ipcfs", "ipcfs", "/System/IPC"}};
        for (usize v = 0; v < sizeof(vfs_list) / sizeof(vfs_list[0]) && num_entries < DF_MAX_ENTRIES; v++)
        {
            struct fs_entry *e = &entries[num_entries++];
            memset(e, 0, sizeof(*e));
            strcpy(e->dev_, vfs_list[v].dev_);
            strcpy(e->type_, vfs_list[v].type_);
            strcpy(e->mount_, vfs_list[v].mount_);
            e->is_virtual_ = true;
        }
    }
    if (is_inodes)
        printf(show_type ? "%-12s %-8s %8s %8s %8s %5s %s\n" : "%-12s %8s %8s %8s %5s %s\n", "Filesystem", show_type ? "Type" : "Inodes", show_type ? "Inodes" : "IUsed", show_type ? "IUsed" : "IFree", show_type ? "IFree" : "IUse%", show_type ? "IUse%" : "Mounted on", show_type ? "Mounted on" : "");
    else if (is_human)
    {
        if (show_type)
            printf("%-12s %-7s %10s %10s %10s %5s %s\n", "Filesystem", "Type", "Size", "Used", "Avail", "Use%", "Mounted on");
        else
            printf("%-12s %10s %10s %10s %5s %s\n", "Filesystem", "Size", "Used", "Avail", "Use%", "Mounted on");
    }
    else
    {
        const char *hdr = (block_size_kb == 1) ? "1K-blocks" : "1M-blocks";
        if (show_type)
            printf("%-12s %-7s %10s %10s %10s %5s %s\n", "Filesystem", "Type", hdr, "Used", "Available", "Use%", "Mounted on");
        else
            printf("%-12s %10s %10s %10s %5s %s\n", "Filesystem", hdr, "Used", "Available", "Use%", "Mounted on");
    }
    for (int i = 0; i < num_entries; i++)
    {
        struct fs_entry *e = &entries[i];
        if (!is_entry_match(e, filter_target))
            continue;
        int use_pct = (e->total_bytes_ > 0) ? (int)((e->used_bytes_ * 100ULL) / e->total_bytes_) : 0;
        if (is_inodes)
        {
            char u_str[8] = "-";
            if (e->total_inodes_ > 0)
            {
                snprintf(u_str, sizeof(u_str), "%d%%", (int)((e->used_inodes_ * 100U) / e->total_inodes_));
                if (show_type)
                    printf("%-12s %-8s %8u %8u %8u %5s %s\n", e->dev_, e->type_, e->total_inodes_, e->used_inodes_, e->free_inodes_, u_str, e->mount_);
                else
                    printf("%-12s %8u %8u %8u %5s %s\n", e->dev_, e->total_inodes_, e->used_inodes_, e->free_inodes_, u_str, e->mount_);
            }
            else if (show_type)
                printf("%-12s %-8s %8s %8s %8s %5s %s\n", e->dev_, e->type_, "-", "-", "-", "-", e->mount_);
            else
                printf("%-12s %8s %8s %8s %5s %s\n", e->dev_, "-", "-", "-", "-", e->mount_);
        }
        else if (is_human)
        {
            char sz[32], us[32], av[32], pct[16];
            fmt_human_bytes(e->total_bytes_, sz, sizeof(sz));
            fmt_human_bytes(e->used_bytes_, us, sizeof(us));
            fmt_human_bytes(e->avail_bytes_, av, sizeof(av));
            snprintf(pct, sizeof(pct), "%d%%", use_pct);
            if (show_type)
                printf("%-12s %-7s %10s %10s %10s %5s %s\n", e->dev_, e->type_, sz, us, av, pct, e->mount_);
            else
                printf("%-12s %10s %10s %10s %5s %s\n", e->dev_, sz, us, av, pct, e->mount_);
        }
        else
        {
            u64 unit = (block_size_kb == 1) ? 1024ULL : (1024ULL * 1024ULL);
            u64 tot = e->total_bytes_ / unit;
            u64 use = (block_size_kb == 1) ? (e->used_bytes_ / unit) : ((e->used_bytes_ + unit - 1) / unit);
            u64 av = e->avail_bytes_ / unit;
            char pct[16];
            snprintf(pct, sizeof(pct), "%d%%", use_pct);
            if (show_type)
                printf("%-12s %-7s %10llu %10llu %10llu %5s %s\n", e->dev_, e->type_, (unsigned long long)tot, (unsigned long long)use, (unsigned long long)av, pct, e->mount_);
            else
                printf("%-12s %10llu %10llu %10llu %5s %s\n", e->dev_, (unsigned long long)tot, (unsigned long long)use, (unsigned long long)av, pct, e->mount_);
        }
    }
    printf("\n");
    return 0;
}

// end