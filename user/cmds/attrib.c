// attrib.c
// last updated: 17/11/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include "cmd_common.h"
static void print_help(void)
{
    printf("Usage: attrib [options] [+attr|-attr ...] [file...]\n");
    printf("Display or modify TriestaOS/Ext2 file attribute flags.\n\n");
    printf("Attributes:\n");
    printf("  +R / -R   Set or clear read-only flag (blocks writes and deletion)\n");
    printf("  +I / -I   Set or clear immutable flag (root only; locks data & metadata)\n");
    printf("  +A / -A   Set or clear append-only flag (root only; append writes only)\n");
    printf("  +H / -H   Set or clear hidden flag\n");
    printf("  +S / -S   Set or clear system flag\n");
    printf("  +D / -D   Set or clear no-dump flag\n\n");
    printf("Options (supports both UNIX; and DOS / switches):\n");
    printf("  -r, /s, /S        Process subdirectories recursively\n");
    printf("  /?, --help        Display this help and exit\n\n");
}
static u32 fetch_flag_bit(char ch)
{
    switch (ch)
    {
        case 'r':
            case 'R':
                return TRIESTA_FL_READONLY;
        case 'i':
            case 'I':
                return TRIESTA_FL_IMMUTABLE;
        case 'a':
            case 'A':
                return TRIESTA_FL_APPEND;
        case 'h':
            case 'H':
                return TRIESTA_FL_HIDDEN;
        case 's':
            case 'S':
                return TRIESTA_FL_SYSTEM;
        case 'd':
            case 'D':
                return TRIESTA_FL_NODUMP;
        default:
            return 0;
    }
}
static int apply_attrib(const char *path, u32 add_mask, u32 clear_mask, bool is_modifying, bool is_recursive)
{
    struct stat st;
    if (stat(path, &st) != 0)
    {
        printf("\033[31mattrib:\033[0m cannot access '%s': %s\n\n", path, strerror(errno));
        return 1;
    }
    int err = 0;
    if (is_modifying)
    {
        u32 cur = 0;
        if (getflags(path, &cur) != 0)
        {
            printf("\033[31mattrib:\033[0m cannot read flags for '%s': %s\n\n", path, strerror(errno));
            err = 1;
        }
        else
        {
            u32 next = (cur | add_mask) & ~clear_mask;
            if (setflags(path, next) != 0)
            {
                printf("\033[31mattrib:\033[0m cannot update flags for '%s': %s\n\n", path, strerror(errno));
                err = 1;
            }
        }
    }
    else
    {
        u32 cur = 0;
        if (getflags(path, &cur) != 0)
            cur = 0;
        char perm[12];
        cmd__fmt_mode(st.st_mode, st.is_dir != 0, perm);
        printf("  %c %c %c %c %c %c  %s  %s\n", (cur & TRIESTA_FL_READONLY) ? 'R' : '-', (cur & TRIESTA_FL_IMMUTABLE) ? 'I' : '-', (cur & TRIESTA_FL_APPEND) ? 'A' : '-', (cur & TRIESTA_FL_HIDDEN) ? 'H' : '-', (cur & TRIESTA_FL_SYSTEM) ? 'S' : '-', (cur & TRIESTA_FL_NODUMP) ? 'D' : '-', perm, path);
    }
    if (is_recursive && st.is_dir)
    {
        struct tin_dirent entries[128];
        int count = triesta_readdir(path, entries, 128);
        for (int i = 0; i < count; i++)
        {
            if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0)
                continue;
            char sub[256];
            cmd__join_path(sub, sizeof(sub), path, entries[i].name);
            if (apply_attrib(sub, add_mask, clear_mask, is_modifying, is_recursive) != 0)
                err = 1;
        }
    }
    return err;
}
int main(int argc, char **argv)
{
    u32 add_mask = 0;
    u32 clear_mask = 0;
    bool is_modifying = false;
    bool is_recursive = false;
    const char *targets[128];
    int ntargets = 0;
    for (int i = 1; i < argc; i++)
    {
        const char *a = argv[i];
        if (strcmp(a, "/?") == 0 || strcmp(a, "--help") == 0 || strcmp(a, "/h") == 0 || strcmp(a, "/help") == 0)
        {
            print_help();
            return 0;
        }
        // bare attrib -h prints help; attrib -h file clears hidden
        if (argc == 2 && strcmp(a, "-h") == 0)
        {
            print_help();
            return 0;
        }
        if (strcmp(a, "/s") == 0 || strcmp(a, "/S") == 0 || strcmp(a, "-r") == 0 || strcmp(a, "--recursive") == 0)
        {
            is_recursive = true;
            continue;
        }
        if ((a[0] == '+' || a[0] == '-') && a[1] != '\0')
        {
            bool is_ok = true;
            u32 tmp = 0;
            for (int j = 1; a[j]; j++)
            {
                u32 bit = fetch_flag_bit(a[j]);
                if (!bit)
                {
                    is_ok = false;
                    break;
                }
                tmp |= bit;
            }
            if (is_ok)
            {
                is_modifying = true;
                if (a[0] == '+')
                    add_mask |= tmp;
                else
                    clear_mask |= tmp;
                continue;
            }
        }
        if (ntargets < 128)
            targets[ntargets++] = a;
    }
    if (ntargets == 0)
    {
        struct tin_dirent entries[128];
        int count = triesta_readdir(".", entries, 128);
        if (count < 0)
        {
            printf("\033[31mattrib:\033[0m cannot list current directory: %s\n\n", strerror(errno));
            return 1;
        }
        int ret = 0;
        for (int i = 0; i < count; i++)
        {
            if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0)
                continue;
            if (apply_attrib(entries[i].name, add_mask, clear_mask, is_modifying, is_recursive) != 0)
                ret = 1;
        }
        return ret;
    }
    int ret = 0;
    for (int i = 0; i < ntargets; i++)
    {
        if (apply_attrib(targets[i], add_mask, clear_mask, is_modifying, is_recursive) != 0)
            ret = 1;
    }
    return ret;
}

// end