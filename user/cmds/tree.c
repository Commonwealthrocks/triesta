// tree.c
// last updated: 01/12/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#define MAX_DEPTH CMD_MAX_WALK_DEPTH
#define MAX_ENTRIES 1024
struct tree_opts
{
    bool is_show_all_;
    bool is_dirs_only_;
    bool is_show_size_;
    bool is_full_path_;
    int max_level_;
};
static int total_dirs__ = 0;
static int total_files__ = 0;
static u64 total_bytes__ = 0;
static int tree_err__ = 0;
static bool is_last_stack__[MAX_DEPTH];
static bool has_suffix(const char *s, const char *sfx)
{
    int slen = strlen(s);
    int xlen = strlen(sfx);
    return slen >= xlen && strcmp(s + slen - xlen, sfx) == 0;
}
static const char *fetch_tree_color(const char *name, bool is_dir, bool is_tty)
{
    if (!is_tty)
        return "";
    if (is_dir)
        return "\033[1;34m";
    if (has_suffix(name, ".elf") || has_suffix(name, ".exe") || has_suffix(name, ".bin"))
        return "\033[1;32m";
    if (has_suffix(name, ".ini") || has_suffix(name, ".conf"))
        return "\033[1;33m";
    if (has_suffix(name, ".c") || has_suffix(name, ".h") || has_suffix(name, ".asm"))
        return "\033[1;36m";
    return "";
}
static void walk_tree(const char *dir_path, int depth, const struct tree_opts *opts, bool is_tty, struct cmd_dir_guard *guard)
{
    if (depth >= opts->max_level_ || !cmd__walk_enter(guard, dir_path, depth == 0))
        return;
    bool in_drives_dir = cmd__is_drives_root_dir(dir_path);
    int raw_count = 0;
    struct tin_dirent *entries = cmd__alloc_readdir("tree", dir_path, MAX_ENTRIES, &raw_count, &tree_err__);
    if (!entries || raw_count == 0)
    {
        free(entries);
        cmd__walk_leave(guard);
        return;
    }
    int count = 0;
    for (int i = 0; i < raw_count; i++)
    {
        const char *name = entries[i].name;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
            continue;
        if (!opts->is_show_all_ && (name[0] == '.' || strcmp(name, "lost+found") == 0))
            continue;
        if (opts->is_dirs_only_ && !entries[i].is_dir)
            continue;
        if (count != i)
            entries[count] = entries[i];
        count++;
    }
    for (int i = 0; i < count - 1; i++)
    {
        for (int j = 0; j < count - 1 - i; j++)
        {
            if (strcmp(entries[j].name, entries[j + 1].name) > 0)
            {
                struct tin_dirent tmp = entries[j];
                entries[j] = entries[j + 1];
                entries[j + 1] = tmp;
            }
        }
    }
    for (int i = 0; i < count; i++)
    {
        bool is_last = (i == count - 1);
        is_last_stack__[depth] = is_last;
        for (int d = 0; d < depth; d++)
            printf("%s", is_last_stack__[d] ? "    " : "|   ");
        printf("%s", is_last ? "\\-- " : "|-- ");
        if (opts->is_show_size_ && !entries[i].is_dir)
            printf("[%8u] ", entries[i].size);
        char child_path[512];
        cmd__join_path(child_path, sizeof(child_path), dir_path, entries[i].name);
        const char *label = opts->is_full_path_ ? child_path : entries[i].name;
        const char *col = fetch_tree_color(entries[i].name, entries[i].is_dir, is_tty);
        printf("%s%s%s\n", col, label, col[0] ? "\033[0m" : "");
        if (entries[i].is_dir)
        {
            total_dirs__++;
            if (!in_drives_dir)
                walk_tree(child_path, depth + 1, opts, is_tty, guard);
        }
        else
        {
            total_files__++;
            total_bytes__ += entries[i].size;
        }
    }
    free(entries);
    cmd__walk_leave(guard);
}
static void print_usage(void)
{
    static const char *const usage[] = {"tree [path] [-a] [-d] [-f] [-s] [-L level]"};
    static const struct cmd_opt_doc opts[] = {
        {"-a, /a", "list all files including hidden entries"},
        {"-d, /d", "list directories only"},
        {"-f, /f", "print full path prefix for each file"},
        {"-s, /s", "print size in bytes of each file"},
        {"-L, /L <level>", "max display depth of directory tree"},
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"tree", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    struct tree_opts opts = {false, false, false, false, MAX_DEPTH};
    const char *target_path = NULL;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-a") == 0 || strcmp(argv[i], "/a") == 0 || strcmp(argv[i], "/A") == 0)
            opts.is_show_all_ = true;
        else if (strcmp(argv[i], "-d") == 0 || strcmp(argv[i], "/d") == 0 || strcmp(argv[i], "/D") == 0)
            opts.is_dirs_only_ = true;
        else if (strcmp(argv[i], "-s") == 0 || strcmp(argv[i], "/s") == 0 || strcmp(argv[i], "/S") == 0)
            opts.is_show_size_ = true;
        else if (strcmp(argv[i], "-f") == 0 || strcmp(argv[i], "/f") == 0 || strcmp(argv[i], "/F") == 0)
            opts.is_full_path_ = true;
        else if ((strcmp(argv[i], "-L") == 0 || strcmp(argv[i], "/L") == 0 || strcmp(argv[i], "/l") == 0) && i + 1 < argc)
        {
            opts.max_level_ = atoi(argv[++i]);
            if (opts.max_level_ < 1)
                opts.max_level_ = 1;
        }
        else if (is_help_flag(argv[i]))
        {
            print_usage();
            return 0;
        }
        else if (argv[i][0] == '-' && argv[i][1] != '\0' && argv[i][1] != '-')
        {
            for (int k = 1; argv[i][k]; k++)
            {
                if (argv[i][k] == 'a')
                    opts.is_show_all_ = true;
                else if (argv[i][k] == 'd')
                    opts.is_dirs_only_ = true;
                else if (argv[i][k] == 's')
                    opts.is_show_size_ = true;
                else if (argv[i][k] == 'f')
                    opts.is_full_path_ = true;
                else if (argv[i][k] == 'L')
                {
                    const char *v = argv[i][k + 1] ? (argv[i] + k + 1) : ((i + 1 < argc) ? argv[++i] : NULL);
                    if (v)
                    {
                        opts.max_level_ = atoi(v);
                        if (opts.max_level_ < 1)
                            opts.max_level_ = 1;
                    }
                    break;
                }
            }
        }
        else if (argv[i][0] != '-')
            target_path = argv[i];
    }
    char cwd_buf[256];
    if (!target_path)
    {
        if (!__triesta_getcwd_win(cwd_buf, sizeof(cwd_buf)))
            strcpy(cwd_buf, ".");
        target_path = cwd_buf;
    }
    struct stat root_st;
    if (stat(target_path, &root_st) != 0)
    {
        cmd__err_errno("tree", errno, "cannot access '%s'", target_path);
        return 1;
    }
    if (!root_st.is_dir && !S_ISDIR(root_st.st_mode))
    {
        cmd__err_errno("tree", ENOTDIR, "cannot list '%s'", target_path);
        return 1;
    }
    bool is_tty = (isatty(1) != 0);
    struct cmd_dir_guard guard;
    cmd__walk_init(&guard);
    printf("%s%s%s\n", is_tty ? "\033[1;34m" : "", target_path, is_tty ? "\033[0m" : "");
    walk_tree(target_path, 0, &opts, is_tty, &guard);
    if (opts.is_dirs_only_)
        printf("\n%d directories\n\n", total_dirs__);
    else if (opts.is_show_size_)
        printf("\n%d directories, %d files (%u byte(s) total)\n\n", total_dirs__, total_files__, (u32)total_bytes__);
    else
        printf("\n%d directories, %d files\n\n", total_dirs__, total_files__);
    return tree_err__;
}

// end