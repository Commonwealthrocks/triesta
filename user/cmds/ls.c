// ls.c
// last updated: 20/11/2026
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
struct ls_opts
{
    bool is_recursive_;
    bool is_show_all_;
    bool is_long_;
    bool is_numeric_;
    bool is_one_per_line_;
    bool is_classify_;
};
static const char *fetch_classify_suffix(bool is_dir, u32 mode, bool is_classify)
{
    if (!is_classify)
        return "";
    if (S_ISLNK(mode))
        return "@";
    if (is_dir)
        return "/";
    if (mode & 0111)
        return "*";
    return "";
}
static void print_entry(const char *dir_path, const char *name, u32 size, bool is_dir, const struct ls_opts *opts, int *out_files, int *out_dirs, u32 *out_size)
{
    bool has_space = (strchr(name, ' ') != NULL);
    if (opts->is_one_per_line_ && !opts->is_long_)
    {
        u32 mode = is_dir ? 0755 : 0644;
        if (opts->is_classify_ && !is_dir && dir_path[0] != '\0')
        {
            char full_path[256];
            struct stat st;
            cmd__join_path(full_path, sizeof(full_path), dir_path, name);
            if (lstat(full_path, &st) == 0 && st.mode)
                mode = st.mode;
        }
        else if (opts->is_classify_ && !is_dir)
        {
            struct stat st;
            if (lstat(name, &st) == 0 && st.mode)
                mode = st.mode;
        }
        const char *suf = fetch_classify_suffix(is_dir, mode, opts->is_classify_);
        if (is_dir)
        {
            printf("\033[34m%s\033[0m%s\n", name, suf);
            if (out_dirs)
                (*out_dirs)++;
        }
        else
        {
            printf("%s%s\n", name, suf);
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
        u32 mode = is_dir ? 0755 : 0644;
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
        const char *suf = fetch_classify_suffix(entry_is_dir, mode, opts->is_classify_);
        if (S_ISLNK(mode))
        {
            char target[256];
            ssize_t tlen = readlink(full_path, target, sizeof(target) - 1);
            if (tlen < 0)
                tlen = 0;
            target[tlen] = '\0';
            printf("%s %s %2d %-8s %-8s %8u %s%s -> %s\n", mode_str, flags_str, 1, owner_str, group_str, size, name, suf, target);
            if (out_files)
                (*out_files)++;
            if (out_size)
                (*out_size) += size;
        }
        else if (entry_is_dir)
        {
            printf("%s %s %2d %-8s %-8s %8u \033[34m%s\033[0m%s\n", mode_str, flags_str, 2, owner_str, group_str, size, name, suf);
            if (out_dirs)
                (*out_dirs)++;
        }
        else
        {
            printf("%s %s %2d %-8s %-8s %8u %s%s\n", mode_str, flags_str, 1, owner_str, group_str, size, name, suf);
            if (out_files)
                (*out_files)++;
            if (out_size)
                (*out_size) += size;
        }
        return;
    }
    const char *suf = "";
    if (opts->is_classify_)
    {
        u32 mode = is_dir ? 0755 : 0644;
        if (!is_dir)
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
        suf = fetch_classify_suffix(is_dir, mode, true);
    }
    if (is_dir)
    {
        printf(has_space ? "\033[34m<DIR>\033[0m          \"%s\"%s\n" : "\033[34m<DIR>\033[0m          %s%s\n", name, suf);
        if (out_dirs)
            (*out_dirs)++;
    }
    else
    {
        printf(has_space ? "     %9u \"%s\"%s\n" : "     %9u %s%s\n", size, name, suf);
        if (out_files)
            (*out_files)++;
        if (out_size)
            (*out_size) += size;
    }
}
static void list_dir(const char *path, const struct ls_opts *opts, bool *out_first, int *out_files, int *out_dirs, u32 *out_size)
{
    struct tin_dirent entries[128];
    int count = triesta_readdir(path, entries, 128);
    if (count < 0)
    {
        printf("\033[31mls:\033[0m cannot access '%s': %s\n\n", path, strerror(errno));
        return;
    }
    if (!opts->is_one_per_line_)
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
    int file_count = 0;
    int dir_count = 0;
    for (int i = 0; i < count; i++)
    {
        if (!opts->is_show_all_ && (strcmp(entries[i].name, "lost+found") == 0 || entries[i].name[0] == '.'))
            continue;
        print_entry(path, entries[i].name, entries[i].size, entries[i].is_dir != 0, opts, out_files, out_dirs, out_size);
        if (entries[i].is_dir)
            dir_count++;
        else
            file_count++;
    }
    if (!opts->is_one_per_line_)
        printf("     %d file(s), %d dir(s)\n", file_count, dir_count);
    if (opts->is_recursive_)
    {
        for (int i = 0; i < count; i++)
        {
            if (!entries[i].is_dir)
                continue;
            if (!opts->is_show_all_ && (strcmp(entries[i].name, "lost+found") == 0 || entries[i].name[0] == '.'))
                continue;
            if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0)
                continue;
            char new_path[256];
            cmd__join_path(new_path, sizeof(new_path), path, entries[i].name);
            list_dir(new_path, opts, out_first, out_files, out_dirs, out_size);
        }
    }
}
static void print_usage(void)
{
    printf("usage: ls [options] [path...]\n\n");
    printf("Options:\n");
    printf("  -a, /a, --all   List all files including hidden entries\n");
    printf("  -l, /l          Use long listing format (mode, flags, owner, group, size)\n");
    printf("  -n, /n          Show numeric UID and GID in long format\n");
    printf("  -1              List one entry per line\n");
    printf("  -F, /F          Append indicator (/ for dirs, * for executables)\n");
    printf("  -s, /s, -r, -R  Recurse into subdirectories\n");
    printf("  -h, /?, --help  Show this help message\n\n");
}
int main(int argc, char **argv)
{
    char cwd_buf[256];
    const char *paths[128];
    int num_paths = 0;
    struct ls_opts opts;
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
        if (num_paths < 128)
            paths[num_paths++] = arg;
    }
    if (num_paths == 0)
    {
        if (!getcwd(cwd_buf, sizeof(cwd_buf)))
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
        if (path[0] == '.' && path[1] == '\0' && getcwd(cwd_buf, sizeof(cwd_buf)))
            path = cwd_buf;
        struct stat st;
        if (stat(path, &st) == 0)
        {
            if (st.is_dir)
                list_dir(path, &opts, &is_first, &total_files, &total_dirs, &total_size);
            else
                print_entry("", path, st.size, false, &opts, &total_files, &total_dirs, &total_size);
        }
        else
        {
            int saved_err = errno;
            struct tin_dirent test_entries[1];
            if (triesta_readdir(path, test_entries, 1) >= 0)
                list_dir(path, &opts, &is_first, &total_files, &total_dirs, &total_size);
            else
            {
                int err = saved_err ? saved_err : errno;
                printf("\033[31mls:\033[0m cannot access '%s': %s\n\n", path, strerror(err));
                exit_code = 2;
            }
        }
    }
    if (!opts.is_one_per_line_ && (opts.is_show_all_ || opts.is_recursive_ || num_paths > 1))
    {
        printf("\n     total files listed:\n");
        printf("     %d file(s) %9u byte(s)\n", total_files, total_size);
        printf("     %d dir(s)\n\n", total_dirs);
    }
    return exit_code;
}

// end