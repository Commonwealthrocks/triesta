// mv.c
// last updated: 06/12/2026
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static const char *fetch_basename(const char *path)
{
    const char *base = path;
    for (int i = 0; path[i]; i++)
    {
        if (is_path_sep(path[i]) && path[i + 1] != '\0')
            base = &path[i + 1];
    }
    return base;
}
static bool is_subpath_of(const char *parent, const char *child)
{
    char rp[512], rc[512];
    if (!realpath(parent, rp))
        return false;
    char cbuf[512];
    snprintf(cbuf, sizeof(cbuf), "%s", child);
    usize clen = strlen(cbuf);
    while (clen > 1 && is_path_sep(cbuf[clen - 1]))
        cbuf[--clen] = '\0';
    char *slash = strrchr(cbuf, '/');
    char *bslash = strrchr(cbuf, '\\');
    char *sep = (bslash && (!slash || bslash > slash)) ? bslash : slash;
    if (sep && sep != cbuf)
        *sep = '\0';
    else if (sep == cbuf)
        cbuf[1] = '\0';
    else
        snprintf(cbuf, sizeof(cbuf), ".");
    if (!realpath(cbuf, rc))
        return false;
    usize plen = strlen(rp);
    if (strncmp(rc, rp, plen) == 0 && (rc[plen] == '\0' || rc[plen] == '/'))
        return true;
    return false;
}
static int copy_reg_file(const char *src, const char *dst, u32 mode)
{
    int sfd = open(src, O_RDONLY);
    if (sfd < 0)
        return -1;
    unlink(dst);
    int dfd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, (int)(mode & 0777U));
    if (dfd < 0)
    {
        int se = errno;
        close(sfd);
        errno = se;
        return -1;
    }
    u8 *buf = (u8 *)malloc(65536);
    if (!buf)
    {
        close(sfd);
        close(dfd);
        unlink(dst);
        errno = ENOMEM;
        return -1;
    }
    int rc = 0;
    for (;;)
    {
        isize r = read(sfd, buf, 65536);
        if (r < 0)
        {
            rc = -1;
            break;
        }
        if (r == 0)
            break;
        isize off = 0;
        while (off < r)
        {
            isize w = write(dfd, buf + off, (usize)(r - off));
            if (w <= 0)
            {
                rc = -1;
                break;
            }
            off += w;
        }
        if (rc < 0)
            break;
    }
    int se = errno;
    free(buf);
    close(sfd);
    close(dfd);
    if (rc < 0)
    {
        unlink(dst);
        errno = se;
        return -1;
    }
    chmod(dst, mode & 07777U);
    return 0;
}
static int move_cross_fs(const char *src, const char *dst, int depth)
{
    if (depth > 48)
    {
        errno = ELOOP;
        return -1;
    }
    struct stat st;
    if (lstat(src, &st) != 0)
        return -1;
    if (S_ISLNK(st.st_mode))
    {
        char target[512];
        isize rl = readlink(src, target, sizeof(target) - 1);
        if (rl < 0)
            return -1;
        target[rl] = '\0';
        unlink(dst);
        if (symlink(target, dst) != 0)
            return -1;
        return unlink(src);
    }
    if (st.is_dir || S_ISDIR(st.st_mode))
    {
        if (is_subpath_of(src, dst))
        {
            errno = EINVAL;
            return -1;
        }
        u32 dmode = (st.st_mode & 0777U) ? (st.st_mode & 0777U) : 0755U;
        if (mkdir(dst, dmode) != 0 && errno != EEXIST)
            return -1;
        int cnt = 0;
        struct tin_dirent *ents = cmd__alloc_readdir("mv", src, 1024, &cnt, NULL);
        if (!ents)
            return -1;
        int rc = 0;
        for (int i = 0; i < cnt; i++)
        {
            if (strcmp(ents[i].name, ".") == 0 || strcmp(ents[i].name, "..") == 0)
                continue;
            char ssub[512], dsub[512];
            cmd__join_path(ssub, sizeof(ssub), src, ents[i].name);
            cmd__join_path(dsub, sizeof(dsub), dst, ents[i].name);
            if (move_cross_fs(ssub, dsub, depth + 1) != 0)
            {
                rc = -1;
                break;
            }
        }
        free(ents);
        if (rc != 0)
            return -1;
        chmod(dst, dmode);
        return rmdir(src);
    }
    if (copy_reg_file(src, dst, st.st_mode ? st.st_mode : 0644U) != 0)
        return -1;
    return unlink(src);
}
int main(int argc, char **argv)
{
    bool is_force = false;
    bool is_verbose = false;
    bool end_opts = false;
    const char *targets[128];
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
                static const char *const usage[] = {"mv [options] <source...> <destination>"};
                static const struct cmd_opt_doc opts[] = {
                    {"-f, -y, --force, /f, /y", "force overwrite destination files"},
                    {"-v, --verbose, /v, /V", "explain what is being done"},
                    {"-h, --help, /?, /h", "display this help and exit"}};
                static const struct cmd_help_spec spec = {"mv", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
                cmd__print_help(&spec);
                return 0;
            }
            if (strcmp(a, "--force") == 0 || cmd__match_slash_ci(a, "f") || cmd__match_slash_ci(a, "y"))
            {
                is_force = true;
                continue;
            }
            if (strcmp(a, "--verbose") == 0 || cmd__match_slash_ci(a, "v"))
            {
                is_verbose = true;
                continue;
            }
            if (a[0] == '-' && a[1] != '\0' && a[1] != '-')
            {
                bool f = is_force, v = is_verbose, ok = true;
                for (int j = 1; a[j]; j++)
                {
                    if (a[j] == 'f' || a[j] == 'y')
                        f = true;
                    else if (a[j] == 'v')
                        v = true;
                    else
                    {
                        ok = false;
                        break;
                    }
                }
                if (ok)
                {
                    is_force = f;
                    is_verbose = v;
                    continue;
                }
            }
        }
        if (num_targets < 128)
            targets[num_targets++] = a;
    }
    if (num_targets < 2)
    {
        cmd__usage_err("mv", "missing file operand");
        return 1;
    }
    (void)is_force;
    const char *dst = targets[num_targets - 1];
    struct stat st_dst;
    bool is_dst_dir = (stat(dst, &st_dst) == 0 && st_dst.is_dir);
    if (num_targets > 2 && !is_dst_dir)
    {
        cmd__err("mv", "target '%s' is not a directory", dst);
        return 1;
    }
    int errs = 0;
    bool printed_info = false;
    for (int s = 0; s < num_targets - 1; s++)
    {
        const char *src = targets[s];
        char final_dst[512];
        if (is_dst_dir)
            cmd__join_path(final_dst, sizeof(final_dst), dst, fetch_basename(src));
        else
            snprintf(final_dst, sizeof(final_dst), "%s", dst);
        int rc = rename(src, final_dst);
        if (rc != 0 && errno == EXDEV)
            rc = move_cross_fs(src, final_dst, 0);
        if (rc != 0)
        {
            cmd__err_errno_line("mv", errno, "cannot move '%s' to '%s'", src, final_dst);
            errs++;
        }
        else if (is_verbose)
        {
            cmd__info_line("mv", "moved '%s' -> '%s'", src, final_dst);
            printed_info = true;
        }
    }
    if (printed_info)
        printf("\n");
    if (errs > 0)
        fprintf(stderr, "\n");
    return errs > 0 ? 1 : 0;
}

// end