// cpuinfo.c
// last updated: 17/11/2026
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
static void print_help(void)
{
    printf("Usage: cpuinfo [options]\n");
    printf("Display detailed CPU architecture, microarchitecture tier, and feature flags.\n\n");
    printf("Options:\n");
    printf("  -s, --short          Display concise single-line summary\n");
    printf("  -r, --raw            Print unformatted /proc/cpuinfo output\n");
    printf("  -h, --help, /?       Show this help information\n\n");
    printf("Aliases: lscpu\n\n");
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
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "/?") == 0 || strcmp(argv[i], "/h") == 0)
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
        printf("cpuinfo: failed to open CPU information.\n\n");
        return 1;
    }
    char buf[4096];
    int bytes = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (bytes <= 0)
    {
        printf("cpuinfo: failed to read CPU information.\n\n");
        return 1;
    }
    buf[bytes] = '\0';
    if (is_raw)
    {
        printf("%s", buf);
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
        {"Security:", security, sizeof(security)}
    };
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
    if (is_short)
    {
        printf("\033[36m%s\033[0m (%s) - \033[32m%s\033[0m [%s cores]\n", model, vendor, tier, cores);
        return 0;
    }
    printf("\n\033[36mCPU info:\033[0m\n");
    printf("  \033[33mProcessor model:\033[0m      %s\n", model);
    printf("  \033[33mVendor:\033[0m               %s\n", vendor);
    printf("  \033[33mMicroarch range:\033[0m      \033[32m%s\033[0m\n", tier);
    printf("  \033[33mLogical cores:\033[0m        %s\n", cores);
    if (online_cores[0])
        printf("  \033[33mOnline cores:\033[0m         %s\n", online_cores);
    if (security[0])
        printf("  \033[33mSecurity control:\033[0m     \033[35m%s\033[0m\n", security);
    printf("\n");
    printf("For complete instruction set flags, run: \033[32mcpuinfo --raw\033[0m\n\n");
    return 0;
}

// end