// history.c
// last updated: 17/11/2026
#include "shell.h"
char shell_history__[HISTORY_MAX][1024];
int shell_history_cnt__ = 0;
int shell_last_exit__ = 0;
void hist__add(const char *line)
{
    if (!line || !line[0])
        return;
    if (shell_history_cnt__ > 0 &&
        strcmp(shell_history__[(shell_history_cnt__ - 1) % HISTORY_MAX], line) == 0)
        return;
    int len = (int)strlen(line);
    if (len >= 1023)
        len = 1023;
    int slot = shell_history_cnt__ % HISTORY_MAX;
    for (int i = 0; i < len; i++)
        shell_history__[slot][i] = line[i];
    shell_history__[slot][len] = '\0';
    shell_history_cnt__++;
}
const char *hist__fetch(int idx)
{
    if (idx < 0 || idx >= shell_history_cnt__)
        return "";
    return shell_history__[idx % HISTORY_MAX];
}

// end