// sysinfo.c
// last updated: 24/11/2026
#include <stdio.h>
#include <string.h>
#include <sys/utsname.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
int main(int argc, char **argv)
{
    if (argc > 1 && is_help_flag(argv[1]))
    {
        static const char *const usage[] = {"sysinfo [options]"};
        static const struct cmd_opt_doc opts[] = {
            {"-h, --help, /?, /h", "display this help and exit"}};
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
    const char *fs_type = "EXT2";
    if (info[3] == 1)
        fs_type = "FAT32";
    else if (info[3] == 2)
        fs_type = "EXT2";
    printf(" .&&####&&&@@@@&&####&&.      %s %s (%s)\n", u.sysname, u.release, u.nodename);
    printf(" :%%===================%%:\n");
    printf("  %%#                 #%%       memory: %u MB free / %u MB total\n", free_mb, total_mb);
    printf("   %%#  ..:.:.       #%%        shell:  Triesta shell\n");
    printf("    %%#   ..:@%%    :#%%         arch:   %s\n", u.machine);
    printf("     *#    &====*#%%           disks:  %s\n", fs_type);
    printf("      *#   .+=. #%%            uptime: %u s\n", uptime_sec);
    printf("       *#      #%%\n");
    printf("        *#    #%%\n");
    printf("        :@*  *@:\n");
    printf("        *#    #%%\n");
    printf("       *# .==. #%%\n");
    printf("      *#  -@*:- #%%\n");
    printf("     *#   %%..%%.  #%%\n");
    printf("    %%#  .=+..+=.  #%%\n");
    printf("   %%# .+:      :+..#%%\n");
    printf("  %%# &;          ;: #%%\n");
    printf(" :%%===================%%:\n");
    printf(" .&&####&&&@@@@&&####&&.\n");
    printf("\n");
    return 0;
}

// end