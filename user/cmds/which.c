// which.c
// last updated: 17/11/2026
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static void print_help(void)
{
    printf("Usage: which [options] <program...>\n");
    printf("Locate a command and print its full pathname from PATH.\n\n");
    printf("Options (supports both UNIX - and DOS / flags):\n");
    printf("  -a, /a, /all         print all matching pathnames of each argument in PATH\n");
    printf("  -h, --help, /?       display this help and exit\n\n");
}
static bool has_file(const char *path)
{
    int fd = open(path, 0);
    if (fd >= 0)
    {
        close(fd);
        return true;
    }
    return false;
}
int main(int argc, char **argv)
{
    if (argc < 2)
    {
        printf("which: missing argument\n");
        printf("Try 'which --help' or 'which /?' for more information.\n\n");
        return 1;
    }
    bool is_all = false;
    int args_start = 0;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0 || strcmp(arg, "/?") == 0 || strcmp(arg, "/h") == 0 || strcmp(arg, "/help") == 0)
        {
            print_help();
            return 0;
        }
        if (strcmp(arg, "-a") == 0 || strcmp(arg, "/a") == 0 || strcmp(arg, "/all") == 0)
            is_all = true;
        else
        {
            args_start = i;
            break;
        }
    }
    if (args_start == 0)
    {
        printf("which: missing argument\n");
        return 1;
    }
    const char *path_env = getenv("PATH");
    if (!path_env || path_env[0] == '\0')
        path_env = "\\System\\Commands;C:\\System\\Commands";
    bool is_any_found = false;
    for (int i = args_start; i < argc; i++)
    {
        const char *target = argv[i];
        if (strchr(target, '/') || strchr(target, '\\'))
        {
            if (has_file(target)) { printf("%s\n", target); is_any_found = true; continue; } char with_elf[256];
            snprintf(with_elf, sizeof(with_elf), "%s.elf", target);
            if (has_file(with_elf)) { printf("%s\n", with_elf); is_any_found = true; } continue;
            } char path_buf[512]; strncpy(path_buf, path_env, sizeof(path_buf) - 1); path_buf[sizeof(path_buf) - 1] = '\0'; char *dir = path_buf; while (*dir) { while (*dir == ' ' || *dir == ';' || *dir == ':') { dir++; } if (*dir == '\0') { break; } char *next = dir;
            while (*next && *next != ';' && *next != ':') { next++; } char save = *next;
            *next = '\0';
            static const char *exts[] = {".elf", "", ".exe"};
            bool is_hit = false;
            for (usize e = 0; e < sizeof(exts) / sizeof(exts[0]); e++) { char try_base[256]; char try_path[256]; snprintf(try_base, sizeof(try_base), "%s%s", target, exts[e]); cmd__join_path(try_path, sizeof(try_path), dir, try_base); if (has_file(try_path)) { printf("%s\n", try_path); is_any_found = true; is_hit = true; if (!is_all) { break; } } } if (is_hit && !is_all) { break; } if (save == '\0') { break; } dir = next + 1;
            } } return is_any_found ? 0 : 1;
        }

// end