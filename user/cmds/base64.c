// base64.c
// last updated: 23/12/2026
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
#include <errno.h>
#include <stdlib.h>
static void print_usage(void)
{
    static const char *const usage[] = {"base64 [options] [file]"};
    static const struct cmd_opt_doc opts[] = {
        {"-d, --decode", "decode base64 data"},
        {"-i, --ignore-garbage", "when decoding, ignore non-alphabet characters"},
        {"-w, --wrap=COLS", "wrap encoded lines after COLS characters (default 76, 0 disables)"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"base64", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static int b64_dec_val(int c)
{
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= 'a' && c <= 'z')
        return 26 + (c - 'a');
    if (c >= '0' && c <= '9')
        return 52 + (c - '0');
    if (c == '+')
        return 62;
    if (c == '/')
        return 63;
    return -1;
}
static int b64_encode_stream(FILE *in, int wrap)
{
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    u8 buf[3072];
    int col = 0;
    for (;;)
    {
        usize n = fread(buf, 1, sizeof(buf), in);
        for (usize i = 0; i < n; i += 3)
        {
            u32 b0 = buf[i];
            u32 b1 = (i + 1 < n) ? buf[i + 1] : 0;
            u32 b2 = (i + 2 < n) ? buf[i + 2] : 0;
            u32 trip = (b0 << 16) | (b1 << 8) | b2;
            char out[4];
            out[0] = tbl[(trip >> 18) & 0x3F];
            out[1] = tbl[(trip >> 12) & 0x3F];
            out[2] = (i + 1 < n) ? tbl[(trip >> 6) & 0x3F] : '=';
            out[3] = (i + 2 < n) ? tbl[trip & 0x3F] : '=';
            for (int k = 0; k < 4; k++)
            {
                if (putchar((u8)out[k]) == EOF)
                    return 1;
                col++;
                if (wrap > 0 && col >= wrap)
                {
                    if (putchar('\n') == EOF)
                        return 1;
                    col = 0;
                }
            }
        }
        if (n < sizeof(buf))
        {
            if (ferror(in))
                return 1;
            break;
        }
    }
    if (col > 0 && wrap > 0)
    {
        if (putchar('\n') == EOF)
            return 1;
    }
    return 0;
}
static int b64_decode_stream(FILE *in, bool is_ignore_garbage)
{
    int quad[4];
    int qlen = 0;
    bool has_seen_pad = false;
    int ch;
    while ((ch = fgetc(in)) != EOF)
    {
        if (ch == '\n' || ch == '\r')
            continue;
        if (ch == '=')
        {
            has_seen_pad = true;
            quad[qlen++] = -2;
        }
        else
        {
            int v = b64_dec_val(ch);
            if (v < 0)
            {
                if (is_ignore_garbage)
                    continue;
                cmd__err_line("base64", "invalid input");
                return 1;
            }
            if (has_seen_pad)
            {
                cmd__err_line("base64", "invalid input");
                return 1;
            }
            quad[qlen++] = v;
        }
        if (qlen == 4)
        {
            if (quad[0] < 0 || quad[1] < 0)
            {
                cmd__err_line("base64", "invalid input");
                return 1;
            }
            u32 b0 = (u32)((quad[0] << 2) | (quad[1] >> 4));
            if (putchar((int)b0) == EOF)
                return 1;
            if (quad[2] >= 0)
            {
                u32 b1 = (u32)(((quad[1] & 0x0F) << 4) | (quad[2] >> 2));
                if (putchar((int)b1) == EOF)
                    return 1;
                if (quad[3] >= 0)
                {
                    u32 b2 = (u32)(((quad[2] & 0x03) << 6) | quad[3]);
                    if (putchar((int)b2) == EOF)
                        return 1;
                }
            }
            else if (quad[3] >= 0)
            {
                cmd__err_line("base64", "invalid input");
                return 1;
            }
            qlen = 0;
        }
    }
    if (qlen == 1)
    {
        cmd__err("base64", "invalid input\n");
        return 1;
    }
    if (qlen >= 2)
    {
        if (quad[0] < 0 || quad[1] < 0)
        {
            cmd__err("base64", "invalid input\n");
            return 1;
        }
        putchar((quad[0] << 2) | (quad[1] >> 4));
        if (qlen == 3 && quad[2] >= 0)
            putchar(((quad[1] & 0x0F) << 4) | (quad[2] >> 2));
    }
    return 0;
}
static bool parse_wrap(const char *s, int *out_wrap)
{
    if (!s || !s[0] || s[0] == '-')
        return false;
    errno = 0;
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (errno != 0 || !end || *end != '\0' || v < 0 || v > 1000000)
        return false;
    *out_wrap = (int)v;
    return true;
}
int main(int argc, char **argv)
{
    bool is_decode = false;
    bool is_ignore = false;
    int wrap = 76;
    const char *path = NULL;
    bool is_end_opts = false;
    for (int i = 1; i < argc; i++)
    {
        const char *arg = argv[i];
        if (!is_end_opts && strcmp(arg, "--") == 0)
        {
            is_end_opts = true;
            continue;
        }
        if (!is_end_opts && is_help_flag(arg))
        {
            print_usage();
            return 0;
        }
        if (!is_end_opts && (strcmp(arg, "-d") == 0 || strcmp(arg, "--decode") == 0))
        {
            is_decode = true;
            continue;
        }
        if (!is_end_opts && (strcmp(arg, "-i") == 0 || strcmp(arg, "--ignore-garbage") == 0))
        {
            is_ignore = true;
            continue;
        }
        if (!is_end_opts && (strcmp(arg, "-w") == 0 || strcmp(arg, "--wrap") == 0))
        {
            if (i + 1 >= argc || !parse_wrap(argv[++i], &wrap))
            {
                cmd__err_line("base64", "invalid wrap size");
                return 1;
            }
            continue;
        }
        if (!is_end_opts && strncmp(arg, "-w", 2) == 0 && arg[2] != '\0')
        {
            if (!parse_wrap(arg + 2, &wrap))
            {
                cmd__err_line("base64", "invalid wrap size: '%s'", arg + 2);
                return 1;
            }
            continue;
        }
        if (!is_end_opts && strncmp(arg, "--wrap=", 7) == 0)
        {
            if (!parse_wrap(arg + 7, &wrap))
            {
                cmd__err_line("base64", "invalid wrap size: '%s'", arg + 7);
                return 1;
            }
            continue;
        }
        if (!is_end_opts && arg[0] == '-' && arg[1] != '\0')
        {
            cmd__err_line("base64", "invalid option -- '%s'", arg);
            return 1;
        }
        if (path)
        {
            cmd__err_line("base64", "extra operand '%s'", arg);
            return 1;
        }
        path = arg;
    }
    FILE *in = stdin;
    bool should_close = false;
    if (path && strcmp(path, "-") != 0)
    {
        in = fopen(path, "rb");
        if (!in)
        {
            cmd__err_errno_line("base64", errno, "%s", path);
            return 1;
        }
        should_close = true;
    }
    int rc = is_decode ? b64_decode_stream(in, is_ignore) : b64_encode_stream(in, wrap);
    if (should_close)
        fclose(in);
    return rc;
}

// end