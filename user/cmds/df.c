// df.c
// last updated: 06/12/2026
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#define DF_MAX_ENTRIES 64
struct fs_entry
{
    char dev_[64];
    char type_[32];
    char mount_[128];
    dev_t st_dev_;
    u64 total_bytes_;
    u64 used_bytes_;
    u64 avail_bytes_;
    u64 total_inodes_;
    u64 used_inodes_;
    u64 free_inodes_;
    bool is_virtual_;
};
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
static void load_mount_entries(struct fs_entry *entries, int *out_cnt, int max_entries)
{
    *out_cnt = 0;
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
    char *p = buf;
    while (*p && *out_cnt < max_entries)
    {
        char *nl = strchr(p, '\n');
        if (nl)
            *nl = '\0';
        char dev[64] = {0}, mp[128] = {0}, fst[32] = {0};
        if (sscanf(p, "%63s %127s %31s", dev, mp, fst) == 3)
        {
            struct fs_entry *e = &entries[*out_cnt];
            memset(e, 0, sizeof(*e));
            snprintf(e->dev_, sizeof(e->dev_), "%s", dev);
            snprintf(e->mount_, sizeof(e->mount_), "%s", mp);
            snprintf(e->type_, sizeof(e->type_), "%s", fst);
            struct stat st;
            if (stat(mp, &st) == 0)
                e->st_dev_ = st.st_dev;
            struct statvfs sv;
            if (statvfs(mp, &sv) == 0)
            {
                u64 bsz = sv.f_frsize ? (u64)sv.f_frsize : (u64)sv.f_bsize;
                e->total_bytes_ = (u64)sv.f_blocks * bsz;
                u64 free_b = (u64)sv.f_bfree * bsz;
                e->avail_bytes_ = (u64)sv.f_bavail * bsz;
                e->used_bytes_ = (e->total_bytes_ >= free_b) ? (e->total_bytes_ - free_b) : 0;
                e->total_inodes_ = (u64)sv.f_files;
                e->free_inodes_ = (u64)sv.f_ffree;
                e->used_inodes_ = (e->total_inodes_ >= e->free_inodes_) ? (e->total_inodes_ - e->free_inodes_) : 0;
            }
            e->is_virtual_ = (e->total_bytes_ == 0);
            (*out_cnt)++;
        }
        if (!nl)
            break;
        p = nl + 1;
    }
    free(buf);
}
static int grp_entry_for_path(const struct fs_entry *entries, int cnt, const char *target)
{
    char canon[256];
    if (!realpath(target, canon))
        return -1;
    struct stat st;
    bool has_st = (stat(canon, &st) == 0);
    if (has_st && st.st_dev != 0)
    {
        for (int i = 0; i < cnt; i++)
        {
            if (entries[i].st_dev_ == st.st_dev)
                return i;
        }
    }
    int best = -1;
    usize best_len = 0;
    for (int i = 0; i < cnt; i++)
    {
        const char *mp = entries[i].mount_;
        usize mlen = strlen(mp);
        bool is_hit = (mlen == 1 && mp[0] == '/') || (strncmp(canon, mp, mlen) == 0 && (canon[mlen] == '\0' || canon[mlen] == '/'));
        if (is_hit && mlen >= best_len)
        {
            best_len = mlen;
            best = i;
        }
    }
    return best;
}
static void print_row(const struct fs_entry *e, bool is_inodes, bool is_human, bool should_show_type, bool is_posix, int block_size_kb)
{
    int use_pct = 0;
    if (e->total_bytes_ > 0)
    {
        u64 denom = e->used_bytes_ + e->avail_bytes_;
        use_pct = (denom > 0) ? (int)((e->used_bytes_ * 100ULL) / denom) : (int)((e->used_bytes_ * 100ULL) / e->total_bytes_);
    }
    if (is_posix)
    {
        u64 unit = (block_size_kb == 1024) ? (1024ULL * 1024ULL) : 1024ULL;
        u64 tot = e->total_bytes_ / unit;
        u64 use = e->used_bytes_ / unit;
        u64 av = e->avail_bytes_ / unit;
        printf("%s %llu %llu %llu %d%% %s\n", e->dev_, (unsigned long long)tot, (unsigned long long)use, (unsigned long long)av, use_pct, e->mount_);
        return;
    }
    if (is_inodes)
    {
        char u_str[8] = "-";
        if (e->total_inodes_ > 0)
        {
            snprintf(u_str, sizeof(u_str), "%d%%", (int)((e->used_inodes_ * 100ULL) / e->total_inodes_));
            if (should_show_type)
                printf("%-14s %-8s %8llu %8llu %8llu %5s %s\n", e->dev_, e->type_, (unsigned long long)e->total_inodes_, (unsigned long long)e->used_inodes_, (unsigned long long)e->free_inodes_, u_str, e->mount_);
            else
                printf("%-14s %8llu %8llu %8llu %5s %s\n", e->dev_, (unsigned long long)e->total_inodes_, (unsigned long long)e->used_inodes_, (unsigned long long)e->free_inodes_, u_str, e->mount_);
        }
        else if (should_show_type)
            printf("%-14s %-8s %8s %8s %8s %5s %s\n", e->dev_, e->type_, "-", "-", "-", "-", e->mount_);
        else
            printf("%-14s %8s %8s %8s %5s %s\n", e->dev_, "-", "-", "-", "-", e->mount_);
    }
    else if (is_human)
    {
        char sz[32], us[32], av[32], pct[16];
        fmt_human_bytes(e->total_bytes_, sz, sizeof(sz));
        fmt_human_bytes(e->used_bytes_, us, sizeof(us));
        fmt_human_bytes(e->avail_bytes_, av, sizeof(av));
        snprintf(pct, sizeof(pct), "%d%%", use_pct);
        if (should_show_type)
            printf("%-14s %-7s %10s %10s %10s %5s %s\n", e->dev_, e->type_, sz, us, av, pct, e->mount_);
        else
            printf("%-14s %10s %10s %10s %5s %s\n", e->dev_, sz, us, av, pct, e->mount_);
    }
    else
    {
        u64 unit = (block_size_kb == 1) ? 1024ULL : (1024ULL * 1024ULL);
        u64 tot = e->total_bytes_ / unit;
        u64 use = (block_size_kb == 1) ? (e->used_bytes_ / unit) : ((e->used_bytes_ + unit - 1) / unit);
        u64 av = e->avail_bytes_ / unit;
        char pct[16];
        snprintf(pct, sizeof(pct), "%d%%", use_pct);
        if (should_show_type)
            printf("%-14s %-7s %10llu %10llu %10llu %5s %s\n", e->dev_, e->type_, (unsigned long long)tot, (unsigned long long)use, (unsigned long long)av, pct, e->mount_);
        else
            printf("%-14s %10llu %10llu %10llu %5s %s\n", e->dev_, (unsigned long long)tot, (unsigned long long)use, (unsigned long long)av, pct, e->mount_);
    }
}
int main(int argc, char **argv)
{
    bool is_human = true;
    bool is_inodes = false;
    bool should_show_type = true;
    bool is_show_all = false;
    bool is_posix = false;
    int block_size_kb = 0;
    const char *targets[64];
    int ntargets = 0;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-h") == 0 || cmd__match_slash_ci(argv[i], "h"))
        {
            is_human = true;
            is_posix = false;
            block_size_kb = 0;
        }
        else if (strcmp(argv[i], "-k") == 0 || cmd__match_slash_ci(argv[i], "k"))
        {
            is_human = false;
            block_size_kb = 1;
        }
        else if (strcmp(argv[i], "-m") == 0 || cmd__match_slash_ci(argv[i], "m"))
        {
            is_human = false;
            block_size_kb = 1024;
        }
        else if (strcmp(argv[i], "-P") == 0 || strcmp(argv[i], "--portability") == 0)
        {
            is_posix = true;
            is_human = false;
            should_show_type = false;
            if (block_size_kb == 0)
                block_size_kb = 1;
        }
        else if (strcmp(argv[i], "-i") == 0 || cmd__match_slash_ci(argv[i], "i"))
            is_inodes = true;
        else if (strcmp(argv[i], "-T") == 0 || cmd__match_slash_ci(argv[i], "t"))
            should_show_type = true;
        else if (strcmp(argv[i], "-a") == 0 || cmd__match_slash_ci(argv[i], "a") || strcmp(argv[i], "--all") == 0)
            is_show_all = true;
        else if (cmd__match_slash(argv[i], "?") || strcmp(argv[i], "--help") == 0 || cmd__match_slash_ci(argv[i], "help"))
        {
            static const char *const usage[] = {"df [options] [file...]"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, /h", "show human readable sizes"},
                {"-k, /k", "use 1024-byte blocks"},
                {"-m, /m", "use 1048576-byte blocks"},
                {"-P, --portability", "use POSIX output format"},
                {"-i, /i", "show inode usage"},
                {"-T, /t", "show filesystem type"},
                {"-a, /a, --all", "include virtual filesystems"},
                {"--help, /?, /help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"df", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        else if (ntargets < 64)
            targets[ntargets++] = argv[i];
    }
    struct fs_entry entries[DF_MAX_ENTRIES];
    int num_entries = 0;
    load_mount_entries(entries, &num_entries, DF_MAX_ENTRIES);
    if (is_posix)
    {
        const char *hdr = (block_size_kb == 1024) ? "1048576-blocks" : "1024-blocks";
        printf("Filesystem %s Used Available Capacity Mounted on\n", hdr);
    }
    else if (is_inodes)
    {
        printf(should_show_type ? "%-14s %-8s %8s %8s %8s %5s %s\n" : "%-14s %8s %8s %8s %5s %s\n", "Filesystem", should_show_type ? "Type" : "Inodes", should_show_type ? "Inodes" : "IUsed", should_show_type ? "IUsed" : "IFree", should_show_type ? "IFree" : "IUse%", should_show_type ? "IUse%" : "Mounted on", should_show_type ? "Mounted on" : "");
    }
    else if (is_human)
    {
        if (should_show_type)
            printf("%-14s %-7s %10s %10s %10s %5s %s\n", "Filesystem", "Type", "Size", "Used", "Avail", "Use%", "Mounted on");
        else
            printf("%-14s %10s %10s %10s %5s %s\n", "Filesystem", "Size", "Used", "Avail", "Use%", "Mounted on");
    }
    else
    {
        const char *hdr = (block_size_kb == 1) ? "1K-blocks" : "1M-blocks";
        if (should_show_type)
            printf("%-14s %-7s %10s %10s %10s %5s %s\n", "Filesystem", "Type", hdr, "Used", "Available", "Use%", "Mounted on");
        else
            printf("%-14s %10s %10s %10s %5s %s\n", "Filesystem", hdr, "Used", "Available", "Use%", "Mounted on");
    }
    int errs = 0;
    if (ntargets > 0)
    {
        for (int t = 0; t < ntargets; t++)
        {
            int idx = grp_entry_for_path(entries, num_entries, targets[t]);
            if (idx < 0)
            {
                cmd__err_errno_line("df", errno ? errno : ENOENT, "cannot access '%s'", targets[t]);
                errs++;
                continue;
            }
            print_row(&entries[idx], is_inodes, is_human, should_show_type, is_posix, block_size_kb);
        }
    }
    else
    {
        for (int i = 0; i < num_entries; i++)
        {
            if (entries[i].is_virtual_ && !is_show_all)
                continue;
            print_row(&entries[i], is_inodes, is_human, should_show_type, is_posix, block_size_kb);
        }
    }
    if (!is_posix)
        cmd__tty_gap();
    return errs > 0 ? 1 : 0;
}

// end