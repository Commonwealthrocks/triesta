// ps.c
// last updated: 02/12/2026
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {
        "ps [options]",
        "tasklist [options]"};
    static const struct cmd_opt_doc opts[] = {
        {"-a, /a", "display all processes including kernel threads"},
        {"-u, /u <user>", "filter processes by specified username"},
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"ps", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    bool is_show_all = false;
    const char *filter_user = NULL;
    for (int i = 1; i < argc; i++)
    {
        if (is_help_flag(argv[i]))
        {
            print_help();
            return 0;
        }
        if (strcmp(argv[i], "-a") == 0 || cmd__match_slash_ci(argv[i], "a"))
            is_show_all = true;
        else if ((strcmp(argv[i], "-u") == 0 || cmd__match_slash_ci(argv[i], "u")) && i + 1 < argc)
            filter_user = argv[++i];
    }
    int fd = open("/System/Process/tasks", O_RDONLY);
    if (fd < 0)
    {
        cmd__err("ps", "could not access /System/Process/tasks filesystem");
        return 1;
    }
    char buf[4096];
    int bytes = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (bytes <= 0)
    {
        cmd__info("ps", "no active tasks found");
        return 0;
    }
    buf[bytes] = '\0';
    printf(" PID   PPID  USER      STATE     RING  COMMAND\n");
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
    printf("\n");
    return 0;
}

// end