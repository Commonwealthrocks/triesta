// shutdown.c
// last updated: 17/11/2026
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
static void print_usage(void)
{
    printf("usage: shutdown [options]\n\n");
    printf("Options:\n");
    printf("  -s, /s, --poweroff  Power off the computer (default)\n");
    printf("  -r, /r, --reboot    Reboot the computer\n");
    printf("  -h, /?, --help      Show this help message\n\n");
}
int main(int argc, char **argv)
{
    bool should_reboot = false;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "/r") == 0 || strcmp(argv[i], "/R") == 0 || strcmp(argv[i], "--reboot") == 0)
            should_reboot = true;
        else if (strcmp(argv[i], "-s") == 0 || strcmp(argv[i], "/s") == 0 || strcmp(argv[i], "/S") == 0 || strcmp(argv[i], "--poweroff") == 0)
            should_reboot = false;
        else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "/?") == 0 || strcmp(argv[i], "--help") == 0)
        {
            print_usage();
            return 0;
        }
    }
    if (should_reboot)
    {
        printf("Restarting TriestaOS...\n");
        if (reboot() < 0)
        {
            printf("reboot: access is denied (Administrator privileges required)\n\n");
            return 1;
        }
    }
    else
    {
        printf("Shutting down TriestaOS...\n");
        if (poweroff() < 0)
        {
            printf("shutdown: access is denied (Administrator privileges required)\n\n");
            return 1;
        }
    }
    return 0;
}

// end