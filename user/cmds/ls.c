// ls.c
// last updated: 27/12/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
struct ls_opts
{
    bool is_recursive_;
    bool is_show_all_;
    bool is_almost_all_;
    bool is_long_;
    bool is_human_;
    bool is_numeric_;
    bool is_one_per_line_;
    bool is_classify_;
    bool is_dir_only_;
    bool is_show_inode_;
    bool is_sort_time_;
};
static int fetch_term_cols(void)
{
    struct winsize ws;
    if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0)
        return ws.ws_col;
    char *cols = getenv("COLUMNS");
    if (cols)
    {
        int v = atoi(cols);
        if (v > 20)
            return v;
    }
    return 80;
}
static const char *fetch_classify_suffix(bool is_dir, u32 mode, bool is_classify)
{
    if (!is_classify)
        return "";
    if (S_ISLNK(mode))
        return "@";
    if (is_dir)
        return "/";
    if (mode & 0111U)
        return "*";
    return "";
}
static const char *fetch_entry_color(bool is_dir, u32 mode, bool use_color)
{
    if (!use_color)
        return "";
    if (S_ISLNK(mode))
        return "\033[36m";
    if (is_dir || S_ISDIR(mode))
        return "\033[1;34m";
    if (mode & 0111U)
        return "\033[32m";
    return "";
}
static int cmp_dirent_name(const void *a, const void *b)
{
    const struct tin_dirent *da = (const struct tin_dirent *)a;
    const struct tin_dirent *db = (const struct tin_dirent *)b;
    return strcmp(da->name, db->name);
}
static int cmp_str_ptr(const void *a, const void *b)
{
    const char *const *sa = (const char *const *)a;
    const char *const *sb = (const char *const *)b;
    return strcmp(*sa, *sb);
}
static int cmp_str_mtime(const void *a, const void *b)
{
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    struct stat sta, stb;
    memset(&sta, 0, sizeof(sta));
    memset(&stb, 0, sizeof(stb));
    stat(sa, &sta);
    stat(sb, &stb);
    if (stb.st_mtime != sta.st_mtime)
        return (stb.st_mtime > sta.st_mtime) ? 1 : -1;
    return strcmp(sa, sb);
}
static u32 resolve_entry_mode(const char *dir_path, const char *name, bool is_dir)
{
    u32 mode = is_dir ? 0755U : 0644U;
    if (is_dir)
        return mode;
    char full_path[PATH_MAX];
    struct stat st;
    if (dir_path && dir_path[0] != '\0')
        cmd__join_path(full_path, sizeof(full_path), dir_path, name);
    else
        snprintf(full_path, sizeof(full_path), "%s", name);
    if (lstat(full_path, &st) == 0 && st.mode)
        mode = st.mode;
    return mode;
}
static const char *ls_sort_dir__ = NULL;
static int cmp_dirent_mtime(const void *a, const void *b)
{
    const struct tin_dirent *da = (const struct tin_dirent *)a;
    const struct tin_dirent *db = (const struct tin_dirent *)b;
    char pa[PATH_MAX], pb[PATH_MAX];
    if (ls_sort_dir__ && ls_sort_dir__[0] != '\0')
    {
        cmd__join_path(pa, sizeof(pa), ls_sort_dir__, da->name);
        cmd__join_path(pb, sizeof(pb), ls_sort_dir__, db->name);
    }
    else
    {
        snprintf(pa, sizeof(pa), "%s", da->name);
        snprintf(pb, sizeof(pb), "%s", db->name);
    }
    struct stat sta, stb;
    memset(&sta, 0, sizeof(sta));
    memset(&stb, 0, sizeof(stb));
    lstat(pa, &sta);
    lstat(pb, &stb);
    if (stb.st_mtime != sta.st_mtime)
        return (stb.st_mtime > sta.st_mtime) ? 1 : -1;
    return strcmp(da->name, db->name);
}
static void print_long_entry(const char *dir_path, const char *name, u64 size, bool is_dir, const struct ls_opts *opts)
{
    char full_path[PATH_MAX];
    if (dir_path && dir_path[0] != '\0')
        cmd__join_path(full_path, sizeof(full_path), dir_path, name);
    else
        snprintf(full_path, sizeof(full_path), "%s", name);
    struct stat st;
    u32 mode = is_dir ? 0755U : 0644U;
    u32 uid = 0, gid = 0;
    u32 nlink = is_dir ? 2U : 1U;
    bool entry_is_dir = is_dir;
    u64 ino = 0;
    if (lstat(full_path, &st) == 0)
    {
        if (st.mode)
        {
            mode = st.mode;
            entry_is_dir = S_ISDIR(mode);
        }
        uid = st.uid;
        gid = st.gid;
        size = (u64)st.size;
        ino = (u64)st.st_ino;
        nlink = st.st_nlink ? st.st_nlink : (entry_is_dir ? 2U : 1U);
    }
    u32 raw_fl = 0;
    if (getflags(full_path, &raw_fl) != 0)
        raw_fl = 0;
    char flags_str[16];
    cmd__fmt_flags_short(raw_fl, flags_str, sizeof(flags_str));
    char mode_str[16];
    cmd__fmt_mode(mode, entry_is_dir, mode_str);
    char owner_str[32];
    char group_str[32];
    if (opts->is_numeric_)
    {
        snprintf(owner_str, sizeof(owner_str), "%u", uid);
        snprintf(group_str, sizeof(group_str), "%u", gid);
    }
    else
    {
        cmd__uid_to_name(uid, owner_str, sizeof(owner_str));
        cmd__gid_to_name(gid, group_str, sizeof(group_str));
    }
    bool use_color = (isatty(1) != 0);
    const char *col = fetch_entry_color(entry_is_dir, mode, use_color);
    const char *rst = (col[0] != '\0') ? "\033[0m" : "";
    const char *suf = fetch_classify_suffix(entry_is_dir, mode, opts->is_classify_);
    if (opts->is_show_inode_)
        printf("%llu ", (unsigned long long)ino);
    char sz_buf[24];
    if (opts->is_human_)
    {
        static const char *const units[] = {"", "K", "M", "G"};
        u64 b = (u64)size;
        int u = 0;
        u64 v = b;
        while (v >= 1024 && u < 3)
        {
            v /= 1024;
            u++;
        }
        if (u == 0)
            snprintf(sz_buf, sizeof(sz_buf), "%8llu", (unsigned long long)b);
        else
        {
            u64 div = 1ULL << (u * 10);
            u64 whole = b / div;
            u64 tenth = ((b % div) * 10) / div;
            if (whole < 10)
                snprintf(sz_buf, sizeof(sz_buf), "%5llu.%llu%s", (unsigned long long)whole, (unsigned long long)tenth, units[u]);
            else
                snprintf(sz_buf, sizeof(sz_buf), "%7llu%s", (unsigned long long)whole, units[u]);
        }
    }
    else
        snprintf(sz_buf, sizeof(sz_buf), "%8llu", (unsigned long long)size);
    if (S_ISLNK(mode))
    {
        char target[PATH_MAX];
        ssize_t tlen = readlink(full_path, target, sizeof(target) - 1);
        if (tlen < 0)
            tlen = 0;
        target[tlen] = '\0';
        printf("%s %s %2u %-8s %-8s %s %s%s%s%s -> %s\n", mode_str, flags_str, nlink, owner_str, group_str, sz_buf, col, name, rst, suf, target);
    }
    else
        printf("%s %s %2u %-8s %-8s %s %s%s%s%s\n", mode_str, flags_str, nlink, owner_str, group_str, sz_buf, col, name, rst, suf);
}
static void print_name_grid(const char *dir_path, const struct tin_dirent *entries, int count, const struct ls_opts *opts)
{
    if (count <= 0)
        return;
    bool use_color = (isatty(1) != 0);
    char (*items)[272] = (char (*)[272])malloc((usize)count * sizeof(*items));
    u32 *modes = (u32 *)malloc((usize)count * sizeof(*modes));
    if (!items || !modes)
    {
        free(items);
        free(modes);
        return;
    }
    usize max_w = 0;
    for (int i = 0; i < count; i++)
    {
        bool is_d = (entries[i].is_dir != 0);
        u32 mode = (opts->is_classify_ || use_color) ? resolve_entry_mode(dir_path, entries[i].name, is_d) : (is_d ? 0755U : 0644U);
        modes[i] = mode;
        const char *suf = fetch_classify_suffix(is_d, mode, opts->is_classify_);
        if (opts->is_show_inode_)
        {
            char fp[PATH_MAX];
            struct stat ist;
            if (dir_path && dir_path[0] != '\0')
                cmd__join_path(fp, sizeof(fp), dir_path, entries[i].name);
            else
                snprintf(fp, sizeof(fp), "%s", entries[i].name);
            unsigned long long ino = (lstat(fp, &ist) == 0) ? (unsigned long long)ist.st_ino : 0ULL;
            snprintf(items[i], sizeof(items[i]), "%llu %s%s", ino, entries[i].name, suf);
        }
        else
            snprintf(items[i], sizeof(items[i]), "%s%s", entries[i].name, suf);
        usize len = strlen(items[i]);
        if (len > max_w)
            max_w = len;
    }
    if (opts->is_one_per_line_ || !use_color)
    {
        for (int i = 0; i < count; i++)
        {
            const char *col = fetch_entry_color(entries[i].is_dir != 0, modes[i], use_color);
            const char *rst = (col[0] != '\0') ? "\033[0m" : "";
            printf("%s%s%s\n", col, items[i], rst);
        }
        free(items);
        free(modes);
        return;
    }
    usize col_w = max_w + 2;
    int term_cols = fetch_term_cols();
    int ncols = (int)((usize)term_cols / col_w);
    if (ncols < 1)
        ncols = 1;
    int nrows = (count + ncols - 1) / ncols;
    for (int r = 0; r < nrows; r++)
    {
        for (int c = 0; c < ncols; c++)
        {
            int idx = c * nrows + r;
            if (idx >= count)
                break;
            const char *col = fetch_entry_color(entries[idx].is_dir != 0, modes[idx], use_color);
            const char *rst = (col[0] != '\0') ? "\033[0m" : "";
            bool is_row_end = ((c + 1) * nrows + r >= count) || (c + 1 == ncols);
            printf("%s%s%s", col, items[idx], rst);
            if (is_row_end)
                putchar('\n');
            else
            {
                usize vis_len = strlen(items[idx]);
                for (usize s = vis_len; s < col_w; s++)
                    putchar(' ');
            }
        }
    }
    free(items);
    free(modes);
}
static struct cmd_dir_guard ls_guard__;
static void list_dir(const char *path, const struct ls_opts *opts, bool show_header, bool *out_first, bool *out_printed, int *out_err)
{
    if (opts->is_recursive_ && !cmd__walk_enter(&ls_guard__, path, ls_guard__.depth_ == 0))
        return;
    int count = 0;
    struct tin_dirent *entries = cmd__alloc_readdir("ls", path, 256, &count, out_err);
    if (!entries)
    {
        if (opts->is_recursive_)
            cmd__walk_leave(&ls_guard__);
        if (out_err)
            *out_err = 2;
        return;
    }
    struct tin_dirent *shown = (struct tin_dirent *)malloc((usize)(count > 0 ? count : 1) * sizeof(*shown));
    if (!shown)
    {
        free(entries);
        if (opts->is_recursive_)
            cmd__walk_leave(&ls_guard__);
        if (out_err)
            *out_err = 2;
        return;
    }
    if (opts->is_sort_time_)
    {
        ls_sort_dir__ = path;
        qsort(entries, (usize)count, sizeof(entries[0]), cmp_dirent_mtime);
        ls_sort_dir__ = NULL;
    }
    else
        qsort(entries, (usize)count, sizeof(entries[0]), cmp_dirent_name);
    int shown_cnt = 0;
    for (int i = 0; i < count; i++)
    {
        const char *nm = entries[i].name;
        bool is_dot = (strcmp(nm, ".") == 0 || strcmp(nm, "..") == 0);
        if (is_dot && !opts->is_show_all_)
            continue;
        if (!opts->is_show_all_ && !opts->is_almost_all_ && (nm[0] == '.' || strcmp(nm, "lost+found") == 0))
            continue;
        if (!opts->is_show_all_ && strcmp(nm, "lost+found") == 0)
            continue;
        shown[shown_cnt++] = entries[i];
    }
    free(entries);
    if (show_header || opts->is_recursive_)
    {
        if (!*out_first)
            printf("\n");
        *out_first = false;
        printf("%s:\n", path);
        if (out_printed)
            *out_printed = true;
    }
    else
        *out_first = false;
    if (opts->is_long_)
    {
        for (int i = 0; i < shown_cnt; i++)
        {
            print_long_entry(path, shown[i].name, shown[i].size, shown[i].is_dir != 0, opts);
            if (out_printed)
                *out_printed = true;
        }
    }
    else
    {
        if (shown_cnt > 0 && out_printed)
            *out_printed = true;
        print_name_grid(path, shown, shown_cnt, opts);
    }
    if (opts->is_recursive_ && !cmd__is_drives_root_dir(path))
    {
        for (int i = 0; i < shown_cnt; i++)
        {
            if (!shown[i].is_dir)
                continue;
            if (strcmp(shown[i].name, ".") == 0 || strcmp(shown[i].name, "..") == 0)
                continue;
            char new_path[PATH_MAX];
            cmd__join_path(new_path, sizeof(new_path), path, shown[i].name);
            list_dir(new_path, opts, true, out_first, out_printed, out_err);
        }
    }
    free(shown);
    if (opts->is_recursive_)
        cmd__walk_leave(&ls_guard__);
}
static void print_usage(void)
{
    static const char *const usage[] = {"ls [options] [path...]"};
    static const struct cmd_opt_doc opts[] = {
        {"-a, --all", "do not ignore entries starting with ."},
        {"-A", "do not list implied . and .."},
        {"-l", "use long listing format"},
        {"-h, --human-readable", "print human readable sizes with -l"},
        {"-n", "list numeric UID and GID in long format"},
        {"-1", "list one file per line"},
        {"-F", "append indicator (/ for dirs, * for exec, @ for links)"},
        {"-R, -r", "list subdirectories recursively"},
        {"--help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"ls", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    char cwd_buf[PATH_MAX];
    usize arg_cap = (usize)(argc > 1 ? argc : 1);
    const char **paths = (const char **)malloc(sizeof(char *) * arg_cap);
    if (!paths)
        return 2;
    int num_paths = 0;
    struct ls_opts opts;
    memset(&opts, 0, sizeof(opts));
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
        if (!is_end_opts && strcmp(arg, "--human-readable") == 0)
        {
            opts.is_human_ = true;
            continue;
        }
        if (!is_end_opts && strncmp(arg, "--color", 7) == 0)
            continue;
        if (!is_end_opts && strcmp(arg, "--all") == 0)
        {
            opts.is_show_all_ = true;
            continue;
        }
        if (!is_end_opts && arg[0] == '-' && arg[1] != '\0' && arg[1] != '-')
        {
            bool is_unknown = false;
            for (int k = 1; arg[k]; k++)
            {
                switch (arg[k])
                {
                case 'a':
                    opts.is_show_all_ = true;
                    break;
                case 'A':
                    opts.is_almost_all_ = true;
                    break;
                case 'd':
                    opts.is_dir_only_ = true;
                    break;
                case 'i':
                    opts.is_show_inode_ = true;
                    break;
                case 't':
                    opts.is_sort_time_ = true;
                    break;
                case 'l':
                    opts.is_long_ = true;
                    break;
                case 'h':
                    opts.is_human_ = true;
                    break;
                case 'L':
                    break;
                case 'n':
                    opts.is_numeric_ = true;
                    opts.is_long_ = true;
                    break;
                case '1':
                    opts.is_one_per_line_ = true;
                    break;
                case 'F':
                    opts.is_classify_ = true;
                    break;
                case 's':
                case 'r':
                case 'R':
                    opts.is_recursive_ = true;
                    break;
                default:
                    is_unknown = true;
                    break;
                }
            }
            if (!is_unknown)
                continue;
        }
        paths[num_paths++] = arg;
    }
    if (num_paths == 0)
    {
        if (opts.is_dir_only_ || !cmd__fmt_cwd(cwd_buf, sizeof(cwd_buf)))
        {
            cwd_buf[0] = '.';
            cwd_buf[1] = '\0';
        }
        paths[0] = cwd_buf;
        num_paths = 1;
    }
    const char **file_args = (const char **)malloc(sizeof(char *) * (usize)num_paths);
    const char **dir_args = (const char **)malloc(sizeof(char *) * (usize)num_paths);
    if (!file_args || !dir_args)
    {
        free(paths);
        free(file_args);
        free(dir_args);
        return 2;
    }
    int n_files = 0;
    int n_dirs = 0;
    int exit_code = 0;
    for (int p = 0; p < num_paths; p++)
    {
        const char *path = paths[p];
        if (!opts.is_dir_only_ && path[0] == '.' && path[1] == '\0' && num_paths == 1 && !opts.is_recursive_)
        {
            if (cmd__fmt_cwd(cwd_buf, sizeof(cwd_buf)))
                path = cwd_buf;
        }
        struct stat st;
        if (stat(path, &st) == 0)
        {
            if (st.is_dir && !opts.is_dir_only_)
                dir_args[n_dirs++] = path;
            else
                file_args[n_files++] = path;
        }
        else
        {
            int saved_err = errno;
            struct tin_dirent test_entries[1];
            if (!opts.is_dir_only_ && triesta_readdir(path, test_entries, 1) >= 0)
                dir_args[n_dirs++] = path;
            else
            {
                int err = saved_err ? saved_err : errno;
                cmd__err_errno_line("ls", err, "cannot access '%s'", path);
                exit_code = 2;
            }
        }
    }
    bool is_first = true;
    bool printed = false;
    if (n_files > 0)
    {
        qsort(file_args, (usize)n_files, sizeof(file_args[0]), opts.is_sort_time_ ? cmp_str_mtime : cmp_str_ptr);
        if (opts.is_long_)
        {
            for (int i = 0; i < n_files; i++)
            {
                print_long_entry("", file_args[i], 0, false, &opts);
                printed = true;
            }
        }
        else
        {
            struct tin_dirent *f_ents = (struct tin_dirent *)calloc((usize)n_files, sizeof(*f_ents));
            if (f_ents)
            {
                for (int i = 0; i < n_files; i++)
                    strncpy(f_ents[i].name, file_args[i], sizeof(f_ents[i].name) - 1);
                print_name_grid("", f_ents, n_files, &opts);
                free(f_ents);
            }
            printed = true;
        }
        is_first = false;
    }
    bool show_hdr = (num_paths > 1) || (n_dirs > 1) || (n_files > 0 && n_dirs > 0);
    for (int i = 0; i < n_dirs; i++)
        list_dir(dir_args[i], &opts, show_hdr, &is_first, &printed, &exit_code);
    free(file_args);
    free(dir_args);
    free(paths);
    if (printed && isatty(1))
        printf("\n");
    if (exit_code != 0)
        fprintf(stderr, "\n");
    return exit_code;
}

// end