// builtins.c
// last updated: 27/12/2026
#include "shell.h"
#include <ctype.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#define DIR_STACK_MAX 256
static char *dir_stack__[DIR_STACK_MAX];
static int dir_stack_cnt__ = 0;
static int builtin__chdir(const char *target)
{
    char old_cwd[PATH_MAX];
    bool has_old = (getcwd(old_cwd, sizeof(old_cwd)) != NULL);
    if (chdir(target) != 0)
    {
        int saved_err = errno;
        if (is_shell_interactive__ && saved_err == ENOENT)
        {
            char resolved[PATH_MAX];
            int rrc = shell__resolve_ci_dir(target, resolved, sizeof(resolved));
            if (rrc == 0 && chdir(resolved) == 0)
            {
                if (has_old)
                    setenv("OLDPWD", old_cwd, 1);
                shell__sync_cwd();
                return 0;
            }
            if (rrc == 1)
            {
                fprintf(stderr, "cd: %s: ambiguous case match\n", target);
                return 1;
            }
        }
        fprintf(stderr, "cd: %s: %s\n", target, strerror(saved_err));
        return 1;
    }
    if (has_old)
        setenv("OLDPWD", old_cwd, 1);
    shell__sync_cwd();
    return 0;
}
static bool is_ident_start(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}
static bool builtin__set_env_assign(char *arg)
{
    char *eq = strchr(arg, '=');
    if (!eq)
        return true;
    *eq = '\0';
    char *val = eq + 1;
    if (val[0] == '"')
    {
        val++;
        int vlen = (int)strlen(val);
        if (vlen > 0 && val[vlen - 1] == '"')
            val[vlen - 1] = '\0';
    }
    bool handled = false;
    bool ok = shell__apply_policy_var(arg, val, &handled);
    if (handled)
        return ok;
    if (shell__is_readonly(arg))
    {
        fprintf(stderr, "sh: %s: is read only\n", arg);
        return false;
    }
    setenv(arg, val, 1);
    if (strcmp(arg, "OPTIND") == 0)
        shell__reset_getopts();
    return true;
}
static bool is_drive_switch_cmd(const char *s, char *out_canon, usize cap)
{
    if (!s || !out_canon || cap < 4)
        return false;
    usize len = strlen(s);
    if (len < 2 || len > 10 || s[len - 1] != ':')
        return false;
    if (len == 2 && ((s[0] >= 'a' && s[0] <= 'z') || (s[0] >= 'A' && s[0] <= 'Z')))
    {
        char d = (s[0] >= 'a' && s[0] <= 'z') ? (char)(s[0] - 32) : s[0];
        out_canon[0] = d;
        out_canon[1] = ':';
        out_canon[2] = '\0';
        return true;
    }
    if (s[0] == '_' && s[1] >= '2' && s[1] <= '9')
    {
        usize i = 1;
        while (i < len - 2 && s[i] >= '0' && s[i] <= '9')
            i++;
        if (i == len - 2 && ((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z')))
        {
            for (usize k = 0; k < i; k++)
                out_canon[k] = s[k];
            out_canon[i] = (s[i] >= 'a' && s[i] <= 'z') ? (char)(s[i] - 32) : s[i];
            out_canon[i + 1] = ':';
            out_canon[i + 2] = '\0';
            return true;
        }
    }
    return false;
}
bool shell__try_builtin(char *input, int *out_exit_code)
{
    if (!input || !out_exit_code)
        return false;
    if (strcmp(input, "test") == 0 || has_prefix(input, "test ") || has_prefix(input, "test\t") ||
        strcmp(input, "[") == 0 || has_prefix(input, "[ ") || has_prefix(input, "[\t") ||
        strcmp(input, "printf") == 0 || has_prefix(input, "printf ") || has_prefix(input, "printf\t") ||
        strcmp(input, "getopts") == 0 || has_prefix(input, "getopts ") || has_prefix(input, "getopts\t") ||
        strcmp(input, "ulimit") == 0 || has_prefix(input, "ulimit ") || has_prefix(input, "ulimit\t"))
    {
        usize cap = strlen(input) + 16;
        char *abuf = (char *)malloc(cap);
        char **av = (char **)malloc(SHELL_MAX_ARGS * sizeof(char *));
        if (!abuf || !av)
        {
            free(abuf);
            free(av);
            *out_exit_code = 1;
            return true;
        }
        int ac = shell__split_argv(input, abuf, cap, av, SHELL_MAX_ARGS);
        int rc = 1;
        bool was_handled = is_shell_posix_builtin_done(ac, av, &rc);
        free(abuf);
        free(av);
        if (was_handled)
        {
            *out_exit_code = rc;
            return true;
        }
    }
    char drv_label[12];
    if (is_drive_switch_cmd(input, drv_label, sizeof(drv_label)))
    {
        char old_cwd[PATH_MAX];
        bool has_old = (getcwd(old_cwd, sizeof(old_cwd)) != NULL);
        char target[16];
        snprintf(target, sizeof(target), "%s/", drv_label);
        if (chdir(target) != 0)
        {
            fprintf(stderr, "cd: %s: drive not found\n", drv_label);
            *out_exit_code = 1;
        }
        else
        {
            if (has_old)
                setenv("OLDPWD", old_cwd, 1);
            shell__sync_cwd();
            *out_exit_code = 0;
        }
        return true;
    }
    if (has_prefix(input, "cls ") || has_prefix(input, "clear "))
    {
        const char *arg = input + (has_prefix(input, "clear ") ? 6 : 4);
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"cls", "clear"};
            static const struct cmd_opt_doc opts[] = {{"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"cls", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
    }
    if (strcmp(input, "cls") == 0 || strcmp(input, "clear") == 0)
    {
        printf("\033[H\033[2J\033[3J");
        fflush(stdout);
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "cd") == 0 || strcmp(input, "chdir") == 0)
    {
        const char *home = getenv("HOME");
        *out_exit_code = (home && home[0]) ? builtin__chdir(home) : 0;
        return true;
    }
    if (has_prefix(input, "cd ") || has_prefix(input, "chdir "))
    {
        char *path = input + (has_prefix(input, "chdir ") ? 6 : 3);
        while (*path == ' ')
            path++;
        if (is_help_flag(path))
        {
            static const char *const usage[] = {"cd [path | -]", "chdir [path | -]"};
            static const struct cmd_opt_doc opts[] = {
                {"-", "switch back to previous working directory"},
                {"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"cd", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        if (strcmp(path, "-") == 0)
        {
            const char *old = getenv("OLDPWD");
            if (!old || !old[0])
            {
                fprintf(stderr, "cd: OLDPWD not set\n\n");
                *out_exit_code = 1;
                return true;
            }
            char target_old[PATH_MAX];
            snprintf(target_old, sizeof(target_old), "%s", old);
            *out_exit_code = builtin__chdir(target_old);
            if (*out_exit_code == 0)
            {
                char now[PATH_MAX];
                if (cmd__fmt_cwd(now, sizeof(now)))
                    printf("%s\n", now);
                cmd__tty_gap();
            }
            return true;
        }
        if (path[0] == '"' || path[0] == '\'')
        {
            char q = path[0];
            path++;
            int plen = (int)strlen(path);
            if (plen > 0 && path[plen - 1] == q)
                path[plen - 1] = '\0';
        }
        char target_buf[PATH_MAX];
        if (path[0] == '~')
        {
            const char *home = getenv("HOME");
            if (!home || !*home)
                home = "/Users/Common";
            if (path[1] == '\0')
                snprintf(target_buf, sizeof(target_buf), "%s", home);
            else if (path[1] == '/')
                snprintf(target_buf, sizeof(target_buf), "%s%s", home, path + 1);
            else
                snprintf(target_buf, sizeof(target_buf), "%s", path);
            path = target_buf;
        }
        int plen = (int)strlen(path);
        while (plen > 1 && path[plen - 1] == '/')
        {
            if (plen == 3 && path[1] == ':')
                break;
            path[--plen] = '\0';
        }
        *out_exit_code = builtin__chdir(path);
        return true;
    }
    if (has_prefix(input, "exit ") || has_prefix(input, "quit "))
    {
        const char *arg = input + 5;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"exit [code]", "quit [code]"};
            static const struct cmd_opt_doc opts[] = {{"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"exit", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
    }
    if (strcmp(input, "return") == 0 || has_prefix(input, "return ") || has_prefix(input, "return\t"))
    {
        const char *arg = input + 6;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        int code = shell_last_exit__;
        if (*arg)
            code = (int)(strtol(arg, NULL, 10) & 0xFF);
        shell_func_returning__ = true;
        shell_func_retcode__ = code;
        *out_exit_code = code;
        return true;
    }
    if (has_prefix(input, "local "))
    {
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(SHELL_MAX_ARGS * sizeof(char *));
        if (abuf && av)
        {
            int ac = shell__split_argv(input + 6, abuf, SHELL_LINE_MAX, av, SHELL_MAX_ARGS);
            for (int k = 0; k < ac; k++)
            {
                if (strchr(av[k], '='))
                    builtin__set_env_assign(av[k]);
            }
        }
        free(abuf);
        free(av);
        *out_exit_code = 0;
        return true;
    }
    if ((strncmp(input, "exit", 4) == 0 && (input[4] == '\0' || input[4] == ' ' || input[4] == '\t')) || (strncmp(input, "quit", 4) == 0 && (input[4] == '\0' || input[4] == ' ' || input[4] == '\t')))
    {
        const char *arg = input + 4;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        int code = 0;
        if (*arg != '\0')
        {
            char *endp = NULL;
            long val = strtol(arg, &endp, 10);
            while (*endp == ' ' || *endp == '\t')
                endp++;
            if (*endp == '\0')
            {
                code = (int)(val & 0xFF);
            }
            else
            {
                fprintf(stderr, "sh: exit: %s: numeric argument required\n", arg);
                *out_exit_code = 2;
                return true;
            }
        }
        has_shell_exit__ = true;
        shell_exit_code__ = code;
        *out_exit_code = 999;
        return true;
    }
    if (strcmp(input, "poweroff") == 0 || strcmp(input, "shutdown") == 0 ||
        has_prefix(input, "poweroff ") ||
        has_prefix(input, "shutdown ") ||
        strcmp(input, "reboot") == 0 || has_prefix(input, "reboot "))
    {
        if (strstr(input, "-h") || strstr(input, "--help"))
        {
            static const char *const usage[] = {"shutdown [options]"};
            static const struct cmd_opt_doc opts[] = {
                {"-s, --poweroff", "power off the system"},
                {"-r, --reboot", "reboot the system"},
                {"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"shutdown", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        bool is_reboot = has_prefix(input, "reboot") || strstr(input, "-r") != NULL;
        printf(is_reboot ? "restarting TriestaOS...\n" : "shutting down TriestaOS...\n");
        if (cmd__request_power_state(is_reboot) < 0)
        {
            fprintf(stderr, "%s: access is denied.\n\n", is_reboot ? "reboot" : "shutdown");
            *out_exit_code = 1;
            return true;
        }
        *out_exit_code = 999;
        return true;
    }
    if (strcmp(input, "null") == 0 || strcmp(input, "true") == 0 || has_prefix(input, "true ") ||
        strcmp(input, ":") == 0 || has_prefix(input, ": "))
    {
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "false") == 0 || has_prefix(input, "false "))
    {
        *out_exit_code = 1;
        return true;
    }
    if (strcmp(input, "break") == 0 || has_prefix(input, "break "))
    {
        shell_loop_ctrl__ = 1;
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "continue") == 0 || has_prefix(input, "continue "))
    {
        shell_loop_ctrl__ = 2;
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "shift") == 0 || has_prefix(input, "shift "))
    {
        int n = 1;
        if (has_prefix(input, "shift "))
            n = atoi(input + 6);
        if (n < 0 || n > shell_pos_argc__)
        {
            *out_exit_code = 1;
            return true;
        }
        shell_pos_argv__ += n;
        shell_pos_argc__ -= n;
        *out_exit_code = 0;
        return true;
    }
    if (has_prefix(input, "exec ") || has_prefix(input, "exec\t") || strcmp(input, "exec") == 0)
    {
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(SHELL_MAX_ARGS * sizeof(char *));
        if (!abuf || !av)
        {
            free(abuf);
            free(av);
            *out_exit_code = 1;
            return true;
        }
        int ac = shell__split_argv(input, abuf, SHELL_LINE_MAX, av, SHELL_MAX_ARGS);
        *out_exit_code = (ac > 1) ? shell__exec_replace(ac - 1, av + 1) : 0;
        free(abuf);
        free(av);
        return true;
    }
    if (has_prefix(input, "eval ") || has_prefix(input, "eval\t") || strcmp(input, "eval") == 0)
    {
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(SHELL_MAX_ARGS * sizeof(char *));
        char *joined = (char *)malloc(SHELL_LINE_MAX);
        if (!abuf || !av || !joined)
        {
            free(abuf);
            free(av);
            free(joined);
            *out_exit_code = 1;
            return true;
        }
        int ac = shell__split_argv(input, abuf, SHELL_LINE_MAX, av, SHELL_MAX_ARGS);
        int pos = 0;
        for (int i = 1; i < ac; i++)
        {
            if (i > 1 && pos < SHELL_LINE_MAX - 1)
                joined[pos++] = ' ';
            int l = (int)strlen(av[i]);
            if (pos + l >= SHELL_LINE_MAX)
                l = SHELL_LINE_MAX - 1 - pos;
            if (l > 0)
            {
                memcpy(joined + pos, av[i], (usize)l);
                pos += l;
            }
        }
        joined[pos] = '\0';
        *out_exit_code = (pos > 0) ? shell__exec_posix_block(joined) : 0;
        free(abuf);
        free(av);
        free(joined);
        return true;
    }
    if (has_prefix(input, "echo ") || strcmp(input, "echo") == 0)
    {
        if (strcmp(input, "echo") == 0)
        {
            putchar('\n');
            *out_exit_code = 0;
            return true;
        }
        char *arg_buf = (char *)malloc(SHELL_LINE_MAX);
        char **argv = (char **)malloc(SHELL_MAX_ARGS * sizeof(char *));
        if (!arg_buf || !argv)
        {
            free(arg_buf);
            free(argv);
            *out_exit_code = 1;
            return true;
        }
        int argc = shell__split_argv(input, arg_buf, SHELL_LINE_MAX, argv, SHELL_MAX_ARGS);
        bool no_nl = false;
        bool interp = false;
        int start = 1;
        while (start < argc && argv[start][0] == '-' && argv[start][1] != '\0')
        {
            bool valid = true;
            for (int k = 1; argv[start][k]; k++)
            {
                char c = argv[start][k];
                if (c != 'n' && c != 'e' && c != 'E')
                {
                    valid = false;
                    break;
                }
            }
            if (!valid)
                break;
            for (int k = 1; argv[start][k]; k++)
            {
                if (argv[start][k] == 'n')
                    no_nl = true;
                else if (argv[start][k] == 'e')
                    interp = true;
                else if (argv[start][k] == 'E')
                    interp = false;
            }
            start++;
        }
        for (int a = start; a < argc; a++)
        {
            if (a > start)
                putchar(' ');
            if (!interp)
            {
                fputs(argv[a], stdout);
            }
            else
            {
                for (const char *s = argv[a]; *s; s++)
                {
                    if (*s == '\\' && s[1])
                    {
                        s++;
                        if (*s == 'n')
                            putchar('\n');
                        else if (*s == 't')
                            putchar('\t');
                        else if (*s == 'r')
                            putchar('\r');
                        else if (*s == '\\')
                            putchar('\\');
                        else if (*s == 'c')
                        {
                            no_nl = true;
                            a = argc;
                            break;
                        }
                        else
                        {
                            putchar('\\');
                            putchar(*s);
                        }
                    }
                    else
                        putchar(*s);
                }
            }
        }
        if (!no_nl)
            putchar('\n');
        free(arg_buf);
        free(argv);
        *out_exit_code = 0;
        return true;
    }
    if (has_prefix(input, "export ") || strcmp(input, "export") == 0 ||
        has_prefix(input, "set ") || strcmp(input, "set") == 0)
    {
        bool is_export = has_prefix(input, "export");
        int prefix_len = is_export ? 6 : 3;
        if (input[prefix_len] == '\0')
        {
            for (char **e = environ; e && *e; e++)
                printf("%s%s\n", is_export ? "export " : "", *e);
            *out_exit_code = 0;
            return true;
        }
        char *arg = input + prefix_len + 1;
        while (*arg == ' ')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const export_usage[] = {"export [NAME=VALUE ...]"};
            static const char *const set_usage[] = {"set [-e | +e | NAME=VALUE]"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help", "display this help and exit"}};
            struct cmd_help_spec spec = {
                is_export ? "export" : "set",
                is_export ? export_usage : set_usage,
                1,
                opts,
                CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(SHELL_MAX_ARGS * sizeof(char *));
        int assign_rc = 0;
        if (abuf && av)
        {
            int ac = is_export ? shell__split_argv(arg, abuf, SHELL_LINE_MAX, av, SHELL_MAX_ARGS) : shell__split_ifs(arg, abuf, SHELL_LINE_MAX, av, SHELL_MAX_ARGS);
            for (int k = 0; k < ac; k++)
            {
                if (!is_export && strcmp(av[k], "--") == 0)
                {
                    shell__set_pos_args(ac - (k + 1), av + k + 1);
                    break;
                }
                if (!is_export && strcmp(av[k], "-") == 0)
                {
                    if (k + 1 < ac)
                        shell__set_pos_args(ac - (k + 1), av + k + 1);
                    break;
                }
                if (!is_export && (av[k][0] == '-' || av[k][0] == '+') && av[k][1] != '\0' && strchr(av[k], '=') == NULL)
                {
                    bool is_on = (av[k][0] == '-');
                    for (int c = 1; av[k][c]; c++)
                    {
                        char f = av[k][c];
                        if (f == 'e')
                            shell_errexit__ = is_on;
                        else if (f == 'u')
                            is_shell_nounset__ = is_on;
                        else if (f == 'x')
                            is_shell_xtrace__ = is_on;
                        else if (f == 'f')
                            is_shell_noglob__ = is_on;
                        else if (f == 'o')
                        {
                            const char *opt = NULL;
                            if (av[k][c + 1] != '\0')
                                opt = av[k] + c + 1;
                            else if (k + 1 < ac)
                                opt = av[++k];
                            if (!opt)
                                shell__print_opts(!is_on);
                            else if (!shell__set_opt_by_name(opt, is_on))
                            {
                                fprintf(stderr, "sh: set: invalid option name: %s\n", opt);
                                assign_rc = 1;
                            }
                            break;
                        }
                    }
                    continue;
                }
                else if (is_export && is_ident_start(av[k][0]) && strchr(av[k], '=') != NULL)
                {
                    if (!builtin__set_env_assign(av[k]))
                        assign_rc = 1;
                }
                else if (!is_export)
                {
                    shell__set_pos_args(ac - k, av + k);
                    break;
                }
            }
        }
        free(abuf);
        free(av);
        *out_exit_code = assign_rc;
        return true;
    }
    if (strcmp(input, "readonly") == 0 || has_prefix(input, "readonly "))
    {
        char *arg = (strcmp(input, "readonly") == 0) ? (char *)"" : input + 9;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (*arg == '\0' || strcmp(arg, "-p") == 0)
        {
            shell__print_readonly();
            *out_exit_code = 0;
            return true;
        }
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(SHELL_MAX_ARGS * sizeof(char *));
        int ro_rc = 0;
        if (abuf && av)
        {
            int ac = shell__split_argv(arg, abuf, SHELL_LINE_MAX, av, SHELL_MAX_ARGS);
            for (int k = 0; k < ac; k++)
            {
                if (strcmp(av[k], "--") == 0 || strcmp(av[k], "-p") == 0)
                    continue;
                char *eq = strchr(av[k], '=');
                if (eq)
                {
                    char vname[SHELL_VARNAME_MAX];
                    usize nlen = (usize)(eq - av[k]);
                    if (nlen >= sizeof(vname))
                        nlen = sizeof(vname) - 1;
                    memcpy(vname, av[k], nlen);
                    vname[nlen] = '\0';
                    if (!builtin__set_env_assign(av[k]))
                        ro_rc = 1;
                    else
                        shell__mark_readonly(vname);
                }
                else
                    shell__mark_readonly(av[k]);
            }
        }
        free(abuf);
        free(av);
        *out_exit_code = ro_rc;
        return true;
    }
    if (strcmp(input, "trap") == 0 || has_prefix(input, "trap "))
    {
        char *arg = (strcmp(input, "trap") == 0) ? (char *)"" : input + 5;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (*arg == '\0')
        {
            shell__print_traps();
            *out_exit_code = 0;
            return true;
        }
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(SHELL_MAX_ARGS * sizeof(char *));
        int trap_rc = 0;
        if (abuf && av)
        {
            int ac = shell__split_argv(arg, abuf, SHELL_LINE_MAX, av, SHELL_MAX_ARGS);
            int idx = 0;
            if (idx < ac && strcmp(av[idx], "--") == 0)
                idx++;
            if (idx >= ac)
            {
                free(abuf);
                free(av);
                *out_exit_code = 0;
                return true;
            }
            bool is_reset = (strcmp(av[idx], "-") == 0);
            const char *action = is_reset ? NULL : av[idx];
            int sig_start = idx + 1;
            if (sig_start >= ac && shell__parse_trap_sig(av[idx]) >= 0)
            {
                is_reset = true;
                action = NULL;
                sig_start = idx;
            }
            for (int k = sig_start; k < ac; k++)
            {
                int sig = shell__parse_trap_sig(av[k]);
                if (sig < 0)
                {
                    trap_rc = 1;
                    continue;
                }
                shell__set_trap(sig, action, is_reset);
            }
        }
        free(abuf);
        free(av);
        *out_exit_code = trap_rc;
        return true;
    }
    if (strcmp(input, "read") == 0 || has_prefix(input, "read "))
    {
        char *arg = (strcmp(input, "read") == 0) ? (char *)"" : input + 5;
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(SHELL_MAX_ARGS * sizeof(char *));
        char *line = (char *)malloc(SHELL_LINE_MAX);
        if (!abuf || !av || !line)
        {
            free(abuf);
            free(av);
            free(line);
            *out_exit_code = 1;
            return true;
        }
        int ac = shell__split_argv(arg, abuf, SHELL_LINE_MAX, av, SHELL_MAX_ARGS);
        bool raw_mode = false;
        const char *prompt = NULL;
        int var_start = 0;
        while (var_start < ac && av[var_start][0] == '-' && av[var_start][1] != '\0')
        {
            if (strcmp(av[var_start], "--") == 0)
            {
                var_start++;
                break;
            }
            if (strcmp(av[var_start], "-r") == 0)
                raw_mode = true;
            else if (strcmp(av[var_start], "-p") == 0 && var_start + 1 < ac)
                prompt = av[++var_start];
            var_start++;
        }
        if (prompt && isatty(0))
        {
            fputs(prompt, stderr);
            fflush(stderr);
        }
        int lpos = 0;
        bool got_any = false;
        for (;;)
        {
            char ch = 0;
            int n = read(0, &ch, 1);
            if (n <= 0)
                break;
            got_any = true;
            if (ch == '\r')
                continue;
            if (ch == '\n')
                break;
            if (!raw_mode && ch == '\\')
            {
                char nx = 0;
                int n2 = read(0, &nx, 1);
                if (n2 <= 0)
                    break;
                if (nx == '\n')
                    continue;
                if (lpos < SHELL_LINE_MAX - 1)
                    line[lpos++] = nx;
                continue;
            }
            if (lpos < SHELL_LINE_MAX - 1)
                line[lpos++] = ch;
        }
        line[lpos] = '\0';
        const char *ifs = getenv("IFS");
        if (!ifs)
            ifs = " \t\n";
        int nvars = ac - var_start;
        char *def_vars[1] = {(char *)"REPLY"};
        char **vars = (nvars > 0) ? (av + var_start) : def_vars;
        if (nvars <= 0)
            nvars = 1;
        char *p = line;
        for (int vi = 0; vi < nvars; vi++)
        {
            while (*p && (*p == ' ' || *p == '\t') && strchr(ifs, *p) != NULL)
                p++;
            if (vi == nvars - 1)
            {
                int elen = (int)strlen(p);
                while (elen > 0 && (p[elen - 1] == ' ' || p[elen - 1] == '\t') && strchr(ifs, p[elen - 1]) != NULL)
                    p[--elen] = '\0';
                if (!shell__is_readonly(vars[vi]))
                    setenv(vars[vi], p, 1);
                break;
            }
            char *start = p;
            while (*p && strchr(ifs, *p) == NULL)
                p++;
            char saved = *p;
            *p = '\0';
            if (!shell__is_readonly(vars[vi]))
                setenv(vars[vi], start, 1);
            if (saved)
                p++;
        }
        free(abuf);
        free(av);
        free(line);
        *out_exit_code = got_any ? 0 : 1;
        return true;
    }
    if (has_prefix(input, "command ") || has_prefix(input, "type "))
    {
        bool is_type = has_prefix(input, "type ");
        char *arg = input + (is_type ? 5 : 8);
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(SHELL_MAX_ARGS * sizeof(char *));
        if (!abuf || !av)
        {
            free(abuf);
            free(av);
            *out_exit_code = 1;
            return true;
        }
        int ac = shell__split_argv(arg, abuf, SHELL_LINE_MAX, av, SHELL_MAX_ARGS);
        bool opt_v = is_type;
        bool opt_V = is_type;
        int idx = 0;
        if (!is_type)
        {
            while (idx < ac && av[idx][0] == '-' && av[idx][1] != '\0')
            {
                if (strcmp(av[idx], "--") == 0)
                {
                    idx++;
                    break;
                }
                for (int c = 1; av[idx][c]; c++)
                {
                    if (av[idx][c] == 'v')
                        opt_v = true;
                    else if (av[idx][c] == 'V')
                        opt_V = true;
                }
                idx++;
            }
        }
        if (idx >= ac)
        {
            free(abuf);
            free(av);
            *out_exit_code = 0;
            return true;
        }
        if (opt_v || opt_V)
        {
            int rc = 0;
            for (int k = idx; k < ac; k++)
            {
                const char *nm = av[k];
                char resolved[PATH_MAX];
                if (shell__is_builtin_name(nm))
                {
                    if (opt_V)
                        printf("%s is a shell builtin\n", nm);
                    else
                        printf("%s\n", nm);
                }
                else if (shell__is_func_defined(nm))
                {
                    if (opt_V)
                        printf("%s is a shell function\n", nm);
                    else
                        printf("%s\n", nm);
                }
                else if (shell__resolve_exec_path(nm, resolved, sizeof(resolved)))
                {
                    if (opt_V)
                        printf("%s is %s\n", nm, resolved);
                    else
                        printf("%s\n", resolved);
                }
                else
                {
                    if (opt_V)
                        fprintf(stderr, "%s: not found\n", nm);
                    rc = 127;
                }
            }
            free(abuf);
            free(av);
            *out_exit_code = rc;
            return true;
        }
        int brc = 0;
        if (is_shell_posix_builtin_done(ac - idx, av + idx, &brc))
        {
            free(abuf);
            free(av);
            *out_exit_code = brc;
            return true;
        }
        char *sub = (char *)malloc(SHELL_LINE_MAX);
        if (sub)
        {
            usize sp = 0;
            sub[0] = '\0';
            for (int k = idx; k < ac; k++)
            {
                if (k > idx && sp + 1 < SHELL_LINE_MAX)
                    sub[sp++] = ' ';
                usize al = strlen(av[k]);
                if (sp + al + 1 < SHELL_LINE_MAX)
                {
                    memcpy(sub + sp, av[k], al);
                    sp += al;
                }
            }
            sub[sp] = '\0';
            int brc = 0;
            if (shell__is_builtin_name(av[idx]) && shell__try_builtin(sub, &brc))
                *out_exit_code = brc;
            else
                *out_exit_code = shell__exec_external(sub, false);
            free(sub);
        }
        else
            *out_exit_code = 1;
        free(abuf);
        free(av);
        return true;
    }
    if (strcmp(input, "env") == 0)
    {
        for (char **e = environ; e && *e; e++)
            printf("%s\n", *e);
        *out_exit_code = 0;
        return true;
    }
    if (has_prefix(input, "unset ") || strcmp(input, "unset") == 0)
    {
        char *arg = (strcmp(input, "unset") == 0) ? (char *)"-h" : input + 6;
        while (*arg == ' ')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"unset <NAME...>"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"unset", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(SHELL_MAX_ARGS * sizeof(char *));
        if (abuf && av)
        {
            int ac = shell__split_argv(arg, abuf, SHELL_LINE_MAX, av, SHELL_MAX_ARGS);
            for (int k = 0; k < ac; k++)
            {
                if (av[k][0] == '-')
                    continue;
                unsetenv(av[k]);
            }
        }
        free(abuf);
        free(av);
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "umask") == 0 || has_prefix(input, "umask "))
    {
        char *arg = (strcmp(input, "umask") == 0) ? (char *)"" : input + 5;
        while (*arg == ' ')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"umask [-p | -S] [mode]"};
            static const struct cmd_opt_doc opts[] = {
                {"-p", "display mask as reusable command"},
                {"-S", "display mask symbolically"},
                {"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"umask", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        if (*arg == '\0' || strcmp(arg, "-p") == 0)
        {
            mode_t cur = umask(0);
            umask(cur);
            printf(strcmp(arg, "-p") == 0 ? "umask %04o\n" : "%04o\n", (u32)cur);
            cmd__tty_gap();
            *out_exit_code = 0;
            return true;
        }
        if (strcmp(arg, "-S") == 0)
        {
            mode_t cur = umask(0);
            umask(cur);
            u32 allowed = (~cur) & 0777U;
            printf("u=%s%s%s,g=%s%s%s,o=%s%s%s\n",
                   (allowed & 0400) ? "r" : "",
                   (allowed & 0200) ? "w" : "",
                   (allowed & 0100) ? "x" : "",
                   (allowed & 0040) ? "r" : "",
                   (allowed & 0020) ? "w" : "",
                   (allowed & 0010) ? "x" : "",
                   (allowed & 0004) ? "r" : "",
                   (allowed & 0002) ? "w" : "",
                   (allowed & 0001) ? "x" : "");
            cmd__tty_gap();
            *out_exit_code = 0;
            return true;
        }
        char *end = NULL;
        long val = strtol(arg, &end, 8);
        if (!*arg || (end && *end != '\0') || val < 0 || val > 0777)
        {
            fprintf(stderr, "umask: invalid mode '%s'.\n\n", arg);
            *out_exit_code = 1;
            return true;
        }
        umask((mode_t)val);
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "jobs") == 0 || has_prefix(input, "jobs "))
    {
        int jflags = 0;
        if (has_prefix(input, "jobs "))
        {
            char *p = input + 5;
            while (*p)
            {
                while (*p == ' ' || *p == '\t')
                    p++;
                if (!*p)
                    break;
                if (strcmp(p, "-h") == 0 || strncmp(p, "-h ", 3) == 0 || strcmp(p, "--help") == 0 || strncmp(p, "--help ", 7) == 0)
                {
                    static const char *const usage[] = {"jobs [-l | -p] [-r | -s]"};
                    static const struct cmd_opt_doc opts[] = {
                        {"-l", "list PIDs and PGIDs in addition to normal information"},
                        {"-p", "list process IDs only"},
                        {"-r", "list only running jobs"},
                        {"-s", "list only stopped jobs"},
                        {"-h, --help", "display this help and exit"}};
                    static const struct cmd_help_spec spec = {"jobs", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
                    cmd__print_help(&spec);
                    *out_exit_code = 0;
                    return true;
                }
                if (*p == '-' && p[1] != '\0')
                {
                    p++;
                    while (*p && *p != ' ' && *p != '\t')
                    {
                        if (*p == 'l')
                            jflags |= JOBS_FLAG_LONG;
                        else if (*p == 'p')
                            jflags |= JOBS_FLAG_PIDS;
                        else if (*p == 'r')
                            jflags |= JOBS_FLAG_RUNNING;
                        else if (*p == 's')
                            jflags |= JOBS_FLAG_STOPPED;
                        p++;
                    }
                    continue;
                }
                while (*p && *p != ' ' && *p != '\t')
                    p++;
            }
        }
        jobs__poll_ex(true);
        jobs__list_ex(jflags);
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "wait") == 0 || has_prefix(input, "wait "))
    {
        if (strstr(input, "-h") || strstr(input, "--help"))
        {
            static const char *const usage[] = {"wait [%job | pid]"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"wait", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        int jid = 0;
        if (has_prefix(input, "wait "))
        {
            char *p = input + 5;
            while (*p == ' ')
                p++;
            if (*p == '%' && (p[1] == '+' || p[1] == '%' || p[1] == '\0'))
                jid = 0;
            else
                jid = (*p == '%') ? atoi(p + 1) : atoi(p);
        }
        *out_exit_code = jobs__wait(jid);
        return true;
    }
    if (strcmp(input, "fg") == 0 || has_prefix(input, "fg ") || strcmp(input, "bg") == 0 || has_prefix(input, "bg "))
    {
        bool is_bg = (input[0] == 'b');
        const char *name = is_bg ? "bg" : "fg";
        if (strstr(input, "-h") || strstr(input, "--help"))
        {
            const char *usage_s = is_bg ? "bg [%job | pid]" : "fg [%job | pid]";
            const char *const usage[] = {usage_s};
            static const struct cmd_opt_doc opts[] = {{"-h, --help", "display this help and exit"}};
            struct cmd_help_spec spec = {name, usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        int jid = 0;
        if (input[2] == ' ')
        {
            char *p = input + 3;
            while (*p == ' ')
                p++;
            if (*p == '%' && (p[1] == '+' || p[1] == '%' || p[1] == '\0'))
                jid = 0;
            else
                jid = (*p == '%') ? atoi(p + 1) : atoi(p);
        }
        *out_exit_code = is_bg ? jobs__bg(jid) : jobs__fg(jid);
        return true;
    }
    if (has_prefix(input, "kill ") && strchr(input, '%'))
    {
        char *p = input + 5;
        while (*p == ' ' || *p == '\t')
            p++;
        int sig = 15;
        if (strncmp(p, "-s ", 3) == 0 || strncmp(p, "-s\t", 3) == 0)
        {
            p += 3;
            while (*p == ' ' || *p == '\t')
                p++;
            char sbuf[16];
            int si = 0;
            while (*p && *p != ' ' && *p != '\t' && si < 15)
                sbuf[si++] = *p++;
            sbuf[si] = '\0';
            int parsed = shell__parse_trap_sig(sbuf);
            if (parsed >= 0)
                sig = parsed;
            while (*p == ' ' || *p == '\t')
                p++;
        }
        else if (*p == '-' && p[1] != '\0' && p[1] != '-')
        {
            p++;
            char sbuf[16];
            int si = 0;
            while (*p && *p != ' ' && *p != '\t' && si < 15)
                sbuf[si++] = *p++;
            sbuf[si] = '\0';
            int parsed = shell__parse_trap_sig(sbuf);
            if (parsed >= 0)
                sig = parsed;
            while (*p == ' ' || *p == '\t')
                p++;
        }
        if (strncmp(p, "--", 2) == 0 && (p[2] == ' ' || p[2] == '\t' || p[2] == '\0'))
        {
            p += 2;
            while (*p == ' ' || *p == '\t')
                p++;
        }
        int pid = jobs__resolve_pid(p);
        if (pid <= 0)
        {
            fprintf(stderr, "kill: %s: no such job.\n\n", p);
            *out_exit_code = 1;
            return true;
        }
        int ret = kill(-pid, sig);
        if (ret < 0)
            ret = kill(pid, sig);
        if (ret == 0)
        {
            printf("kill: signal %d sent to job %d\n\n", sig, pid);
            *out_exit_code = 0;
        }
        else
        {
            fprintf(stderr, "kill: failed signal %d for job %d.\n\n", sig, pid);
            *out_exit_code = 1;
        }
        return true;
    }
    if (strcmp(input, "history") == 0 || has_prefix(input, "history "))
    {
        char *arg = (strcmp(input, "history") == 0) ? (char *)"" : input + 8;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"history [options]"};
            static const struct cmd_opt_doc opts[] = {
                {"-c", "clear saved command history"},
                {"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"history", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        if (strcmp(arg, "-c") == 0)
        {
            hist__clear();
            *out_exit_code = 0;
            return true;
        }
        int start = (shell_history_cnt__ > HISTORY_MAX) ? (shell_history_cnt__ - HISTORY_MAX) : 0;
        for (int i = start; i < shell_history_cnt__; i++)
            printf("  %4d  %s\n", i + 1, hist__fetch(i));
        cmd__tty_gap();
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "alias") == 0 || has_prefix(input, "alias "))
    {
        char *arg = (strcmp(input, "alias") == 0) ? (char *)"" : input + 6;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"alias [name | name=value]"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"alias", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        if (*arg == '\0')
        {
            int acnt = alias__count();
            for (int i = 0; i < acnt; i++)
            {
                const char *an = NULL;
                const char *av = NULL;
                alias__entry(i, &an, &av);
                if (an && av)
                    printf("alias %s='%s'\n", an, av);
            }
            if (acnt > 0)
                cmd__tty_gap();
            *out_exit_code = 0;
            return true;
        }
        char *eq = strchr(arg, '=');
        if (!eq)
        {
            const char *v = alias__lookup(arg);
            if (!v)
            {
                fprintf(stderr, "alias: '%s': not found\n\n", arg);
                *out_exit_code = 1;
                return true;
            }
            printf("alias %s='%s'\n", arg, v);
            cmd__tty_gap();
            *out_exit_code = 0;
            return true;
        }
        *eq = '\0';
        char *val = eq + 1;
        int vlen = (int)strlen(val);
        if (vlen >= 2 && ((val[0] == '\'' && val[vlen - 1] == '\'') || (val[0] == '"' && val[vlen - 1] == '"')))
        {
            val[vlen - 1] = '\0';
            val++;
        }
        if (!alias__set(arg, val))
        {
            fprintf(stderr, "alias: cannot set '%s'\n\n", arg);
            *out_exit_code = 1;
            return true;
        }
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "unalias") == 0 || has_prefix(input, "unalias "))
    {
        char *arg = (strcmp(input, "unalias") == 0) ? (char *)"-h" : input + 8;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"unalias <name | -a>"};
            static const struct cmd_opt_doc opts[] = {
                {"-a", "remove all alias definitions"},
                {"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"unalias", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        if (strcmp(arg, "-a") == 0)
        {
            alias__unset_all();
            *out_exit_code = 0;
            return true;
        }
        if (!alias__unset(arg))
        {
            fprintf(stderr, "unalias: '%s': not found\n\n", arg);
            *out_exit_code = 1;
            return true;
        }
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "dirs") == 0 || has_prefix(input, "dirs "))
    {
        char *arg = (strcmp(input, "dirs") == 0) ? (char *)"" : input + 5;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"dirs [-c]"};
            static const struct cmd_opt_doc opts[] = {
                {"-c", "clear the directory stack"},
                {"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"dirs", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        if (strcmp(arg, "-c") == 0)
        {
            for (int i = 0; i < dir_stack_cnt__; i++)
            {
                free(dir_stack__[i]);
                dir_stack__[i] = NULL;
            }
            dir_stack_cnt__ = 0;
            *out_exit_code = 0;
            return true;
        }
        char cwd[PATH_MAX];
        printf("%s", cmd__fmt_cwd(cwd, sizeof(cwd)) ? cwd : ".");
        for (int i = dir_stack_cnt__ - 1; i >= 0; i--)
            printf(" %s", dir_stack__[i]);
        printf("\n");
        cmd__tty_gap();
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "pushd") == 0 || has_prefix(input, "pushd "))
    {
        char *arg = (strcmp(input, "pushd") == 0) ? (char *)"" : input + 6;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"pushd [dir]"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"pushd", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        char cur[PATH_MAX];
        if (!cmd__fmt_cwd(cur, sizeof(cur)))
            strcpy(cur, ".");
        if (*arg == '\0')
        {
            if (dir_stack_cnt__ == 0)
            {
                fprintf(stderr, "pushd: no other directory\n\n");
                *out_exit_code = 1;
                return true;
            }
            char *top = dir_stack__[dir_stack_cnt__ - 1];
            if (builtin__chdir(top) != 0)
            {
                *out_exit_code = 1;
                return true;
            }
            char *dup = strdup(cur);
            if (dup)
            {
                free(top);
                dir_stack__[dir_stack_cnt__ - 1] = dup;
            }
        }
        else
        {
            if (dir_stack_cnt__ >= DIR_STACK_MAX)
            {
                fprintf(stderr, "pushd: directory stack full\n\n");
                *out_exit_code = 1;
                return true;
            }
            if (arg[0] == '"' || arg[0] == '\'')
            {
                char q = arg[0];
                int al = (int)strlen(arg);
                if (al >= 2 && arg[al - 1] == q)
                {
                    arg[al - 1] = '\0';
                    arg++;
                }
            }
            if (builtin__chdir(arg) != 0)
            {
                *out_exit_code = 1;
                return true;
            }
            char *dup = strdup(cur);
            if (!dup)
            {
                *out_exit_code = 1;
                return true;
            }
            dir_stack__[dir_stack_cnt__++] = dup;
        }
        char now[PATH_MAX];
        printf("%s", cmd__fmt_cwd(now, sizeof(now)) ? now : ".");
        for (int i = dir_stack_cnt__ - 1; i >= 0; i--)
            printf(" %s", dir_stack__[i]);
        printf("\n");
        cmd__tty_gap();
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "popd") == 0 || has_prefix(input, "popd "))
    {
        char *arg = (strcmp(input, "popd") == 0) ? (char *)"" : input + 5;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"popd"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"popd", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        if (dir_stack_cnt__ == 0)
        {
            fprintf(stderr, "popd: directory stack empty\n\n");
            *out_exit_code = 1;
            return true;
        }
        char *top = dir_stack__[dir_stack_cnt__ - 1];
        if (builtin__chdir(top) != 0)
        {
            *out_exit_code = 1;
            return true;
        }
        free(top);
        dir_stack__[--dir_stack_cnt__] = NULL;
        char now[PATH_MAX];
        printf("%s", cmd__fmt_cwd(now, sizeof(now)) ? now : ".");
        for (int i = dir_stack_cnt__ - 1; i >= 0; i--)
            printf(" %s", dir_stack__[i]);
        printf("\n");
        cmd__tty_gap();
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "source") == 0 || has_prefix(input, "source ") ||
        strcmp(input, ".") == 0 || has_prefix(input, ". ") ||
        strcmp(input, "call") == 0 || has_prefix(input, "call "))
    {
        int skip = has_prefix(input, "source") ? 6 : (has_prefix(input, "call") ? 4 : 1);
        char *arg = input + skip;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (*arg == '\0' || is_help_flag(arg))
        {
            static const char *const usage[] = {"source <script>", ". <script>", "call <script>"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"source", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = (*arg == '\0') ? 1 : 0;
            return true;
        }
        if ((arg[0] == '"' || arg[0] == '\'') && strlen(arg) >= 2)
        {
            char q = arg[0];
            int al = (int)strlen(arg);
            if (arg[al - 1] == q)
            {
                arg[al - 1] = '\0';
                arg++;
            }
        }
        *out_exit_code = shell__exec_script(arg);
        return true;
    }
    if (strcmp(input, "reload") == 0 || has_prefix(input, "reload "))
    {
        char *arg = (strcmp(input, "reload") == 0) ? (char *)"" : input + 7;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"reload"};
            static const struct cmd_opt_doc opts[] = {{"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"reload", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        shell__source_rc(true);
        *out_exit_code = 0;
        return true;
    }
    return false;
}

// end