// paste.c
// last updated: 23/12/2026
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
#include <stdlib.h>
static void print_usage(void)
{
    static const char *const usage[] = {"paste [options] [file...]"};
    static const struct cmd_opt_doc opts[] = {
        {"-d, --delimiters=LIST", "reuse characters from LIST instead of tabs"},
        {"-s, --serial", "paste one file at a time instead of in parallel"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"paste", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static usize parse_delims(const char *src, char *out, usize cap)
{
    usize n = 0;
    for (usize i = 0; src[i] && n < cap; i++)
    {
        if (src[i] == '\\' && src[i + 1])
        {
            i++;
            if (src[i] == 'n')
                out[n++] = '\n';
            else if (src[i] == 't')
                out[n++] = '\t';
            else if (src[i] == '\\')
                out[n++] = '\\';
            else if (src[i] == '0')
                out[n++] = '\0';
            else
                out[n++] = src[i];
        }
        else
        {
            out[n++] = src[i];
        }
    }
    if (n == 0)
    {
        out[0] = '\0';
        n = 1;
    }
    return n;
}
static bool read_line_stripped(FILE *f, char **out_buf, usize *out_cap, usize *out_len)
{
    if (!*out_buf)
    {
        *out_cap = 256;
        *out_buf = (char *)malloc(*out_cap);
        if (!*out_buf)
            return false;
    }
    usize len = 0;
    int ch;
    while ((ch = fgetc(f)) != EOF)
    {
        if (ch == '\n')
            break;
        if (len + 1 >= *out_cap)
        {
            usize ncap = (*out_cap) * 2;
            char *nb = (char *)realloc(*out_buf, ncap);
            if (!nb)
                return false;
            *out_buf = nb;
            *out_cap = ncap;
        }
        (*out_buf)[len++] = (char)ch;
    }
    if (ch == EOF && len == 0)
        return false;
    (*out_buf)[len] = '\0';
    *out_len = len;
    return true;
}
static void paste_serial(FILE **files, int nfiles, const char *delims, usize ndelims)
{
    char *buf = NULL;
    usize cap = 0;
    usize len = 0;
    for (int f = 0; f < nfiles; f++)
    {
        bool is_first = true;
        usize di = 0;
        while (read_line_stripped(files[f], &buf, &cap, &len))
        {
            if (!is_first)
            {
                char d = delims[di % ndelims];
                di++;
                if (d != '\0')
                    putchar((u8)d);
            }
            if (len > 0)
                fwrite(buf, 1, len, stdout);
            is_first = false;
        }
        if (!is_first)
            putchar('\n');
    }
    free(buf);
}
static void paste_parallel(FILE **files, int nfiles, const char *delims, usize ndelims)
{
    char **lines = (char **)calloc((usize)nfiles, sizeof(char *));
    usize *caps = (usize *)calloc((usize)nfiles, sizeof(usize));
    usize *lens = (usize *)calloc((usize)nfiles, sizeof(usize));
    bool *has_line = (bool *)calloc((usize)nfiles, sizeof(bool));
    bool *is_eof = (bool *)calloc((usize)nfiles, sizeof(bool));
    if (!lines || !caps || !lens || !has_line || !is_eof)
        goto done;
    for (;;)
    {
        bool has_any = false;
        for (int i = 0; i < nfiles; i++)
        {
            if (is_eof[i])
            {
                has_line[i] = false;
                continue;
            }
            if (read_line_stripped(files[i], &lines[i], &caps[i], &lens[i]))
            {
                has_line[i] = true;
                has_any = true;
            }
            else
            {
                has_line[i] = false;
                is_eof[i] = true;
            }
        }
        if (!has_any)
            break;
        for (int i = 0; i < nfiles; i++)
        {
            if (i > 0)
            {
                char d = delims[(usize)(i - 1) % ndelims];
                if (d != '\0')
                    putchar((u8)d);
            }
            if (has_line[i] && lens[i] > 0)
                fwrite(lines[i], 1, lens[i], stdout);
        }
        putchar('\n');
    }
done:
    if (lines)
    {
        for (int i = 0; i < nfiles; i++)
            free(lines[i]);
    }
    free(lines);
    free(caps);
    free(lens);
    free(has_line);
    free(is_eof);
}
int main(int argc, char **argv)
{
    const char *delim_arg = "\t";
    bool is_serial = false;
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
        if (strcmp(arg, "-s") == 0 || strcmp(arg, "--serial") == 0)
        {
            is_serial = true;
            continue;
        }
        if (strcmp(arg, "-d") == 0 || strcmp(arg, "--delimiters") == 0)
        {
            if (i + 1 >= argc)
            {
                cmd__usage_err("paste", "option requires an argument -- 'd'");
                return 1;
            }
            delim_arg = argv[++i];
            continue;
        }
        if (strncmp(arg, "-d", 2) == 0 && arg[2] != '\0')
        {
            delim_arg = arg + 2;
            continue;
        }
        if (strncmp(arg, "--delimiters=", 13) == 0)
        {
            delim_arg = arg + 13;
            continue;
        }
        if (arg[0] == '-' && arg[1] != '\0')
        {
            cmd__err_line("paste", "invalid option -- '%s'", arg);
            return 1;
        }
        arg_start = i;
        break;
    }
    char delims[256];
    usize ndelims = parse_delims(delim_arg, delims, sizeof(delims));
    int nfiles = (arg_start < argc) ? (argc - arg_start) : 1;
    FILE **files = (FILE **)calloc((usize)nfiles, sizeof(FILE *));
    bool *should_close = (bool *)calloc((usize)nfiles, sizeof(bool));
    if (!files || !should_close)
    {
        free(files);
        free(should_close);
        return 1;
    }
    if (arg_start >= argc)
    {
        files[0] = stdin;
    }
    else
    {
        for (int i = 0; i < nfiles; i++)
        {
            const char *p = argv[arg_start + i];
            if (strcmp(p, "-") == 0)
            {
                files[i] = stdin;
            }
            else
            {
                files[i] = fopen(p, "rb");
                if (!files[i])
                {
                    cmd__err_errno_line("paste", errno, "%s", p);
                    for (int k = 0; k < i; k++)
                    {
                        if (should_close[k])
                            fclose(files[k]);
                    }
                    free(files);
                    free(should_close);
                    return 1;
                }
                should_close[i] = true;
            }
        }
    }
    if (is_serial)
        paste_serial(files, nfiles, delims, ndelims);
    else
        paste_parallel(files, nfiles, delims, ndelims);
    for (int i = 0; i < nfiles; i++)
    {
        if (should_close[i])
            fclose(files[i]);
    }
    free(files);
    free(should_close);
    return 0;
}

// end