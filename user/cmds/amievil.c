// amievil.c
// last updated: 17/11/2026
#include <stdio.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
int main(int argc, char **argv)
{
    bool is_verbose = false;
    for (int i = 1; i < argc; i++)
    {
        if (is_help_flag(argv[i]))
        {
            printf("Usage: amievil [options]\n\n");
            printf("Options:\n");
            printf("  -h, /?, --help  Show this help message\n\n");
            return 0;
        }
        if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "/v") == 0 || strcmp(argv[i], "/V") == 0 || strcmp(argv[i], "--lyrics") == 0)
            is_verbose = true;
    }
    int uid = getuid();
    int euid = geteuid();
    char username[32] = {0};
    if (getusername(username, sizeof(username)) != 0 || username[0] == '\0')
        cmd__uid_to_name((u32)uid, username, sizeof(username));
    printf("User: %s (UID: %d, EUID: %d)\n", username, uid, euid);
    if (euid == 0)
        printf("\033[31;1mYes, you are (Administrator user).\033[0m\n\n");
    else
    {
        printf("\033[36mNo, just an ordinary mortal...\033[0m (non-Administrator user)\n");
        printf("Hint: run with '\033[33mkrnl amievil\033[0m' to elevate.\n\n");
    }
    if (is_verbose)
        printf("\n\"Am I Evil? Yes I am!\n Am I Evil? I am man, yes I am!\"\n\n");
    return (euid == 0) ? 0 : 1;
}

// end