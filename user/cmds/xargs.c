// xargs.c
// last updated: 29/11/2026
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static int run_batch(char **argv, bool is_trace)
{
    if (is_trace)
    {
        for (int i = 0; argv[i]; i++)
            fprintf(stderr, "%s%s", (i > 0) ? " " : "", argv[i]);
        fprintf(stderr, "\n");
    }
    int pid = fork();
    if (pid < 0)
        return 125;
    if (pid == 0)
    {
        execvp(argv[0], argv);
        _exit((errno == ENOENT) ? 127 : 126);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    if (WIFEXITED(st))
        return WEXITSTATUS(st);
    return 125;
}
static char *str_replace_all(const char *src, const char *needle, const char *repl)
{
    usize nlen = strlen(needle);
    usize rlen = strlen(repl);
    if (nlen == 0)
        return strdup(src);
    usize cap = strlen(src) + rlen * 4 + 32;
    char *out = (char *)malloc(cap);
    if (!out)
        return strdup(src);
    usize o = 0;
    const char *p = src;
    while (*p)
    {
        const char *hit = strstr(p, needle);
        if (!hit)
        {
            usize rem = strlen(p);
            if (o + rem + 1 > cap)
            {
                cap = o + rem + 32;
                out = (char *)realloc(out, cap);
            }
            memcpy(out + o, p, rem);
            o += rem;
            break;
        }
        usize pre = (usize)(hit - p);
        if (o + pre + rlen + 1 > cap)
        {
            cap = (o + pre + rlen + 32) * 2;
            out = (char *)realloc(out, cap);
        }
        memcpy(out + o, p, pre);
        o += pre;
        memcpy(out + o, repl, rlen);
        o += rlen;
        p = hit + nlen;
    }
    out[o] = '\0';
    return out;
}
static char *read_item(bool is_zero, bool is_line)
{
    usize cap = 128;
    usize len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf)
        return NULL;
    int ch;
    if (is_zero)
    {
        while ((ch = getchar()) != EOF && ch != '\0')
        {
            if (len + 2 >= cap)
            {
                cap *= 2;
                buf = (char *)realloc(buf, cap);
            }
            buf[len++] = (char)ch;
        }
        if (ch == EOF && len == 0)
        {
            free(buf);
            return NULL;
        }
        buf[len] = '\0';
        return buf;
    }
    if (is_line)
    {
        while ((ch = getchar()) != EOF && (ch == '\n' || ch == '\r'))
            ;
        if (ch == EOF)
        {
            free(buf);
            return NULL;
        }
        do
        {
            if (ch == '\r')
                continue;
            if (len + 2 >= cap)
            {
                cap *= 2;
                buf = (char *)realloc(buf, cap);
            }
            buf[len++] = (char)ch;
        } while ((ch = getchar()) != EOF && ch != '\n');
        buf[len] = '\0';
        return buf;
    }
    while ((ch = getchar()) != EOF && isspace(ch))
        ;
    if (ch == EOF)
    {
        free(buf);
        return NULL;
    }
    char q = 0;
    while (ch != EOF)
    {
        if (q == 0 && isspace(ch))
            break;
        if (q == 0 && (ch == '\'' || ch == '"'))
        {
            q = (char)ch;
            ch = getchar();
            continue;
        }
        if (q != 0 && ch == q)
        {
            q = 0;
            ch = getchar();
            continue;
        }
        if (q == 0 && ch == '\\')
        {
            ch = getchar();
            if (ch == EOF)
                break;
        }
        if (len + 2 >= cap)
        {
            cap *= 2;
            buf = (char *)realloc(buf, cap);
        }
        buf[len++] = (char)ch;
        ch = getchar();
    }
    buf[len] = '\0';
    return buf;
}
int main(int argc, char **argv)
{
    bool is_zero = false;
    bool is_no_empty = false;
    bool is_trace = false;
    int max_args = 256;
    const char *repl_str = NULL;
    int cmd_start = argc;
    for (int i = 1; i < argc; i++)
    {
        const char *a = argv[i];
        if (strcmp(a, "--") == 0)
        {
            cmd_start = i + 1;
            break;
        }
        if (is_help_flag(a))
        {
            static const char *const usage[] = {"xargs [-0] [-n max] [-I repl] [-r] [-t] [cmd [args...]]"};
            static const struct cmd_opt_doc opts[] = {
                {"-0", "items are separated by NUL"},
                {"-n <max>", "use at most max arguments per command"},
                {"-I <repl>", "replace occurrences of repl in command args"},
                {"-r", "do not run command if input is empty"},
                {"-t", "print commands before executing"}};
            static const struct cmd_help_spec spec = {"xargs", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (a[0] == '-' && a[1] != '\0' && a[1] != '-')
        {
            for (int k = 1; a[k]; k++)
            {
                if (a[k] == '0')
                    is_zero = true;
                else if (a[k] == 'r')
                    is_no_empty = true;
                else if (a[k] == 't')
                    is_trace = true;
                else if (a[k] == 'n')
                {
                    const char *v = a[k + 1] ? (a + k + 1) : ((i + 1 < argc) ? argv[++i] : NULL);
                    if (v)
                        max_args = atoi(v);
                    if (max_args < 1)
                        max_args = 1;
                    break;
                }
                else if (a[k] == 'I')
                {
                    repl_str = a[k + 1] ? (a + k + 1) : ((i + 1 < argc) ? argv[++i] : NULL);
                    max_args = 1;
                    break;
                }
                else if (a[k] == 'P' || a[k] == 's' || a[k] == 'L')
                {
                    if (!a[k + 1] && i + 1 < argc)
                        i++;
                    break;
                }
            }
            continue;
        }
        cmd_start = i;
        break;
    }
    char *default_cmd[1] = {(char *)"echo"};
    char **base_argv = (cmd_start < argc) ? (argv + cmd_start) : default_cmd;
    int base_argc = (cmd_start < argc) ? (argc - cmd_start) : 1;
    int worst_rc = 0;
    int total_items = 0;
    if (repl_str)
    {
        char *item;
        while ((item = read_item(is_zero, !is_zero)) != NULL)
        {
            total_items++;
            char **call = (char **)malloc((usize)(base_argc + 1) * sizeof(char *));
            for (int k = 0; k < base_argc; k++)
                call[k] = str_replace_all(base_argv[k], repl_str, item);
            call[base_argc] = NULL;
            int rc = run_batch(call, is_trace);
            if (rc > worst_rc)
                worst_rc = rc;
            for (int k = 0; k < base_argc; k++)
                free(call[k]);
            free(call);
            free(item);
        }
        return worst_rc;
    }
    char **batch = (char **)malloc((usize)(base_argc + max_args + 2) * sizeof(char *));
    if (!batch)
        return 1;
    for (;;)
    {
        int n = 0;
        for (int k = 0; k < base_argc; k++)
            batch[k] = base_argv[k];
        while (n < max_args)
        {
            char *it = read_item(is_zero, false);
            if (!it)
                break;
            batch[base_argc + n] = it;
            n++;
            total_items++;
        }
        if (n == 0)
            break;
        batch[base_argc + n] = NULL;
        int rc = run_batch(batch, is_trace);
        if (rc > worst_rc)
            worst_rc = rc;
        for (int k = 0; k < n; k++)
            free(batch[base_argc + k]);
        if (n < max_args)
            break;
    }
    if (total_items == 0 && !is_no_empty)
    {
        for (int k = 0; k < base_argc; k++)
            batch[k] = base_argv[k];
        batch[base_argc] = NULL;
        worst_rc = run_batch(batch, is_trace);
    }
    free(batch);
    return worst_rc;
}

// end