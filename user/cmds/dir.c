// dir.c
// last updated: 30/11/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
struct dir_opts
{
    bool is_recursive_;
    bool is_show_all_;
    bool is_long_;
    bool is_numeric_;
    bool is_bare_;
    bool is_wide_;
    bool is_classify_;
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
static void print_entry(const char *dir_path, const char *name, u32 size, bool is_dir, const struct dir_opts *opts, int *out_files, int *out_dirs, u32 *out_size)
{
    bool has_space = (strchr(name, ' ') != NULL);
    bool use_color = (isatty(1) != 0);
    if (opts->is_bare_ && !opts->is_long_)
    {
        u32 mode = is_dir ? 0755U : 0644U;
        if ((opts->is_classify_ || use_color) && !is_dir)
        {
            char full_path[256];
            struct stat st;
            if (dir_path[0] != '\0')
                cmd__join_path(full_path, sizeof(full_path), dir_path, name);
            else
                snprintf(full_path, sizeof(full_path), "%s", name);
            if (lstat(full_path, &st) == 0 && st.mode)
                mode = st.mode;
        }
        const char *col = fetch_entry_color(is_dir, mode, use_color);
        const char *rst = (col[0] != '\0') ? "\033[0m" : "";
        const char *suf = fetch_classify_suffix(is_dir, mode, opts->is_classify_);
        printf("%s%s%s%s\n", col, name, rst, suf);
        if (is_dir && out_dirs)
            (*out_dirs)++;
        if (!is_dir)
        {
            if (out_files)
                (*out_files)++;
            if (out_size)
                (*out_size) += size;
        }
        return;
    }
    if (opts->is_long_)
    {
        char full_path[256];
        if (dir_path[0] != '\0')
            cmd__join_path(full_path, sizeof(full_path), dir_path, name);
        else
            snprintf(full_path, sizeof(full_path), "%s", name);
        struct stat st;
        u32 mode = is_dir ? 0755U : 0644U;
        u32 uid = 0, gid = 0;
        bool entry_is_dir = is_dir;
        if (lstat(full_path, &st) == 0)
        {
            if (st.mode)
            {
                mode = st.mode;
                entry_is_dir = S_ISDIR(mode);
            }
            uid = st.uid;
            gid = st.gid;
            size = st.size;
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
        const char *col = fetch_entry_color(entry_is_dir, mode, use_color);
        const char *rst = (col[0] != '\0') ? "\033[0m" : "";
        const char *suf = fetch_classify_suffix(entry_is_dir, mode, opts->is_classify_);
        if (S_ISLNK(mode))
        {
            char target[256];
            ssize_t tlen = readlink(full_path, target, sizeof(target) - 1);
            if (tlen < 0)
                tlen = 0;
            target[tlen] = '\0';
            printf("%s %s %2d %-8s %-8s %8u %s%s%s%s -> %s\n", mode_str, flags_str, 1, owner_str, group_str, size, col, name, rst, suf, target);
            if (out_files)
                (*out_files)++;
            if (out_size)
                (*out_size) += size;
        }
        else if (entry_is_dir)
        {
            printf("%s %s %2d %-8s %-8s %8u %s%s%s%s\n", mode_str, flags_str, 2, owner_str, group_str, size, col, name, rst, suf);
            if (out_dirs)
                (*out_dirs)++;
        }
        else
        {
            printf("%s %s %2d %-8s %-8s %8u %s%s%s%s\n", mode_str, flags_str, 1, owner_str, group_str, size, col, name, rst, suf);
            if (out_files)
                (*out_files)++;
            if (out_size)
                (*out_size) += size;
        }
        return;
    }
    u32 mode = is_dir ? 0755U : 0644U;
    if ((opts->is_classify_ || use_color) && !is_dir)
    {
        char full_path[256];
        struct stat st;
        if (dir_path[0] != '\0')
            cmd__join_path(full_path, sizeof(full_path), dir_path, name);
        else
            snprintf(full_path, sizeof(full_path), "%s", name);
        if (lstat(full_path, &st) == 0 && st.mode)
            mode = st.mode;
    }
    const char *suf = fetch_classify_suffix(is_dir, mode, opts->is_classify_);
    const char *col = fetch_entry_color(is_dir, mode, use_color);
    const char *rst = (col[0] != '\0') ? "\033[0m" : "";
    if (is_dir)
    {
        printf(has_space ? "%s<DIR>%s          %s\"%s\"%s%s\n" : "%s<DIR>%s          %s%s%s%s\n", col, rst, col, name, rst, suf);
        if (out_dirs)
            (*out_dirs)++;
    }
    else
    {
        printf(has_space ? "     %9u %s\"%s\"%s%s\n" : "     %9u %s%s%s%s\n", size, col, name, rst, suf);
        if (out_files)
            (*out_files)++;
        if (out_size)
            (*out_size) += size;
    }
}
static void print_wide_entries(struct tin_dirent *shown, int shown_cnt, int *out_files, int *out_dirs, u32 *out_size)
{
    if (shown_cnt <= 0)
        return;
    bool use_color = (isatty(1) != 0);
    usize max_w = 0;
    for (int i = 0; i < shown_cnt; i++)
    {
        usize len = strlen(shown[i].name) + (shown[i].is_dir ? 2 : 0);
        if (len > max_w)
            max_w = len;
    }
    usize cell_w = max_w + 2;
    int term_cols = fetch_term_cols();
    int ncols = (int)((usize)term_cols / cell_w);
    if (ncols < 1)
        ncols = 1;
    for (int i = 0; i < shown_cnt; i++)
    {
        char item[272];
        const char *col = "";
        if (shown[i].is_dir)
        {
            snprintf(item, sizeof(item), "[%s]", shown[i].name);
            if (use_color)
                col = "\033[1;34m";
            if (out_dirs)
                (*out_dirs)++;
        }
        else
        {
            snprintf(item, sizeof(item), "%s", shown[i].name);
            if (out_files)
                (*out_files)++;
            if (out_size)
                (*out_size) += shown[i].size;
        }
        const char *rst = (col[0] != '\0') ? "\033[0m" : "";
        bool is_row_end = (((i + 1) % ncols) == 0) || (i + 1 == shown_cnt);
        printf("%s%s%s", col, item, rst);
        if (is_row_end)
            putchar('\n');
        else
        {
            usize vis_len = strlen(item);
            for (usize s = vis_len; s < cell_w; s++)
                putchar(' ');
        }
    }
}
static struct cmd_dir_guard dir_guard__;
static void list_dir(const char *path, const struct dir_opts *opts, bool *out_first, int *out_files, int *out_dirs, u32 *out_size, int *out_err)
{
    if (opts->is_recursive_ && !cmd__walk_enter(&dir_guard__, path, dir_guard__.depth_ == 0))
        return;
    struct tin_dirent *entries = (struct tin_dirent *)malloc(1024 * sizeof(*entries));
    struct tin_dirent *shown = (struct tin_dirent *)malloc(1024 * sizeof(*shown));
    if (!entries || !shown)
    {
        free(entries);
        free(shown);
        if (opts->is_recursive_)
            cmd__walk_leave(&dir_guard__);
        if (out_err)
            *out_err = 2;
        return;
    }
    int count = triesta_readdir(path, entries, 1024);
    if (count < 0)
    {
        cmd__err_errno_line("dir", errno, "cannot access '%s'", path);
        free(entries);
        free(shown);
        if (opts->is_recursive_)
            cmd__walk_leave(&dir_guard__);
        if (out_err)
            *out_err = 2;
        return;
    }
    qsort(entries, (usize)count, sizeof(entries[0]), cmp_dirent_name);
    if (!opts->is_bare_)
    {
        if (!*out_first)
            printf("\n");
        *out_first = false;
        printf(" Directory of %s\n\n", path);
    }
    else if (opts->is_recursive_)
    {
        if (!*out_first)
            printf("\n");
        *out_first = false;
        printf("%s:\n", path);
    }
    int shown_cnt = 0;
    int file_count = 0;
    int dir_count = 0;
    for (int i = 0; i < count; i++)
    {
        if (!opts->is_show_all_ && (strcmp(entries[i].name, "lost+found") == 0 || entries[i].name[0] == '.'))
            continue;
        shown[shown_cnt++] = entries[i];
        if (entries[i].is_dir)
            dir_count++;
        else
            file_count++;
    }
    free(entries);
    if (opts->is_wide_ && !opts->is_long_ && !opts->is_bare_)
        print_wide_entries(shown, shown_cnt, out_files, out_dirs, out_size);
    else
    {
        for (int i = 0; i < shown_cnt; i++)
            print_entry(path, shown[i].name, shown[i].size, shown[i].is_dir != 0, opts, out_files, out_dirs, out_size);
    }
    if (!opts->is_bare_)
        printf("     %d file(s), %d dir(s)\n", file_count, dir_count);
    if (opts->is_recursive_ && !cmd__is_drives_root_dir(path))
    {
        for (int i = 0; i < shown_cnt; i++)
        {
            if (!shown[i].is_dir)
                continue;
            if (strcmp(shown[i].name, ".") == 0 || strcmp(shown[i].name, "..") == 0)
                continue;
            char new_path[512];
            cmd__join_path(new_path, sizeof(new_path), path, shown[i].name);
            list_dir(new_path, opts, out_first, out_files, out_dirs, out_size, out_err);
        }
    }
    free(shown);
    if (opts->is_recursive_)
        cmd__walk_leave(&dir_guard__);
}
static void print_usage(void)
{
    static const char *const usage[] = {"dir [options] [path...]"};
    static const struct cmd_opt_doc opts[] = {
        {"-a, /a, --all", "list all files including hidden entries"},
        {"-l, /l", "use long listing format"},
        {"-n, /n", "show numeric UID and GID in long format"},
        {"-b, /b, -1", "use bare format (one entry per line)"},
        {"-w, /w", "use wide list format"},
        {"-F, /F", "append indicator (/ for dirs, * for executables)"},
        {"-s, /s, -r, -R", "recurse into subdirectories"},
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"dir", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    char cwd_buf[256];
    const char *paths[128];
    int num_paths = 0;
    struct dir_opts opts;
    memset(&opts, 0, sizeof(opts));
    for (int i = 1; i < argc; i++)
    {
        const char *arg = argv[i];
        if (is_help_flag(arg))
        {
            print_usage();
            return 0;
        }
        if (strcmp(arg, "--all") == 0)
        {
            opts.is_show_all_ = true;
            continue;
        }
        if (strcmp(arg, "/s") == 0 || strcmp(arg, "/S") == 0 || strcmp(arg, "/r") == 0 || strcmp(arg, "/R") == 0)
        {
            opts.is_recursive_ = true;
            continue;
        }
        if (strcmp(arg, "/a") == 0 || strcmp(arg, "/A") == 0)
        {
            opts.is_show_all_ = true;
            continue;
        }
        if (strcmp(arg, "/l") == 0 || strcmp(arg, "/L") == 0)
        {
            opts.is_long_ = true;
            continue;
        }
        if (strcmp(arg, "/n") == 0 || strcmp(arg, "/N") == 0)
        {
            opts.is_numeric_ = true;
            opts.is_long_ = true;
            continue;
        }
        if (strcmp(arg, "/b") == 0 || strcmp(arg, "/B") == 0)
        {
            opts.is_bare_ = true;
            continue;
        }
        if (strcmp(arg, "/w") == 0 || strcmp(arg, "/W") == 0)
        {
            opts.is_wide_ = true;
            continue;
        }
        if (strcmp(arg, "/f") == 0 || strcmp(arg, "/F") == 0)
        {
            opts.is_classify_ = true;
            continue;
        }
        if (arg[0] == '-' && arg[1] != '\0' && arg[1] != '-')
        {
            bool is_unknown = false;
            for (int k = 1; arg[k]; k++)
            {
                switch (arg[k])
                {
                case 'a':
                case 'A':
                    opts.is_show_all_ = true;
                    break;
                case 'l':
                case 'L':
                    opts.is_long_ = true;
                    break;
                case 'n':
                    opts.is_numeric_ = true;
                    opts.is_long_ = true;
                    break;
                case 'b':
                case '1':
                    opts.is_bare_ = true;
                    break;
                case 'w':
                    opts.is_wide_ = true;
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
        if (num_paths < 128)
            paths[num_paths++] = arg;
    }
    if (num_paths == 0)
    {
        if (!__triesta_getcwd_win(cwd_buf, sizeof(cwd_buf)))
        {
            cwd_buf[0] = '.';
            cwd_buf[1] = '\0';
        }
        paths[0] = cwd_buf;
        num_paths = 1;
    }
    int total_files = 0;
    int total_dirs = 0;
    u32 total_size = 0;
    bool is_first = true;
    int exit_code = 0;
    for (int p = 0; p < num_paths; p++)
    {
        const char *path = paths[p];
        if (path[0] == '.' && path[1] == '\0' && __triesta_getcwd_win(cwd_buf, sizeof(cwd_buf)))
            path = cwd_buf;
        struct stat st;
        if (stat(path, &st) == 0)
        {
            if (st.is_dir)
                list_dir(path, &opts, &is_first, &total_files, &total_dirs, &total_size, &exit_code);
            else
                print_entry("", path, st.size, false, &opts, &total_files, &total_dirs, &total_size);
        }
        else
        {
            int saved_err = errno;
            struct tin_dirent test_entries[1];
            if (triesta_readdir(path, test_entries, 1) >= 0)
                list_dir(path, &opts, &is_first, &total_files, &total_dirs, &total_size, &exit_code);
            else
            {
                int err = saved_err ? saved_err : errno;
                cmd__err_errno_line("dir", err, "cannot access '%s'", path);
                exit_code = 2;
            }
        }
    }
    if (!opts.is_bare_ && (opts.is_show_all_ || opts.is_recursive_ || num_paths > 1))
    {
        printf("\n     total files listed:\n");
        printf("     %d file(s) %9u byte(s)\n", total_files, total_size);
        printf("     %d dir(s)\n", total_dirs);
    }
    if (!opts.is_bare_ || isatty(1))
        printf("\n");
    if (exit_code != 0 && isatty(2))
        fprintf(stderr, "\n");
    return exit_code;
}

// end