// cp.c
// last updated: 17/11/2026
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
#define O_CREAT  0x0040
#define O_TRUNC  0x0200
#endif
static int copy_file(const char *src, const char *dst, bool is_verbose)
{
    struct stat st_src;
    bool has_stat = (stat(src, &st_src) == 0);
    u32 dst_mode = has_stat && st_src.mode ? (st_src.mode & 07777U) : 0644U;
    if (geteuid() != 0)
        dst_mode &= 0777U;
    int fd_src = open(src, O_RDONLY);
    if (fd_src < 0)
    {
        printf("\033[31mcp:\033[0m cannot open source file '%s': %s.\n\n", src, strerror(errno));
        return -err_io;
    }
    int fd_dst = open(dst, O_WRONLY | O_CREAT | O_TRUNC, (int)(dst_mode & 0777U));
    if (fd_dst < 0)
    {
        printf("\033[31mcp:\033[0m cannot open or create destination file '%s': %s.\n\n", dst, strerror(errno));
        close(fd_src);
        return -err_io;
    }
    u8 *buf = (u8 *)malloc(4096);
    if (!buf)
    {
        printf("\033[31mcp:\033[0m out of memory.\n\n");
        close(fd_src);
        close(fd_dst);
        return -err_nomem;
    }
    int bytes_read;
    int total_copied = 0;
    while ((bytes_read = read(fd_src, buf, 4096)) > 0)
    {
        int bytes_written = write(fd_dst, buf, bytes_read);
        if (bytes_written < 0)
        {
            printf("\033[31mcp:\033[0m failed to write to destination '%s': %s.\n\n", dst, strerror(errno));
            free(buf);
            close(fd_src);
            close(fd_dst);
            return -err_io;
        }
        total_copied += bytes_written;
    }
    if (has_stat)
        (void)fchmod(fd_dst, dst_mode);
    free(buf);
    close(fd_src);
    close(fd_dst);
    if (is_verbose)
        printf("copied '%s' -> '%s' (%d bytes)\n\n", src, dst, total_copied);
    return total_copied;
}
static int copy_entry(const char *src, const char *dst, bool is_recursive, bool is_verbose)
{
    struct stat st;
    if (stat(src, &st) != 0)
    {
        printf("\033[31mcp:\033[0m cannot stat '%s': %s.\n\n", src, strerror(errno));
        return 1;
    }
    if (!st.is_dir)
        return (copy_file(src, dst, is_verbose) >= 0) ? 0 : 1;
    if (!is_recursive)
    {
        printf("cp: omitting directory '%s' (use -r or /s for recursive copy)\n\n", src);
        return 1;
    }
    if (stat(dst, &st) == 0)
    {
        if (!st.is_dir)
        {
            printf("\033[31mcp:\033[0m cannot overwrite non-directory '%s' with directory '%s'.\n\n", dst, src);
            return 1;
        }
    }
    else
    {
        if (mkdir(dst, 0755) != 0)
        {
            printf("\033[31mcp:\033[0m failed to create directory '%s': %s.\n\n", dst, strerror(errno));
            return 1;
        }
        if (is_verbose)
            printf("created directory '%s'\n\n", dst);
    }
    struct tin_dirent entries[64];
    int count = triesta_readdir(src, entries, 64);
    if (count < 0)
    {
        printf("\033[31mcp:\033[0m failed to read directory '%s': %s.\n\n", src, strerror(errno));
        return 1;
    }
    char src_path[256];
    char dst_path[256];
    int errs = 0;
    for (int i = 0; i < count; i++)
    {
        if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0)
            continue;
        cmd__join_path(src_path, sizeof(src_path), src, entries[i].name);
        cmd__join_path(dst_path, sizeof(dst_path), dst, entries[i].name);
        if (copy_entry(src_path, dst_path, is_recursive, is_verbose) != 0)
            errs++;
    }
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
    const char *targets[128];
    int num_targets = 0;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "-R") == 0 || strcmp(argv[i], "/s") == 0 || strcmp(argv[i], "/S") == 0 || strcmp(argv[i], "/r") == 0 || strcmp(argv[i], "/R") == 0)
            is_recursive = true;
        else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "/v") == 0 || strcmp(argv[i], "/V") == 0)
            is_verbose = true;
        else if (strcmp(argv[i], "-y") == 0 || strcmp(argv[i], "/y") == 0 || strcmp(argv[i], "-f") == 0 || strcmp(argv[i], "/f") == 0)
            is_force = true;
        else if (is_help_flag(argv[i]))
        {
            printf("usage: cp [options] <source...> <destination>\n\n");
            printf("Options:\n");
            printf("  -r, /s, /r      Copy directories recursively\n");
            printf("  -v, /v          Explain what is being done\n");
            printf("  -y, /y, -f, /f  Overwrite existing files without prompting\n");
            printf("  -h, /?, --help  Show this help message\n\n");
            return 0;
        }
        else if (num_targets < 128)
            targets[num_targets++] = argv[i];
    }
    if (num_targets < 2)
    {
        printf("Usage: cp [-r | /s] [-v | /v] [-y | /y] <source...> <destination>\n");
        printf("copy one or more files to another location.\n\n");
        return 1;
    }
    (void)is_force;
    const char *dst = targets[num_targets - 1];
    struct stat st_dst;
    bool is_dst_dir = (stat(dst, &st_dst) == 0 && st_dst.is_dir);
    if (num_targets > 2 && !is_dst_dir)
    {
        printf("\033[31mcp:\033[0m target '%s' is not a directory.\n\n", dst);
        return 1;
    }
    int errs = 0;
    for (int s = 0; s < num_targets - 1; s++)
    {
        const char *src = targets[s];
        char final_dst[256];
        if (is_dst_dir)
            cmd__join_path(final_dst, sizeof(final_dst), dst, fetch_basename(src));
        else
            snprintf(final_dst, sizeof(final_dst), "%s", dst);
        if (copy_entry(src, final_dst, is_recursive, is_verbose) != 0)
            errs++;
    }
    if (errs == 0)
    {
        printf("\033[32mcp:\033[0m copy complete\n\n");
        return 0;
    }
    return 1;
}

// end