// mkdir.c
// last updated: 17/11/2026
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
static bool has_illegal_chars(const char *path)
{
    // skip optional drive letter prefix (e.g. C:)
    const char *p = path;
    if (((p[0] >= 'a' && p[0] <= 'z') || (p[0] >= 'A' && p[0] <= 'Z')) && p[1] == ':')
        p += 2;
    while (*p)
    {
        u8 c = (u8)*p;
        if (c < 32)
            return true;
        if (c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' || c == ':')
            return true;
        p++;
    }
    return false;
}
static int mk_parents(const char *path)
{
    char tmp[256];
    usize len = strlen(path);
    if (len >= sizeof(tmp))
        return -err_nametoolong;
    strcpy(tmp, path);
    for (usize i = 1; i < len; i++)
    {
        if (tmp[i] == '/' || tmp[i] == '\\')
        {
            char saved = tmp[i];
            tmp[i] = '\0';
            mkdir(tmp, 0755);
            tmp[i] = saved;
            } } return mkdir(tmp, 0755); } int main(int argc, char **argv) { bool is_parents = false; const char *dirs[128]; int num_dirs = 0; for (int i = 1; i < argc; i++) { if (strcmp(argv[i], "-p") == 0 || strcmp(argv[i], "/p") == 0 || strcmp(argv[i], "/P") == 0) { is_parents = true;
            } else if (strcmp(argv[i], "/?") == 0 || strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "/h") == 0 || strcmp(argv[i], "/help") == 0) { printf("usage: mkdir [options] <directory> [dirs...]\n\n");
            printf("Options:\n");
            printf("  -p, /p          Create intermediate parent directories as needed\n");
            printf("  -h, /?, --help  Show this help message\n\n");
            return 0;
            } else if (num_dirs < 128) { dirs[num_dirs++] = argv[i];
            } } if (num_dirs == 0) { printf("Usage: mkdir [-p | /p] <directory> [dirs...]\n"); printf("create the directory(ies), if they do not already exist.\n\n"); return 1; } int ret = 0; for (int i = 0; i < num_dirs; i++) { if (has_illegal_chars(dirs[i])) { printf("\033[31mmkdir:\033[0m A directory name cannot contain any of the following characters:\n");
            printf("   \/ : * ? \" < > |\n\n");
            ret = 1;
            continue;
            } int err = is_parents ? mk_parents(dirs[i]) : mkdir(dirs[i], 0755); if (err != 0) { int saved_err = errno;
            struct stat st;
            if (is_parents && stat(dirs[i], &st) == 0 && st.is_dir) { continue; } printf("\033[31mmkdir:\033[0m cannot create directory '%s': %s.\n\n", dirs[i], strerror(saved_err));
            ret = 1;
            } } return ret;
        }

// end