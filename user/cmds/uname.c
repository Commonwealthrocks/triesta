// uname.c
// last updated: 17/11/2026
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <triesta_types.h>
#include <unistd.h>
static void print_help(void)
{
    printf("Usage: uname [options]\n");
    printf("Print certain system information. With no options, same as -s.\n\n");
    printf("Options (supports both UNIX - and DOS / flags):\n");
    printf("  -a, /a, /all         print all information in the following order\n");
    printf("  -s, /s, /sysname     print the kernel / operating system name (TriestaOS)\n");
    printf("  -n, /n, /nodename    print the network node hostname\n");
    printf("  -r, /r, /release     print the kernel release\n");
    printf("  -v, /v, /version     print the kernel build version\n");
    printf("  -m, /m, /machine     print the machine hardware architecture (x86_64)\n");
    printf("  -o, /o, /os          print the operating system\n");
    printf("  -h, --help, /?       display this help and exit\n\n");
}
int main(int argc, char **argv)
{
    bool is_s = false;
    bool is_n = false;
    bool is_r = false;
    bool is_v = false;
    bool is_m = false;
    bool is_o = false;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0 || strcmp(arg, "/?") == 0 || strcmp(arg, "/h") == 0 || strcmp(arg, "/help") == 0)
        {
            print_help();
            return 0;
        }
        if (strcmp(arg, "-a") == 0 || strcmp(arg, "/a") == 0 || strcmp(arg, "/all") == 0)
            is_s = is_n = is_r = is_v = is_m = is_o = true;
        else if (strcmp(arg, "-s") == 0 || strcmp(arg, "/s") == 0 || strcmp(arg, "/sysname") == 0)
            is_s = true;
        else if (strcmp(arg, "-n") == 0 || strcmp(arg, "/n") == 0 || strcmp(arg, "/nodename") == 0)
            is_n = true;
        else if (strcmp(arg, "-r") == 0 || strcmp(arg, "/r") == 0 || strcmp(arg, "/release") == 0)
            is_r = true;
        else if (strcmp(arg, "-v") == 0 || strcmp(arg, "/v") == 0 || strcmp(arg, "/version") == 0)
            is_v = true;
        else if (strcmp(arg, "-m") == 0 || strcmp(arg, "/m") == 0 || strcmp(arg, "/machine") == 0)
            is_m = true;
        else if (strcmp(arg, "-o") == 0 || strcmp(arg, "/o") == 0 || strcmp(arg, "/os") == 0)
            is_o = true;
    }
    if (!is_s && !is_n && !is_r && !is_v && !is_m && !is_o)
        is_s = true;
    struct utsname u;
    memset(&u, 0, sizeof(u));
    if (uname(&u) != 0)
    {
        strcpy(u.sysname, "TriestaOS");
        strcpy(u.nodename, "triesta");
        strcpy(u.release, "0.2.0-smp");
        strcpy(u.version, "#1 SMP x86_64");
        strcpy(u.machine, "x86_64");
    }
    const char *fields[] = {
        is_s ? u.sysname : NULL,
        is_n ? u.nodename : NULL,
        is_r ? u.release : NULL,
        is_v ? u.version : NULL,
        is_m ? u.machine : NULL,
        is_o ? u.sysname : NULL
    };
    bool has_space = false;
    for (usize i = 0; i < sizeof(fields) / sizeof(fields[0]); i++)
    {
        if (fields[i])
        {
            printf("%s%s", has_space ? " " : "", fields[i]);
            has_space = true;
        }
    }
    printf("\n");
    return 0;
}

// end