// hexdump.c
// last updated: 23/12/2026
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
#include <errno.h>
#include <stdlib.h>
static void print_usage(void)
{
    static const char *const usage[] = {"hexdump [options] [file...]"};
    static const struct cmd_opt_doc opts[] = {
        {"-C", "canonical hex+ASCII display (default)"},
        {"-v", "display all input data (do not collapse duplicate lines)"},
        {"-n LENGTH", "interpret only LENGTH bytes of input"},
        {"-s OFFSET", "skip OFFSET bytes from the beginning of the input"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"hexdump", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static bool parse_byte_count(const char *s, u64 *out_val)
{
    if (!s || !s[0] || s[0] == '-')
        return false;
    errno = 0;
    char *end = NULL;
    unsigned long long v = strtoull(s, &end, 0);
    if (errno != 0 || !end || end == s)
        return false;
    u64 mul = 1;
    if (*end == 'b' && end[1] == '\0')
        mul = 512;
    else if ((*end == 'k' || *end == 'K') && end[1] == '\0')
        mul = 1024;
    else if ((*end == 'm' || *end == 'M') && end[1] == '\0')
        mul = 1024ULL * 1024ULL;
    else if ((*end == 'g' || *end == 'G') && end[1] == '\0')
        mul = 1024ULL * 1024ULL * 1024ULL;
    else if (*end != '\0')
        return false;
    *out_val = (u64)v * mul;
    return true;
}
static void print_canonical_line(u64 off, const u8 *buf, usize n)
{
    printf("%08llx  ", (unsigned long long)off);
    for (usize i = 0; i < 16; i++)
    {
        if (i < n)
            printf("%02x ", buf[i]);
        else
            fputs("   ", stdout);
        if (i == 7)
            putchar(' ');
    }
    fputs(" |", stdout);
    for (usize i = 0; i < n; i++)
    {
        u8 c = buf[i];
        putchar((c >= 0x20 && c <= 0x7E) ? (int)c : '.');
    }
    fputs("|\n", stdout);
}
struct hd_state
{
    u64 offset_;
    u64 skip_rem_;
    u64 limit_rem_;
    bool has_limit_;
    bool is_verbose_;
    bool has_prev_;
    bool is_squeezed_;
    u8 prev_[16];
    u8 cur_[16];
    usize cur_len_;
    u64 cur_off_;
};
static void hd_flush_line(struct hd_state *st)
{
    if (st->cur_len_ == 0)
        return;
    if (!st->is_verbose_ && st->cur_len_ == 16 && st->has_prev_ && memcmp(st->cur_, st->prev_, 16) == 0)
    {
        if (!st->is_squeezed_)
        {
            puts("*");
            st->is_squeezed_ = true;
        }
    }
    else
    {
        print_canonical_line(st->cur_off_, st->cur_, st->cur_len_);
        if (st->cur_len_ == 16)
        {
            memcpy(st->prev_, st->cur_, 16);
            st->has_prev_ = true;
        }
        st->is_squeezed_ = false;
    }
    st->cur_len_ = 0;
}
static void hd_feed_stream(struct hd_state *st, FILE *f)
{
    u8 chunk[4096];
    while (!st->has_limit_ || st->limit_rem_ > 0)
    {
        usize n = fread(chunk, 1, sizeof(chunk), f);
        if (n == 0)
            break;
        usize i = 0;
        if (st->skip_rem_ > 0)
        {
            u64 take = (st->skip_rem_ < (u64)n) ? st->skip_rem_ : (u64)n;
            st->skip_rem_ -= take;
            st->offset_ += take;
            i = (usize)take;
        }
        for (; i < n; i++)
        {
            if (st->has_limit_ && st->limit_rem_ == 0)
                break;
            if (st->cur_len_ == 0)
                st->cur_off_ = st->offset_;
            st->cur_[st->cur_len_++] = chunk[i];
            st->offset_++;
            if (st->has_limit_)
                st->limit_rem_--;
            if (st->cur_len_ == 16)
                hd_flush_line(st);
        }
    }
}
int main(int argc, char **argv)
{
    struct hd_state st;
    memset(&st, 0, sizeof(st));
    int arg_start = argc;
    for (int i = 1; i < argc; i++)
    {
        const char *arg = argv[i];
        if (strcmp(arg, "--") == 0)
        {
            arg_start = i + 1;
            break;
        }
        if (is_help_flag(arg))
        {
            print_usage();
            return 0;
        }
        if (strcmp(arg, "-C") == 0 || strcmp(arg, "--canonical") == 0)
            continue;
        if (strcmp(arg, "-v") == 0 || strcmp(arg, "--no-squeezing") == 0)
        {
            st.is_verbose_ = true;
            continue;
        }
        if (strcmp(arg, "-n") == 0)
        {
            if (i + 1 >= argc || !parse_byte_count(argv[++i], &st.limit_rem_))
            {
                cmd__err_line("hexdump", "invalid length");
                return 1;
            }
            st.has_limit_ = true;
            continue;
        }
        if (strncmp(arg, "-n", 2) == 0 && arg[2] != '\0')
        {
            if (!parse_byte_count(arg + 2, &st.limit_rem_))
            {
                cmd__err_line("hexdump", "invalid length: '%s'", arg + 2);
                return 1;
            }
            st.has_limit_ = true;
            continue;
        }
        if (strcmp(arg, "-s") == 0)
        {
            if (i + 1 >= argc || !parse_byte_count(argv[++i], &st.skip_rem_))
            {
                cmd__err_line("hexdump", "invalid offset");
                return 1;
            }
            continue;
        }
        if (strncmp(arg, "-s", 2) == 0 && arg[2] != '\0')
        {
            if (!parse_byte_count(arg + 2, &st.skip_rem_))
            {
                cmd__err_line("hexdump", "invalid offset: '%s'", arg + 2);
                return 1;
            }
            continue;
        }
        if (arg[0] == '-' && arg[1] != '\0')
        {
            cmd__err_line("hexdump", "invalid option -- '%s'", arg);
            return 1;
        }
        arg_start = i;
        break;
    }
    u64 start_off = st.skip_rem_;
    int rc = 0;
    if (arg_start >= argc)
    {
        hd_feed_stream(&st, stdin);
    }
    else
    {
        for (int i = arg_start; i < argc; i++)
        {
            if (strcmp(argv[i], "-") == 0)
            {
                hd_feed_stream(&st, stdin);
                continue;
            }
            FILE *f = fopen(argv[i], "rb");
            if (!f)
            {
                cmd__err_errno_line("hexdump", errno, "%s", argv[i]);
                rc = 1;
                continue;
            }
            hd_feed_stream(&st, f);
            fclose(f);
        }
    }
    hd_flush_line(&st);
    if (st.offset_ > start_off)
        printf("%08llx\n", (unsigned long long)st.offset_);
    return rc;
}

// end