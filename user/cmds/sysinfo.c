// sysinfo.c
// last updated: 17/11/2026
#include <stdio.h>
#include <string.h>
#include <sys/utsname.h>
#include <triesta_types.h>
#include <unistd.h>
int main(int argc, char **argv)
{
    if (argc > 1 && (strcmp(argv[1], "/?") == 0 || strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0))
    {
        printf("Usage: sysinfo\n");
        printf("display system configuration, memory, shell, and filesystem statistics.\n\n");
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
    printf("\n");
    printf(" \033[90m.&&####&&&@@@@&&####&&.\033[0m      \033[36m%s\033[0m %s (%s)\n", u.sysname, u.release, u.nodename);
    printf(" \033[90m:%%===================%%:\033[0m\n");
    printf("  \033[90m%%#\033[0m                 \033[90m#%%\033[0m       Memory: \033[32m%u MB(s) free\033[0m / %u MB(s) total\n", free_mb, total_mb);
    printf("   \033[90m%%#\033[0m  \033[33m..:.:.\033[0m       \033[90m#%%\033[0m        Shell:  \033[32mTriesta shell\033[0m\n");
    printf("    \033[90m%%#\033[0m   \033[33m..:@%%\033[0m    \033[90m:#%%\033[0m         Arch:   \033[32m%s\033[0m\n", u.machine);
    printf("     \033[90m*#\033[0m    \033[36m&====\033[90m*#%%\033[0m           Disks:  \033[32m%s\033[0m\n", fs_type);
    printf("      \033[90m*#\033[0m   \033[33m.+=\033[0m. \033[90m#%%\033[0m            Uptime: \033[32m%u s\033[0m\n", uptime_sec);
    printf("       \033[90m*#\033[0m      \033[90m#%%\033[0m\n");
    printf("        \033[90m*#\033[0m    \033[90m#%%\033[0m\n");
    printf("        \033[90m:@*\033[0m  \033[90m*@:\033[0m\n");
    printf("        \033[90m*#\033[0m    \033[90m#%%\033[0m\n");
    printf("       \033[90m*#\033[0m \033[33m.==.\033[0m \033[90m#%%\033[0m\n");
    printf("      \033[90m*#\033[0m  \033[33m-@*:-\033[0m \033[90m#%%\033[0m\n");
    printf("     \033[90m*#\033[0m   \033[33m%%..%%.\033[0m  \033[90m#%%\033[0m\n");
    printf("    \033[90m%%#\033[0m  \033[33m.=+..+=.\033[0m  \033[90m#%%\033[0m\n");
    printf("   \033[90m%%#\033[0m \033[33m.+:\033[0m      \033[33m:+.\033[0m \033[90m#%%\033[0m\n");
    printf("  \033[90m%%#\033[0m \033[33m&;\033[0m          \033[33m;:\033[0m \033[90m#%%\033[0m\n");
    printf(" \033[90m:%%===================%%:\033[0m\n");
    printf(" \033[90m.&&####&&&@@@@&&####&&.\033[0m\n");
    printf("\n");
    return 0;
}

// end