// sha256sum.c
// last updated: 26/12/2026
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
#include <crypto/sha256.h>
#include <ctype.h>
static void print_usage(void)
{
    static const char *const usage[] = {"sha256sum [options] [file...]"};
    static const struct cmd_opt_doc opts[] = {
        {"-c, --check", "read checksums from the files and check them"},
        {"-q, --quiet", "do not print OK for each verified file"},
        {"--status", "do not output anything, status code shows success"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"sha256sum", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static bool hash_stream(FILE *f, u8 out[SHA256_HASH_SIZE])
{
    sha256_ctx ctx;
    sha256_init(&ctx);
    u8 buf[8192];
    for (;;)
    {
        usize n = fread(buf, 1, sizeof(buf), f);
        if (n > 0)
            sha256_update(&ctx, buf, n);
        if (n < sizeof(buf))
        {
            if (ferror(f))
                return false;
            break;
        }
    }
    sha256_final(&ctx, out);
    return true;
}
static void format_hex(const u8 hash[SHA256_HASH_SIZE], char out[65])
{
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < SHA256_HASH_SIZE; i++)
    {
        out[i * 2] = hex[(hash[i] >> 4) & 0x0F];
        out[i * 2 + 1] = hex[hash[i] & 0x0F];
    }
    out[64] = '\0';
}
static bool hash_file_path(const char *path, char out_hex[65])
{
    u8 digest[SHA256_HASH_SIZE];
    if (strcmp(path, "-") == 0)
    {
        if (!hash_stream(stdin, digest))
            return false;
        format_hex(digest, out_hex);
        return true;
    }
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    bool is_ok = hash_stream(f, digest);
    fclose(f);
    if (!is_ok)
        return false;
    format_hex(digest, out_hex);
    return true;
}
static int check_list_stream(FILE *f, const char *src_name, bool is_quiet, bool is_status)
{
    char *line = NULL;
    size_t lcap = 0;
    int failed = 0;
    int read_err = 0;
    int valid_lines = 0;
    ssize_t lrd;
    while ((lrd = getline(&line, &lcap, f)) >= 0)
    {
        usize len = (usize)lrd;
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (len < 67)
            continue;
        bool is_hex = true;
        char expect[65];
        for (int i = 0; i < 64; i++)
        {
            if (!isxdigit((u8)line[i]))
            {
                is_hex = false;
                break;
            }
            expect[i] = (char)tolower((u8)line[i]);
        }
        expect[64] = '\0';
        if (!is_hex || line[64] != ' ' || (line[65] != ' ' && line[65] != '*'))
            continue;
        valid_lines++;
        const char *target = line + 66;
        char actual[65];
        if (!hash_file_path(target, actual))
        {
            read_err++;
            if (!is_status)
            {
                cmd__err_errno_line("sha256sum", errno, "%s", target);
                printf("%s: FAILED open or read\n", target);
            }
            continue;
        }
        if (strcmp(actual, expect) == 0)
        {
            if (!is_quiet && !is_status)
                printf("%s: OK\n", target);
        }
        else
        {
            failed++;
            if (!is_status)
                printf("%s: FAILED\n", target);
        }
    }
    free(line);
    if (valid_lines == 0)
    {
        if (!is_status)
            cmd__err_line("sha256sum", "%s: no properly formatted checksum lines found", src_name);
        return 1;
    }
    if (!is_status && read_err > 0)
        cmd__err_line("sha256sum", "WARNING: %d listed file could not be read", read_err);
    if (!is_status && failed > 0)
        cmd__err_line("sha256sum", "WARNING: %d computed checksum did NOT match", failed);
    return (failed > 0 || read_err > 0) ? 1 : 0;
}
int main(int argc, char **argv)
{
    bool is_check = false;
    bool is_quiet = false;
    bool is_status = false;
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
        if (strcmp(arg, "-c") == 0 || strcmp(arg, "--check") == 0)
        {
            is_check = true;
            continue;
        }
        if (strcmp(arg, "-q") == 0 || strcmp(arg, "--quiet") == 0)
        {
            is_quiet = true;
            continue;
        }
        if (strcmp(arg, "--status") == 0)
        {
            is_status = true;
            continue;
        }
        if (strcmp(arg, "-b") == 0 || strcmp(arg, "--binary") == 0 ||
            strcmp(arg, "-t") == 0 || strcmp(arg, "--text") == 0)
            continue;
        if (arg[0] == '-' && arg[1] != '\0')
        {
            cmd__err_line("sha256sum", "invalid option -- '%s'", arg);
            return 1;
        }
        arg_start = i;
        break;
    }
    if (is_check)
    {
        if (arg_start >= argc)
            return check_list_stream(stdin, "standard input", is_quiet, is_status);
        int rc = 0;
        for (int i = arg_start; i < argc; i++)
        {
            if (strcmp(argv[i], "-") == 0)
            {
                if (check_list_stream(stdin, "-", is_quiet, is_status) != 0)
                    rc = 1;
                continue;
            }
            FILE *f = fopen(argv[i], "r");
            if (!f)
            {
                cmd__err_errno_line("sha256sum", errno, "%s", argv[i]);
                rc = 1;
                continue;
            }
            if (check_list_stream(f, argv[i], is_quiet, is_status) != 0)
                rc = 1;
            fclose(f);
        }
        return rc;
    }
    if (arg_start >= argc)
    {
        char hex[65];
        if (!hash_file_path("-", hex))
        {
            cmd__err_line("sha256sum", "failed reading standard input");
            return 1;
        }
        printf("%s  -\n", hex);
        return 0;
    }
    int rc = 0;
    for (int i = arg_start; i < argc; i++)
    {
        char hex[65];
        if (!hash_file_path(argv[i], hex))
        {
            cmd__err_errno_line("sha256sum", errno, "%s", argv[i]);
            rc = 1;
            continue;
        }
        printf("%s  %s\n", hex, argv[i]);
    }
    return rc;
}

// end