// sysinfo.c
// last updated: 26/12/2026
#include <stdio.h>
#include <string.h>
#include <sys/utsname.h>
#include <triesta_types.h>
#include <unistd.h>
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
int main(int argc, char **argv)
{
    if (argc > 1 && is_help_flag(argv[1]))
    {
        static const char *const usage[] = {"sysinfo [options]"};
        static const struct cmd_opt_doc opts[] = {
            {"-h, --help", "display this help and exit"}};
        static const struct cmd_help_spec spec = {"sysinfo", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
        cmd__print_help(&spec);
        return 0;
    }
    u32 info[5] = {0};
    sysinfo(info);
    struct utsname u;
    memset(&u, 0, sizeof(u));
    if (uname(&u) != 0)
    {
        strcpy(u.sysname, "TriestaOS");
        strcpy(u.release, "0.2.0-smp");
        strcpy(u.nodename, "triesta");
        strcpy(u.machine, "x86_64");
    }
    u32 uptime_sec = info[0] / 1000;
    u32 total_mb = info[1];
    u32 free_mb = info[2];
    const char *fs_type = "RAMFS";
    if (info[3] == 1)
        fs_type = "FAT32";
    else if (info[3] == 2)
        fs_type = "EXT2";
    else if (info[3] == 4)
        fs_type = "EXT4";
    bool is_tty = (isatty(1) != 0);
    const char *g = is_tty ? "\033[90m" : "";
    const char *y = is_tty ? "\033[33m" : "";
    const char *c = is_tty ? "\033[36m" : "";
    const char *gr = is_tty ? "\033[32m" : "";
    const char *r = is_tty ? "\033[0m" : "";
    printf(" %s.&&####&&&@@@@&&####&&.%s      %s%s %s (%s)%s\n", g, r, c, u.sysname, u.release, u.nodename, r);
    printf(" %s:%%===================%%:%s\n", g, r);
    printf("  %s%%#%s                 %s#%%      memory:%s %s%u MB free%s / %u MB total\n", g, r, g, r, gr, free_mb, r, total_mb);
    printf("   %s%%#%s  %s..:.:.%s       %s#%%        shell:%s  %sTriesta shell%s\n", g, r, y, r, g, r, gr, r);
    printf("    %s%%#%s   %s..:@%%%s    %s:#%%         arch:%s   %s%s%s\n", g, r, y, r, g, r, gr, u.machine, r);
    printf("     %s*#%s    %s&====%s%s*#%%           disks:%s  %s%s%s\n", g, r, c, r, g, r, gr, fs_type, r);
    printf("      %s*#%s   %s.+=.%s %s#%%            uptime:%s %s%u s%s\n", g, r, y, r, g, r, gr, uptime_sec, r);
    printf("       %s*#%s      %s#%% %s\n", g, r, g, r);
    printf("        %s*#%s    %s#%% %s\n", g, r, g, r);
    printf("        %s:@*  *@:%s\n", g, r);
    printf("        %s*#%s    %s#%% %s\n", g, r, g, r);
    printf("       %s*#%s %s.==.%s %s#%% %s\n", g, r, y, r, g, r);
    printf("      %s*#%s  %s-@*:-%s %s#%% %s\n", g, r, y, r, g, r);
    printf("     %s*#%s   %s%%..%%.%s  %s#%% %s\n", g, r, y, r, g, r);
    printf("    %s%%#%s  %s.=+..+=.%s  %s#%% %s\n", g, r, y, r, g, r);
    printf("   %s%%#%s %s.+:%s      %s:+%s%s..#%% %s\n", g, r, y, r, y, r, g, r);
    printf("  %s%%#%s %s&;%s          %s;:%s %s#%% %s\n", g, r, y, r, y, r, g, r);
    printf(" %s:%%===================%%:%s\n", g, r);
    printf(" %s.&&####&&&@@@@&&####&&.%s\n", g, r);
    printf("\n");
    return 0;
}

// end