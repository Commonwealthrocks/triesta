// cp.c
// last updated: 27/12/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#ifndef O_RDONLY
#define O_RDONLY 0x0000
#define O_WRONLY 0x0001
#define O_CREAT 0x0040
#define O_TRUNC 0x0200
#endif
static int copy_file(const char *src, const char *dst, bool is_verbose, bool is_preserve)
{
    struct stat st_src;
    bool has_stat = (stat(src, &st_src) == 0);
    struct stat st_dst;
    if (has_stat && stat(dst, &st_dst) == 0 && st_src.st_ino != 0 &&
        st_src.st_dev == st_dst.st_dev && st_src.st_ino == st_dst.st_ino)
    {
        cmd__err_line("cp", "'%s' and '%s' are the same file", src, dst);
        return -err_inval;
    }
    u32 dst_mode = has_stat && st_src.mode ? (st_src.mode & 07777U) : 0644U;
    if (!is_preserve || geteuid() != 0)
        dst_mode &= 0777U;
    int fd_src = open(src, O_RDONLY);
    if (fd_src < 0)
    {
        cmd__err_errno_line("cp", errno, "cannot open source file '%s'", src);
        return -err_io;
    }
    int fd_dst = open(dst, O_WRONLY | O_CREAT | O_TRUNC, (int)(dst_mode & 0777U));
    if (fd_dst < 0)
    {
        cmd__err_errno_line("cp", errno, "cannot open or create destination file '%s'", dst);
        close(fd_src);
        return -err_io;
    }
    u8 *buf = (u8 *)malloc(4096);
    if (!buf)
    {
        cmd__err_line("cp", "out of memory");
        close(fd_src);
        close(fd_dst);
        return -err_nomem;
    }
    int bytes_read;
    int total_copied = 0;
    while ((bytes_read = read(fd_src, buf, 4096)) > 0)
    {
        int off = 0;
        while (off < bytes_read)
        {
            int bytes_written = write(fd_dst, buf + off, (usize)(bytes_read - off));
            if (bytes_written <= 0)
            {
                cmd__err_errno_line("cp", errno, "failed to write to destination '%s'", dst);
                free(buf);
                close(fd_src);
                close(fd_dst);
                return -err_io;
            }
            off += bytes_written;
            total_copied += bytes_written;
        }
    }
    if (bytes_read < 0)
    {
        cmd__err_errno_line("cp", errno, "failed to read from source '%s'", src);
        free(buf);
        close(fd_src);
        close(fd_dst);
        return -err_io;
    }
    if (has_stat)
        (void)fchmod(fd_dst, dst_mode);
    free(buf);
    close(fd_src);
    close(fd_dst);
    if (is_verbose)
        cmd__info_line("cp", "copied '%s' -> '%s' (%d bytes)", src, dst, total_copied);
    return total_copied;
}
static struct cmd_dir_guard cp_guard__;
static u32 cp_dst_root_dev__ = 0;
static u32 cp_dst_root_ino__ = 0;
static int copy_symlink(const char *src, const char *dst, bool is_verbose)
{
    char target[PATH_MAX];
    ssize_t len = readlink(src, target, sizeof(target) - 1);
    if (len < 0)
    {
        cmd__err_errno_line("cp", errno, "cannot read symlink '%s'", src);
        return 1;
    }
    target[len] = '\0';
    (void)unlink(dst);
    if (symlink(target, dst) != 0)
    {
        cmd__err_errno_line("cp", errno, "cannot create symlink '%s'", dst);
        return 1;
    }
    if (is_verbose)
        cmd__info_line("cp", "copied symlink '%s' -> '%s'", src, dst);
    return 0;
}
static int copy_entry(const char *src, const char *dst, bool is_recursive, bool is_verbose, bool is_preserve, bool is_no_deref)
{
    struct stat st;
    int sres = (is_no_deref || cp_guard__.depth_ > 0) ? lstat(src, &st) : stat(src, &st);
    if (sres != 0)
    {
        cmd__err_errno_line("cp", errno, "cannot stat '%s'", src);
        return 1;
    }
    if (S_ISLNK(st.mode))
    {
        if (is_no_deref)
            return copy_symlink(src, dst, is_verbose);
        if (cp_guard__.depth_ > 0)
            return 0;
    }
    if (!st.is_dir)
        return (copy_file(src, dst, is_verbose, is_preserve) >= 0) ? 0 : 1;
    if (!is_recursive)
    {
        cmd__err_line("cp", "omitting directory '%s' (use -r or /s for recursive copy)", src);
        return 1;
    }
    if (cp_guard__.depth_ > 0 && cp_dst_root_ino__ != 0 &&
        st.st_dev == cp_dst_root_dev__ && st.st_ino == cp_dst_root_ino__)
    {
        cmd__err_line("cp", "cannot copy directory '%s' into itself '%s'", src, dst);
        return 1;
    }
    if (!cmd__walk_enter(&cp_guard__, src, cp_guard__.depth_ == 0))
        return 0;
    if (stat(dst, &st) == 0)
    {
        if (!st.is_dir)
        {
            cmd__err_line("cp", "cannot overwrite non-directory '%s' with directory '%s'", dst, src);
            cmd__walk_leave(&cp_guard__);
            return 1;
        }
        if (cp_guard__.depth_ == 1)
        {
            cp_dst_root_dev__ = st.st_dev;
            cp_dst_root_ino__ = st.st_ino;
        }
        if (st.st_dev != 0 && st.st_ino != 0)
        {
            for (int i = 0; i < cp_guard__.depth_; i++)
            {
                if (cp_guard__.dev_[i] == st.st_dev && cp_guard__.ino_[i] == st.st_ino)
                {
                    cmd__err_line("cp", "cannot copy directory '%s' into itself '%s'", src, dst);
                    cmd__walk_leave(&cp_guard__);
                    return 1;
                }
            }
        }
    }
    else
    {
        if (mkdir(dst, 0755) != 0)
        {
            cmd__err_errno_line("cp", errno, "failed to create directory '%s'", dst);
            cmd__walk_leave(&cp_guard__);
            return 1;
        }
        if (cp_guard__.depth_ == 1 && stat(dst, &st) == 0)
        {
            cp_dst_root_dev__ = st.st_dev;
            cp_dst_root_ino__ = st.st_ino;
        }
        if (is_verbose)
            cmd__info_line("cp", "created directory '%s'", dst);
    }
    if (cmd__is_drives_root_dir(src))
    {
        cmd__walk_leave(&cp_guard__);
        return 0;
    }
    int count = 0;
    struct tin_dirent *entries = cmd__alloc_readdir("cp", src, 256, &count, NULL);
    if (!entries)
    {
        cmd__walk_leave(&cp_guard__);
        return 1;
    }
    char src_path[PATH_MAX];
    char dst_path[PATH_MAX];
    int errs = 0;
    for (int i = 0; i < count; i++)
    {
        if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0)
            continue;
        cmd__join_path(src_path, sizeof(src_path), src, entries[i].name);
        cmd__join_path(dst_path, sizeof(dst_path), dst, entries[i].name);
        if (copy_entry(src_path, dst_path, is_recursive, is_verbose, is_preserve, is_no_deref) != 0)
            errs++;
    }
    free(entries);
    cmd__walk_leave(&cp_guard__);
    return errs > 0 ? 1 : 0;
}
static const char *fetch_basename(const char *path)
{
    const char *base = path;
    for (int i = 0; path[i]; i++)
    {
        if (is_path_sep(path[i]))
            base = &path[i + 1];
    }
    return base;
}
int main(int argc, char **argv)
{
    bool is_recursive = false;
    bool is_verbose = false;
    bool is_force = false;
    bool is_preserve = false;
    bool is_no_deref = false;
    bool end_opts = false;
    const char **targets = (const char **)malloc(sizeof(char *) * (usize)(argc > 1 ? argc : 1));
    if (!targets)
    {
        cmd__err_errno("cp", ENOMEM, "out of memory");
        return 1;
    }
    int num_targets = 0;
    for (int i = 1; i < argc; i++)
    {
        const char *a = argv[i];
        if (!end_opts && strcmp(a, "--") == 0)
        {
            end_opts = true;
            continue;
        }
        if (!end_opts)
        {
            if (is_help_flag(a))
            {
                static const char *const usage[] = {"cp [options] <source...> <destination>"};
                static const struct cmd_opt_doc opts[] = {
                    {"-r, -R, --recursive", "copy directories recursively"},
                    {"-v, --verbose", "explain what is being done"},
                    {"-y, -f, --force", "overwrite existing files without prompting"},
                    {"-h, --help", "display this help and exit"}};
                static const struct cmd_help_spec spec = {"cp", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
                cmd__print_help(&spec);
                return 0;
            }
            if (strcmp(a, "--recursive") == 0)
            {
                is_recursive = true;
                continue;
            }
            if (strcmp(a, "--verbose") == 0)
            {
                is_verbose = true;
                continue;
            }
            if (strcmp(a, "--force") == 0)
            {
                is_force = true;
                continue;
            }
            if (a[0] == '-' && a[1] != '\0' && a[1] != '-')
            {
                bool r = is_recursive, v = is_verbose, f = is_force, p = is_preserve, nd = is_no_deref, ok = true;
                for (int j = 1; a[j]; j++)
                {
                    if (a[j] == 'r' || a[j] == 'R')
                        r = true;
                    else if (a[j] == 'a')
                    {
                        r = true;
                        p = true;
                        nd = true;
                    }
                    else if (a[j] == 'p')
                        p = true;
                    else if (a[j] == 'P' || a[j] == 'd')
                        nd = true;
                    else if (a[j] == 'v')
                        v = true;
                    else if (a[j] == 'y' || a[j] == 'f')
                        f = true;
                    else
                    {
                        ok = false;
                        break;
                    }
                }
                if (ok)
                {
                    is_recursive = r;
                    is_verbose = v;
                    is_force = f;
                    is_preserve = p;
                    is_no_deref = nd;
                    continue;
                }
            }
        }
        targets[num_targets++] = a;
    }
    if (num_targets < 2)
    {
        free(targets);
        cmd__usage_err("cp", "missing file operand");
        return 1;
    }
    (void)is_force;
    const char *dst = targets[num_targets - 1];
    struct stat st_dst;
    bool is_dst_dir = (stat(dst, &st_dst) == 0 && st_dst.is_dir);
    if (num_targets > 2 && !is_dst_dir)
    {
        cmd__err("cp", "target '%s' is not a directory", dst);
        free(targets);
        return 1;
    }
    int errs = 0;
    for (int s = 0; s < num_targets - 1; s++)
    {
        const char *src = targets[s];
        char final_dst[PATH_MAX];
        if (is_dst_dir)
            cmd__join_path(final_dst, sizeof(final_dst), dst, fetch_basename(src));
        else
            snprintf(final_dst, sizeof(final_dst), "%s", dst);
        if (copy_entry(src, final_dst, is_recursive, is_verbose, is_preserve, is_no_deref) != 0)
            errs++;
    }
    free(targets);
    if (errs == 0)
        return 0;
    return 1;
}

// end