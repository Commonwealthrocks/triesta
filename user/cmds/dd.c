// dd.c
// last updated: 23/12/2026
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
static void print_usage(void)
{
    static const char *const usage[] = {"dd [operand...]"};
    static const struct cmd_opt_doc opts[] = {
        {"if=FILE", "read from FILE instead of stdin"},
        {"of=FILE", "write to FILE instead of stdout"},
        {"bs=BYTES", "read and write up to BYTES bytes at a time"},
        {"ibs=BYTES", "read up to BYTES bytes at a time (default: 512)"},
        {"obs=BYTES", "write BYTES bytes at a time (default: 512)"},
        {"count=N", "copy only N input blocks"},
        {"skip=N", "skip N ibs-sized blocks at start of input"},
        {"seek=N", "skip N obs-sized blocks at start of output"},
        {"conv=CONVS", "comma-separated conversions: notrunc, sync, fsync"},
        {"status=LEVEL", "verbosity level: none or noxfer"},
        {"--help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"dd", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static bool parse_dd_num(const char *s, u64 *out_val)
{
    if (!s || !s[0] || s[0] == '-')
        return false;
    errno = 0;
    char *end = NULL;
    unsigned long long v = strtoull(s, &end, 10);
    if (errno != 0 || !end || end == s)
        return false;
    u64 mul = 1;
    if (*end == '\0')
        mul = 1;
    else if (strcmp(end, "c") == 0)
        mul = 1;
    else if (strcmp(end, "w") == 0)
        mul = 2;
    else if (strcmp(end, "b") == 0)
        mul = 512;
    else if (strcmp(end, "kB") == 0)
        mul = 1000;
    else if (strcmp(end, "K") == 0 || strcmp(end, "KiB") == 0 || strcmp(end, "k") == 0)
        mul = 1024;
    else if (strcmp(end, "MB") == 0)
        mul = 1000ULL * 1000ULL;
    else if (strcmp(end, "M") == 0 || strcmp(end, "MiB") == 0 || strcmp(end, "m") == 0)
        mul = 1024ULL * 1024ULL;
    else if (strcmp(end, "GB") == 0)
        mul = 1000ULL * 1000ULL * 1000ULL;
    else if (strcmp(end, "G") == 0 || strcmp(end, "GiB") == 0 || strcmp(end, "g") == 0)
        mul = 1024ULL * 1024ULL * 1024ULL;
    else
        return false;
    *out_val = (u64)v * mul;
    return true;
}
static bool write_all_fd(int fd, const u8 *buf, usize len)
{
    usize off = 0;
    while (off < len)
    {
        isize w = write(fd, buf + off, len - off);
        if (w < 0)
        {
            if (errno == EINTR)
                continue;
            return false;
        }
        if (w == 0)
            return false;
        off += (usize)w;
    }
    return true;
}
int main(int argc, char **argv)
{
    const char *if_path = NULL;
    const char *of_path = NULL;
    u64 ibs = 512;
    u64 obs = 512;
    bool has_bs = false;
    u64 count = 0;
    bool has_count = false;
    u64 skip = 0;
    u64 seek = 0;
    bool is_notrunc = false;
    bool is_conv_sync = false;
    bool is_conv_fsync = false;
    bool is_status_none = false;
    bool is_status_noxfer = false;
    for (int i = 1; i < argc; i++)
    {
        const char *arg = argv[i];
        if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0)
        {
            print_usage();
            return 0;
        }
        if (strncmp(arg, "if=", 3) == 0)
            if_path = arg + 3;
        else if (strncmp(arg, "of=", 3) == 0)
            of_path = arg + 3;
        else if (strncmp(arg, "bs=", 3) == 0)
        {
            u64 v = 0;
            if (!parse_dd_num(arg + 3, &v) || v == 0 || v > 64ULL * 1024ULL * 1024ULL)
            {
                cmd__err_line("dd", "invalid number: '%s'", arg + 3);
                return 1;
            }
            ibs = v;
            obs = v;
            has_bs = true;
        }
        else if (strncmp(arg, "ibs=", 4) == 0)
        {
            u64 v = 0;
            if (!parse_dd_num(arg + 4, &v) || v == 0 || v > 64ULL * 1024ULL * 1024ULL)
            {
                cmd__err_line("dd", "invalid number: '%s'", arg + 4);
                return 1;
            }
            if (!has_bs)
                ibs = v;
        }
        else if (strncmp(arg, "obs=", 4) == 0)
        {
            u64 v = 0;
            if (!parse_dd_num(arg + 4, &v) || v == 0 || v > 64ULL * 1024ULL * 1024ULL)
            {
                cmd__err_line("dd", "invalid number: '%s'", arg + 4);
                return 1;
            }
            if (!has_bs)
                obs = v;
        }
        else if (strncmp(arg, "count=", 6) == 0)
        {
            if (!parse_dd_num(arg + 6, &count))
            {
                cmd__err_line("dd", "invalid number: '%s'", arg + 6);
                return 1;
            }
            has_count = true;
        }
        else if (strncmp(arg, "skip=", 5) == 0)
        {
            if (!parse_dd_num(arg + 5, &skip))
            {
                cmd__err_line("dd", "invalid number: '%s'", arg + 5);
                return 1;
            }
        }
        else if (strncmp(arg, "seek=", 5) == 0)
        {
            if (!parse_dd_num(arg + 5, &seek))
            {
                cmd__err_line("dd", "invalid number: '%s'", arg + 5);
                return 1;
            }
        }
        else if (strncmp(arg, "conv=", 5) == 0)
        {
            const char *p = arg + 5;
            while (*p)
            {
                const char *comma = strchr(p, ',');
                usize len = comma ? (usize)(comma - p) : strlen(p);
                if (len == 7 && strncmp(p, "notrunc", 7) == 0)
                    is_notrunc = true;
                else if (len == 4 && strncmp(p, "sync", 4) == 0)
                    is_conv_sync = true;
                else if (len == 5 && strncmp(p, "fsync", 5) == 0)
                    is_conv_fsync = true;
                else if (len > 0)
                {
                    cmd__err_line("dd", "invalid conversion: '%.*s'", (int)len, p);
                    return 1;
                }
                p = comma ? (comma + 1) : (p + len);
            }
        }
        else if (strncmp(arg, "status=", 7) == 0)
        {
            if (strcmp(arg + 7, "none") == 0)
                is_status_none = true;
            else if (strcmp(arg + 7, "noxfer") == 0)
                is_status_noxfer = true;
            else
            {
                cmd__err_line("dd", "invalid status level: '%s'", arg + 7);
                return 1;
            }
        }
        else
        {
            cmd__err_line("dd", "unrecognized operand '%s'", arg);
            return 1;
        }
    }
    int ifd = 0;
    if (if_path)
    {
        ifd = open(if_path, O_RDONLY);
        if (ifd < 0)
        {
            cmd__err_errno_line("dd", errno, "%s", if_path);
            return 1;
        }
    }
    int ofd = 1;
    if (of_path)
    {
        int oflags = O_WRONLY | O_CREAT;
        if (!is_notrunc && seek == 0)
            oflags |= O_TRUNC;
        ofd = open(of_path, oflags, 0666);
        if (ofd < 0)
        {
            cmd__err_errno_line("dd", errno, "%s", of_path);
            if (if_path)
                close(ifd);
            return 1;
        }
    }
    u8 *in_buf = (u8 *)malloc((usize)ibs);
    u8 *out_buf = (ibs == obs) ? in_buf : (u8 *)malloc((usize)obs);
    if (!in_buf || !out_buf)
    {
        cmd__err_line("dd", "out of memory");
        if (out_buf && out_buf != in_buf)
            free(out_buf);
        free(in_buf);
        if (if_path)
            close(ifd);
        if (of_path)
            close(ofd);
        return 1;
    }
    if (skip > 0)
    {
        off_t pos = lseek(ifd, (off_t)(skip * ibs), SEEK_CUR);
        if (pos < 0)
        {
            for (u64 s = 0; s < skip; s++)
            {
                isize r = read(ifd, in_buf, (usize)ibs);
                if (r <= 0)
                    break;
            }
        }
    }
    if (seek > 0)
    {
        if (lseek(ofd, (off_t)(seek * obs), SEEK_SET) < 0)
        {
            cmd__err_errno_line("dd", errno, "%s", of_path ? of_path : "stdout");
            if (out_buf != in_buf)
                free(out_buf);
            free(in_buf);
            if (if_path)
                close(ifd);
            if (of_path)
                close(ofd);
            return 1;
        }
    }
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    u64 in_full = 0, in_part = 0, out_full = 0, out_part = 0, total_bytes = 0;
    usize out_fill = 0;
    int rc = 0;
    for (u64 blk = 0; !has_count || blk < count; blk++)
    {
        isize r = read(ifd, in_buf, (usize)ibs);
        if (r < 0)
        {
            if (errno == EINTR)
            {
                blk--;
                continue;
            }
            cmd__err_errno_line("dd", errno, "%s", if_path ? if_path : "stdin");
            rc = 1;
            break;
        }
        if (r == 0)
            break;
        usize got = (usize)r;
        if (got == (usize)ibs)
            in_full++;
        else
        {
            in_part++;
            if (is_conv_sync)
            {
                memset(in_buf + got, 0, (usize)ibs - got);
                got = (usize)ibs;
            }
        }
        if (ibs == obs)
        {
            if (!write_all_fd(ofd, in_buf, got))
            {
                cmd__err_errno_line("dd", errno, "%s", of_path ? of_path : "stdout");
                rc = 1;
                break;
            }
            if (got == (usize)obs)
                out_full++;
            else
                out_part++;
            total_bytes += got;
        }
        else
        {
            usize off = 0;
            while (off < got)
            {
                usize space = (usize)obs - out_fill;
                usize take = (got - off < space) ? (got - off) : space;
                memcpy(out_buf + out_fill, in_buf + off, take);
                out_fill += take;
                off += take;
                if (out_fill == (usize)obs)
                {
                    if (!write_all_fd(ofd, out_buf, out_fill))
                    {
                        cmd__err_errno_line("dd", errno, "%s", of_path ? of_path : "stdout");
                        rc = 1;
                        break;
                    }
                    out_full++;
                    total_bytes += out_fill;
                    out_fill = 0;
                }
            }
            if (rc != 0)
                break;
        }
    }
    if (rc == 0 && out_fill > 0)
    {
        if (!write_all_fd(ofd, out_buf, out_fill))
        {
            cmd__err_errno_line("dd", errno, "%s", of_path ? of_path : "stdout");
            rc = 1;
        }
        else
        {
            out_part++;
            total_bytes += out_fill;
        }
    }
    if (rc == 0 && is_conv_fsync && of_path)
        fsync(ofd);
    struct timespec t1;
    clock_gettime(CLOCK_MONOTONIC, &t1);
    if (!is_status_none)
    {
        fprintf(stderr, "%llu+%llu records in\n", (unsigned long long)in_full, (unsigned long long)in_part);
        fprintf(stderr, "%llu+%llu records out\n", (unsigned long long)out_full, (unsigned long long)out_part);
        if (!is_status_noxfer)
        {
            double dt = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9;
            if (dt < 1e-6)
                dt = 1e-6;
            fprintf(stderr, "%llu bytes copied, %.6f s, %.1f B/s\n",
                    (unsigned long long)total_bytes, dt, (double)total_bytes / dt);
        }
    }
    if (out_buf != in_buf)
        free(out_buf);
    free(in_buf);
    if (if_path)
        close(ifd);
    if (of_path)
        close(ofd);
    return rc;
}

// end