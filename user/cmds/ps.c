// ps.c
// last updated: 17/11/2026
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
static void print_help(void)
{
    printf("Usage: ps [options]\n");
    printf("       tasklist [options]\n");
    printf("display currently running processes and system tasks.\n\n");
    printf("Options:\n");
    printf("  -a, /a        display all processes including kernel threads\n");
    printf("  -u, /u USER   filter processes by specified username\n");
    printf("  -h, /?        display this help message\n\n");
}
int main(int argc, char **argv)
{
    bool is_show_all = false;
    const char *filter_user = NULL;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "/?") == 0 || strcmp(argv[i], "--help") == 0)
        {
            print_help();
            return 0;
        }
        if (strcmp(argv[i], "-a") == 0 || strcmp(argv[i], "/a") == 0)
            is_show_all = true;
        else if ((strcmp(argv[i], "-u") == 0 || strcmp(argv[i], "/u") == 0) && i + 1 < argc)
            filter_user = argv[++i];
    }
    int fd = open("/System/Process/tasks", O_RDONLY);
    if (fd < 0)
    {
        printf("\033[31mps:\033[0m could not access /System/Process/tasks filesystem.\n\n");
        return 1;
    }
    char buf[4096];
    int bytes = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (bytes <= 0)
    {
        printf("ps: no active tasks found.\n\n");
        return 0;
    }
    buf[bytes] = '\0';
    printf("\n PID   PPID  USER      STATE     RING  COMMAND\n");
    printf(" ----  ----  --------  --------  ----  ------------------\n");
    char *line = buf;
    int line_num = 0;
    while (*line)
    {
        char *eol = strchr(line, '\n');
        if (eol)
            *eol = '\0';
        line_num++;
        // skip procfs raw header lines (lines 1 and 2)
        if (line_num > 2 && line[0] != '\0')
        {
            bool is_kthread = (strstr(line, "R0") != NULL || strstr(line, "[") != NULL);
            bool is_match = true;
            if (!is_show_all && is_kthread)
            {
                if (!filter_user || strcmp(filter_user, "root") != 0)
                    is_match = false;
            }
            if (filter_user && is_match && !strstr(line, filter_user))
                is_match = false;
            if (is_match)
                printf(" %s\n", line);
        }
        if (!eol)
            break;
        line = eol + 1;
    }
    printf("\n\n");
    return 0;
}

// end