// free.c
// last updated: 26/12/2026
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
#include <stdlib.h>
static void print_usage(void)
{
    static const char *const usage[] = {"free [options]"};
    static const struct cmd_opt_doc opts[] = {
        {"-b, --bytes", "show output in bytes"},
        {"-k, --kibi", "show output in kibibytes (default)"},
        {"-m, --mebi", "show output in mebibytes"},
        {"-g, --gibi", "show output in gibibytes"},
        {"-h, --human", "show human-readable output"},
        {"--help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"free", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static u64 parse_pages_field(const char *line)
{
    const char *lp = strrchr(line, '(');
    if (!lp)
        return 0;
    return (u64)strtoull(lp + 1, NULL, 10);
}
static void fmt_human(u64 bytes, char *out, usize cap)
{
    static const char *const units[] = {"B", "Ki", "Mi", "Gi", "Ti"};
    u64 v = bytes;
    int u = 0;
    while (v >= 1024 && u < 4)
    {
        v /= 1024;
        u++;
    }
    if (u == 0)
    {
        snprintf(out, cap, "%lluB", (unsigned long long)bytes);
        return;
    }
    u64 div = 1ULL << (u * 10);
    u64 whole = bytes / div;
    u64 tenth = ((bytes % div) * 10) / div;
    if (whole < 10)
        snprintf(out, cap, "%llu.%llu%s", (unsigned long long)whole, (unsigned long long)tenth, units[u]);
    else
        snprintf(out, cap, "%llu%s", (unsigned long long)whole, units[u]);
}
static void fmt_scaled(u64 bytes, u64 div, bool is_human, char *out, usize cap)
{
    if (is_human)
        fmt_human(bytes, out, cap);
    else
        snprintf(out, cap, "%llu", (unsigned long long)(bytes / div));
}
int main(int argc, char **argv)
{
    u64 div = 1024;
    bool is_human = false;
    for (int i = 1; i < argc; i++)
    {
        const char *arg = argv[i];
        if (strcmp(arg, "--help") == 0)
        {
            print_usage();
            return 0;
        }
        if (strcmp(arg, "-b") == 0 || strcmp(arg, "--bytes") == 0)
        {
            div = 1;
            is_human = false;
            continue;
        }
        if (strcmp(arg, "-k") == 0 || strcmp(arg, "--kibi") == 0)
        {
            div = 1024;
            is_human = false;
            continue;
        }
        if (strcmp(arg, "-m") == 0 || strcmp(arg, "--mebi") == 0)
        {
            div = 1024ULL * 1024ULL;
            is_human = false;
            continue;
        }
        if (strcmp(arg, "-g") == 0 || strcmp(arg, "--gibi") == 0)
        {
            div = 1024ULL * 1024ULL * 1024ULL;
            is_human = false;
            continue;
        }
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--human") == 0)
        {
            is_human = true;
            continue;
        }
        cmd__err_line("free", "invalid option -- '%s'", arg);
        return 1;
    }
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f)
        f = fopen("/System/Process/meminfo", "r");
    if (!f)
    {
        cmd__err_errno_line("free", errno, "/proc/meminfo");
        return 1;
    }
    u64 total_pages = 0;
    u64 used_pages = 0;
    u64 free_pages = 0;
    u64 cache_pages = 0;
    u64 page_size = 4096;
    char line[256];
    while (fgets(line, (int)sizeof(line), f))
    {
        if (strncmp(line, "Total RAM:", 10) == 0)
            total_pages = parse_pages_field(line);
        else if (strncmp(line, "Used RAM:", 9) == 0)
            used_pages = parse_pages_field(line);
        else if (strncmp(line, "Free RAM:", 9) == 0)
            free_pages = parse_pages_field(line);
        else if (strncmp(line, "Reclaimable:", 12) == 0)
            cache_pages = parse_pages_field(line);
        else if (strncmp(line, "Page size:", 10) == 0)
        {
            u64 ps = (u64)strtoull(line + 10, NULL, 10);
            if (ps > 0)
                page_size = ps;
        }
    }
    fclose(f);
    u64 total_b = total_pages * page_size;
    u64 cache_b = cache_pages * page_size;
    u64 free_b = free_pages * page_size;
    u64 used_b = (used_pages > cache_pages) ? ((used_pages - cache_pages) * page_size) : 0;
    u64 avail_pages = free_pages + cache_pages;
    if (avail_pages > total_pages)
        avail_pages = total_pages;
    u64 avail_b = avail_pages * page_size;
    char s_tot[32], s_use[32], s_free[32], s_cache[32], s_avail[32], s_zero[32];
    fmt_scaled(total_b, div, is_human, s_tot, sizeof(s_tot));
    fmt_scaled(used_b, div, is_human, s_use, sizeof(s_use));
    fmt_scaled(free_b, div, is_human, s_free, sizeof(s_free));
    fmt_scaled(cache_b, div, is_human, s_cache, sizeof(s_cache));
    fmt_scaled(avail_b, div, is_human, s_avail, sizeof(s_avail));
    fmt_scaled(0, div, is_human, s_zero, sizeof(s_zero));
    printf("%-10s %12s %12s %12s %12s %12s\n", "", "total", "used", "free", "buff/cache", "available");
    printf("%-10s %12s %12s %12s %12s %12s\n", "Mem:", s_tot, s_use, s_free, s_cache, s_avail);
    printf("%-10s %12s %12s %12s\n", "Swap:", s_zero, s_zero, s_zero);
    return 0;
}

// end