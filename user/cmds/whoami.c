// whoami.c
// last updated: 17/11/2026
#include <stdio.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
int main(int argc, char **argv)
{
    if (argc > 1 && is_help_flag(argv[1]))
    {
        printf("Usage: whoami [options]\n\n");
        printf("Options:\n");
        printf("  -h, /?, --help  Show this help message\n\n");
        return 0;
    }
    char username[32] = {0};
    if (getusername(username, sizeof(username)) == 0 && username[0])
        printf("%s\n", username);
    else
    {
        cmd__uid_to_name((u32)geteuid(), username, sizeof(username));
        printf("%s\n\n", username);
    }
    return 0;
}

// end