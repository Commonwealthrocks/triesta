// du.c
// last updated: 26/12/2026
#include "cmd_common.h"
#include <errno.h>
#include <stdlib.h>
#include <sys/stat.h>
static void print_usage(void)
{
    static const char *const usage[] = {"du [options] [file...]"};
    static const struct cmd_opt_doc opts[] = {
        {"-a, --all", "write counts for all files, not just directories"},
        {"-b, --bytes", "show apparent size in bytes"},
        {"-c, --total", "produce a grand total"},
        {"-d, --max-depth=N", "print total for a directory only if N or fewer levels deep"},
        {"-h, --human-readable", "print sizes in human readable format"},
        {"-k", "use 1024-byte blocks (default)"},
        {"-s, --summarize", "display only a total for each argument"},
        {"--help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"du", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
struct du_opts
{
    bool is_all_;
    bool is_bytes_;
    bool is_human_;
    bool is_summary_;
    bool is_total_;
    int max_depth_;
};
static void fmt_du_size(u64 bytes, const struct du_opts *opt, char *out, usize cap)
{
    if (opt->is_bytes_)
    {
        snprintf(out, cap, "%llu", (unsigned long long)bytes);
        return;
    }
    if (!opt->is_human_)
    {
        u64 kb = (bytes + 1023ULL) / 1024ULL;
        snprintf(out, cap, "%llu", (unsigned long long)kb);
        return;
    }
    static const char *const units[] = {"", "K", "M", "G", "T"};
    u64 v = bytes;
    int u = 0;
    while (v >= 1024 && u < 4)
    {
        v /= 1024;
        u++;
    }
    if (u == 0)
    {
        snprintf(out, cap, "%llu", (unsigned long long)bytes);
        return;
    }
    u64 div = 1ULL << (u * 10);
    u64 whole = bytes / div;
    u64 tenth = ((bytes % div) * 10) / div;
    if (whole < 10)
        snprintf(out, cap, "%llu.%llu%s", (unsigned long long)whole, (unsigned long long)tenth, units[u]);
    else
        snprintf(out, cap, "%llu%s", (unsigned long long)whole, units[u]);
}
static void print_du_row(u64 bytes, const char *path, const struct du_opts *opt)
{
    char sbuf[32];
    fmt_du_size(bytes, opt, sbuf, sizeof(sbuf));
    printf("%s\t%s\n", sbuf, path);
}
static u64 entry_disk_bytes(const struct stat *st, bool is_apparent)
{
    if (is_apparent)
        return (st->st_size > 0) ? (u64)st->st_size : 0;
    if (st->st_blocks > 0)
        return (u64)st->st_blocks * 512ULL;
    u64 sz = (st->st_size > 0) ? (u64)st->st_size : 0;
    if (sz == 0)
        return 0;
    return ((sz + 4095ULL) / 4096ULL) * 4096ULL;
}
static u64 walk_du_path(const char *path, int depth, struct cmd_dir_guard *guard, const struct du_opts *opt, int *out_rc)
{
    struct stat st;
    if (lstat(path, &st) != 0)
    {
        cmd__err_errno_line("du", errno, "cannot access '%s'", path);
        *out_rc = 1;
        return 0;
    }
    bool is_dir = (st.is_dir || S_ISDIR(st.st_mode)) && !S_ISLNK(st.st_mode);
    u64 total = entry_disk_bytes(&st, opt->is_bytes_);
    if (!is_dir)
    {
        if (depth == 0 || (opt->is_all_ && !opt->is_summary_ && (opt->max_depth_ < 0 || depth <= opt->max_depth_)))
            print_du_row(total, path, opt);
        return total;
    }
    if (!cmd__walk_enter(guard, path, false))
        return total;
    bool is_drives_root = cmd__is_drives_root_dir(path);
    int cnt = 0;
    struct tin_dirent *ents = cmd__alloc_readdir("du", path, 512, &cnt, out_rc);
    if (ents)
    {
        for (int i = 0; i < cnt; i++)
        {
            const char *name = ents[i].name;
            if (!name[0] || strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
                continue;
            if (is_drives_root && (name[0] == 'C' || name[0] == 'c') && name[1] == '\0')
                continue;
            char child[PATH_MAX];
            cmd__join_path(child, sizeof(child), path, name);
            total += walk_du_path(child, depth + 1, guard, opt, out_rc);
        }
        free(ents);
    }
    cmd__walk_leave(guard);
    if (depth == 0 || (!opt->is_summary_ && (opt->max_depth_ < 0 || depth <= opt->max_depth_)))
        print_du_row(total, path, opt);
    return total;
}
static bool parse_depth(const char *s, int *out_val)
{
    if (!s || !s[0] || s[0] == '-')
        return false;
    errno = 0;
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (errno != 0 || !end || *end != '\0' || v < 0 || v > 1024)
        return false;
    *out_val = (int)v;
    return true;
}
int main(int argc, char **argv)
{
    struct du_opts opt;
    memset(&opt, 0, sizeof(opt));
    opt.max_depth_ = -1;
    const char **paths = (const char **)malloc(sizeof(char *) * (usize)(argc > 1 ? argc : 1));
    if (!paths)
    {
        cmd__err_errno("du", ENOMEM, "out of memory");
        return 1;
    }
    int npaths = 0;
    bool is_end_opts = false;
    for (int i = 1; i < argc; i++)
    {
        const char *arg = argv[i];
        if (!is_end_opts && strcmp(arg, "--") == 0)
        {
            is_end_opts = true;
            continue;
        }
        if (!is_end_opts && strcmp(arg, "--help") == 0)
        {
            print_usage();
            return 0;
        }
        if (!is_end_opts && strcmp(arg, "--all") == 0)
        {
            opt.is_all_ = true;
            continue;
        }
        if (!is_end_opts && strcmp(arg, "--bytes") == 0)
        {
            opt.is_bytes_ = true;
            opt.is_human_ = false;
            continue;
        }
        if (!is_end_opts && strcmp(arg, "--total") == 0)
        {
            opt.is_total_ = true;
            continue;
        }
        if (!is_end_opts && strcmp(arg, "--human-readable") == 0)
        {
            opt.is_human_ = true;
            opt.is_bytes_ = false;
            continue;
        }
        if (!is_end_opts && strcmp(arg, "--summarize") == 0)
        {
            opt.is_summary_ = true;
            opt.max_depth_ = 0;
            continue;
        }
        if (!is_end_opts && strncmp(arg, "--max-depth=", 12) == 0)
        {
            if (!parse_depth(arg + 12, &opt.max_depth_))
            {
                cmd__err_line("du", "invalid maximum depth '%s'", arg + 12);
                return 1;
            }
            continue;
        }
        if (!is_end_opts && strcmp(arg, "-d") == 0)
        {
            if (i + 1 >= argc || !parse_depth(argv[++i], &opt.max_depth_))
            {
                cmd__err_line("du", "invalid maximum depth");
                return 1;
            }
            continue;
        }
        if (!is_end_opts && arg[0] == '-' && arg[1] != '\0' && arg[1] != '-')
        {
            for (int k = 1; arg[k]; k++)
            {
                char c = arg[k];
                if (c == 'a')
                    opt.is_all_ = true;
                else if (c == 'b')
                {
                    opt.is_bytes_ = true;
                    opt.is_human_ = false;
                }
                else if (c == 'c')
                    opt.is_total_ = true;
                else if (c == 'h')
                {
                    opt.is_human_ = true;
                    opt.is_bytes_ = false;
                }
                else if (c == 'k')
                {
                    opt.is_human_ = false;
                    opt.is_bytes_ = false;
                }
                else if (c == 's')
                {
                    opt.is_summary_ = true;
                    opt.max_depth_ = 0;
                }
                else if (c == 'd')
                {
                    const char *val = (arg[k + 1] != '\0') ? (arg + k + 1) : ((i + 1 < argc) ? argv[++i] : NULL);
                    if (!parse_depth(val, &opt.max_depth_))
                    {
                        cmd__err_line("du", "invalid maximum depth");
                        return 1;
                    }
                    break;
                }
                else
                {
                    cmd__err_line("du", "invalid option -- '%c'", c);
                    return 1;
                }
            }
            continue;
        }
        if (!is_end_opts && arg[0] == '-' && arg[1] == '-')
        {
            cmd__err_line("du", "unrecognized option '%s'", arg);
            return 1;
        }
        paths[npaths++] = arg;
    }
    if (npaths == 0)
        paths[npaths++] = ".";
    int rc = 0;
    u64 grand_total = 0;
    for (int i = 0; i < npaths; i++)
    {
        struct cmd_dir_guard guard;
        cmd__walk_init(&guard);
        grand_total += walk_du_path(paths[i], 0, &guard, &opt, &rc);
    }
    free(paths);
    if (opt.is_total_)
        print_du_row(grand_total, "total", &opt);
    return rc;
}

// end