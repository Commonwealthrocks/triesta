// echo.c
// last updated: 04/12/2026
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
static void echo_print_escaped(const char *s)
{
    for (int i = 0; s[i]; i++)
    {
        if (s[i] == '\\' && s[i + 1])
        {
            i++;
            if (s[i] == 'n')
                putchar('\n');
            else if (s[i] == 't')
                putchar('\t');
            else if (s[i] == 'r')
                putchar('\r');
            else if (s[i] == '\\')
                putchar('\\');
            else
            {
                putchar('\\');
                putchar(s[i]);
            }
        }
        else
        {
            putchar(s[i]);
        }
    }
}
int main(int argc, char **argv)
{
    bool no_nl = false;
    bool interpret_esc = false;
    int start = 1;
    while (start < argc && argv[start][0] == '-' && argv[start][1] != '\0')
    {
        bool ok = true;
        bool nn = no_nl;
        bool ie = interpret_esc;
        for (int j = 1; argv[start][j]; j++)
        {
            if (argv[start][j] == 'n')
                nn = true;
            else if (argv[start][j] == 'e')
                ie = true;
            else if (argv[start][j] == 'E')
                ie = false;
            else
            {
                ok = false;
                break;
            }
        }
        if (!ok)
            break;
        no_nl = nn;
        interpret_esc = ie;
        start++;
    }
    for (int i = start; i < argc; i++)
    {
        if (i > start)
            putchar(' ');
        if (interpret_esc)
            echo_print_escaped(argv[i]);
        else
            fputs(argv[i], stdout);
    }
    if (!no_nl)
        putchar('\n');
    return 0;
}

// end