// rm.c
// last updated: 17/11/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
static int rm_target(const char *path, bool is_recursive, bool is_force)
{
    if (path[0] == '.' && (path[1] == '\0' || (path[1] == '.' && path[2] == '\0')))
    {
        printf("\033[31mrm (FATAL):\033[0m refusing to remove '.' or '..'\n\n");
        return 1;
    }
    struct stat st;
    if (stat(path, &st) != 0)
    {
        if (!is_force)
        {
            printf("\033[31mrm:\033[0m cannot remove '%s': %s.\n\n", path, strerror(errno));
            return 1;
        }
        return 0;
    }
    if (st.is_dir)
    {
        if (!is_recursive)
        {
            printf("rm: cannot remove '%s': is a directory (use -r or /s)\n\n", path);
            return 1;
        }
        struct tin_dirent entries[64];
        int count = triesta_readdir(path, entries, 64);
        if (count >= 0)
        {
            for (int i = 0; i < count; i++)
            {
                if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0)
                    continue;
                char subpath[256];
                int plen = (int)strlen(path);
                bool need_slash = (plen > 0 && path[plen - 1] != '/' && path[plen - 1] != '\\'); snprintf(subpath, sizeof(subpath), "%s%s%s", path, need_slash ? "/" : "", entries[i].name); rm_target(subpath, is_recursive, is_force); } }
        // in this OS filesystem, unlink removes files and directories
        if (unlink(path) != 0 && !is_force)
        {
            printf("\033[31mrm:\033[0m failed to remove directory '%s': %s.\n\n", path, strerror(errno));
            return 1;
        }
        return 0;
    }
    if (unlink(path) != 0 && !is_force)
    {
        printf("\033[31mrm:\033[0m failed to delete '%s': %s.\n\n", path, strerror(errno));
        return 1;
    }
    return 0;
}
int main(int argc, char **argv)
{
    bool is_recursive = false;
    bool is_force = false;
    int targets_cnt = 0;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "-R") == 0 || strcmp(argv[i], "/s") == 0 || strcmp(argv[i], "/S") == 0 || strcmp(argv[i], "/r") == 0 || strcmp(argv[i], "/R") == 0)
            is_recursive = true;
        else if (strcmp(argv[i], "-f") == 0 || strcmp(argv[i], "/f") == 0 || strcmp(argv[i], "/F") == 0)
            is_force = true;
        else if (strcmp(argv[i], "/?") == 0 || strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "/h") == 0 || strcmp(argv[i], "/help") == 0)
        {
            printf("usage: rm [options] <file | dir> [targets...]\n\n");
            printf("Options:\n");
            printf("  -r, /s, /r      Remove directories and contents recursively\n");
            printf("  -f, /f          Ignore nonexistent files, never prompt\n");
            printf("  -h, /?, --help  Show this help message\n\n");
            return 0;
        }
        else
            targets_cnt++;
    }
    if (targets_cnt == 0)
    {
        printf("Usage: rm [-r | /s] [-f | /f] <file | dir> [targets...]\n\n");
        printf("remove files or directories from the file system.\n\n");
        return 1;
    }
    int ret = 0;
    for (int i = 1; i < argc; i++)
    {
        if (argv[i][0] == '-' || argv[i][0] == '/')
        {
            if (strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "-R") == 0 || strcmp(argv[i], "/s") == 0 || strcmp(argv[i], "/S") == 0 || strcmp(argv[i], "/r") == 0 || strcmp(argv[i], "/R") == 0 || strcmp(argv[i], "-f") == 0 || strcmp(argv[i], "/f") == 0 || strcmp(argv[i], "/F") == 0)
                continue;
        }
        // support comma-separated targets if passed (e.g. del file1,file2)
        char arg_buf[256];
        int ai = 0;
        const char *p = argv[i];
        while (*p)
        {
            if (*p == ',')
            {
                arg_buf[ai] = '\0';
                if (ai > 0 && rm_target(arg_buf, is_recursive, is_force) != 0)
                    ret = 1;
                ai = 0;
                p++;
            }
            else
            {
                if (ai < 255)
                    arg_buf[ai++] = *p;
                p++;
            }
        }
        arg_buf[ai] = '\0';
        if (ai > 0 && rm_target(arg_buf, is_recursive, is_force) != 0)
            ret = 1;
    }
    return ret;
}

// end