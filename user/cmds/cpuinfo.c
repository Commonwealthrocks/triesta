// cpuinfo.c
// last updated: 26/12/2026
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {
        "cpuinfo [options]",
        "lscpu [options]"};
    static const struct cmd_opt_doc opts[] = {
        {"-s, --short", "display concise single-line summary"},
        {"-r, --raw", "print unformatted /proc/cpuinfo output"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"cpuinfo", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static bool copy_cpu_field(const char *line, const char *prefix, char *out_buf, usize cap)
{
    usize plen = strlen(prefix);
    if (strncmp(line, prefix, plen) != 0)
        return false;
    const char *val = line + plen;
    while (*val == ' ' || *val == '\t')
        val++;
    strncpy(out_buf, val, cap - 1);
    out_buf[cap - 1] = '\0';
    return true;
}
int main(int argc, char **argv)
{
    bool is_short = false;
    bool is_raw = false;
    for (int i = 1; i < argc; i++)
    {
        if (is_help_flag(argv[i]))
        {
            print_help();
            return 0;
        }
        if (strcmp(argv[i], "-s") == 0 || strcmp(argv[i], "--short") == 0)
            is_short = true;
        else if (strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "--raw") == 0)
            is_raw = true;
    }
    int fd = open("/proc/cpuinfo", O_RDONLY);
    if (fd < 0)
        fd = open("/System/Process/cpuinfo", O_RDONLY);
    if (fd < 0)
    {
        cmd__err("cpuinfo", "failed to open CPU information");
        return 1;
    }
    usize bytes = 0;
    char *buf = cmd__read_all_fd(fd, &bytes);
    close(fd);
    if (!buf || bytes == 0)
    {
        free(buf);
        cmd__err("cpuinfo", "failed to read CPU information");
        return 1;
    }
    if (is_raw)
    {
        printf("%s", buf);
        free(buf);
        return 0;
    }
    char model[128] = "unknown";
    char vendor[32] = "unknown";
    char tier[64] = "x86-64";
    char cores[16] = "1";
    char online_cores[16] = "";
    char security[128] = "";
    struct
    {
        const char *prefix_;
        char *dst_;
        usize cap_;
    } fields[] = {
        {"Model name:", model, sizeof(model)},
        {"Vendor ID:", vendor, sizeof(vendor)},
        {"Microarch tier:", tier, sizeof(tier)},
        {"Logical cores:", cores, sizeof(cores)},
        {"Online cores:", online_cores, sizeof(online_cores)},
        {"Security:", security, sizeof(security)}};
    char *line = buf;
    while (*line)
    {
        char *next = strchr(line, '\n');
        if (next)
            *next = '\0';
        char *trimmed = line;
        while (*trimmed == ' ' || *trimmed == '\t')
            trimmed++;
        for (usize f = 0; f < sizeof(fields) / sizeof(fields[0]); f++)
        {
            if (copy_cpu_field(trimmed, fields[f].prefix_, fields[f].dst_, fields[f].cap_))
                break;
        }
        if (!next)
            break;
        line = next + 1;
    }
    free(buf);
    if (is_short)
    {
        printf("%s (%s) - %s [%s cores]\n", model, vendor, tier, cores);
        cmd__tty_gap();
        return 0;
    }
    printf("CPU info:\n");
    printf("  processor model:      %s\n", model);
    printf("  vendor:               %s\n", vendor);
    printf("  microarch range:      %s\n", tier);
    printf("  logical cores:        %s\n", cores);
    if (online_cores[0])
        printf("  online cores:         %s\n", online_cores);
    if (security[0])
        printf("  security control:     %s\n", security);
    printf("\n");
    cmd__info("cpuinfo", "for complete instruction set flags, run 'cpuinfo --raw'");
    printf("\n");
    return 0;
}

// end