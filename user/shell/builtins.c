// builtins.c
// last updated: 25/11/2026
#include "shell.h"
#include <errno.h>
extern char **environ;
static bool is_ident_start(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}
static bool is_ident_char(char c)
{
    return is_ident_start(c) || (c >= '0' && c <= '9');
}
static void expand__append_int(char *out_buf, int *out_o, int max_out, int val)
{
    int avail = max_out - *out_o;
    if (avail <= 1)
        return;
    int w = snprintf(out_buf + *out_o, (usize)avail, "%d", val);
    if (w > 0)
        *out_o += (w < avail) ? w : (avail - 1);
}
void shell__expand_vars(const char *in, char *out_buf, int max_out)
{
    if (!out_buf || max_out <= 0)
        return;
    if (!in)
    {
        out_buf[0] = '\0';
        return;
    }
    int i = 0;
    int o = 0;
    bool in_single = false;
    bool in_double = false;
    while (in[i] && o < max_out - 1)
    {
        if (!in_double && in[i] == '\'')
        {
            in_single = !in_single;
            out_buf[o++] = in[i++];
            continue;
        }
        if (!in_single && in[i] == '"')
        {
            in_double = !in_double;
            out_buf[o++] = in[i++];
            continue;
        }
        if (in_single)
        {
            out_buf[o++] = in[i++];
            continue;
        }
        if (in[i] == '\\' && (in[i + 1] == '$' || in[i + 1] == '%'))
        {
            out_buf[o++] = in[i + 1];
            i += 2;
            continue;
        }
        if (in[i] == '$' && in[i + 1] == '?')
        {
            expand__append_int(out_buf, &o, max_out, shell_last_exit__);
            i += 2;
        }
        else if (in[i] == '%' && strncmp(&in[i], "%ERRORLEVEL%", 12) == 0)
        {
            expand__append_int(out_buf, &o, max_out, shell_last_exit__);
            i += 12;
        }
        else if (in[i] == '$' && in[i + 1] == '$')
        {
            out_buf[o++] = '$';
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] == '{')
        {
            int start = i + 2;
            int end = start;
            while (in[end] && in[end] != '}')
                end++;
            if (in[end] == '}')
            {
                char varname[64];
                int vlen = end - start;
                if (vlen > 63)
                    vlen = 63;
                strncpy(varname, &in[start], (usize)vlen);
                varname[vlen] = '\0';
                char *val = getenv(varname);
                while (val && *val && o < max_out - 1)
                    out_buf[o++] = *val++;
                i = end + 1;
            }
            else
            {
                out_buf[o++] = in[i++];
            }
        }
        else if (in[i] == '$' && is_ident_start(in[i + 1]))
        {
            int start = i + 1;
            int end = start;
            while (is_ident_char(in[end]))
                end++;
            char varname[64];
            int vlen = end - start;
            if (vlen > 63)
                vlen = 63;
            strncpy(varname, &in[start], (usize)vlen);
            varname[vlen] = '\0';
            char *val = getenv(varname);
            while (val && *val && o < max_out - 1)
                out_buf[o++] = *val++;
            i = end;
        }
        else if (in[i] == '%' && is_ident_start(in[i + 1]))
        {
            int start = i + 1;
            int end = start;
            while (is_ident_char(in[end]))
                end++;
            if (in[end] == '%')
            {
                char varname[64];
                int vlen = end - start;
                if (vlen > 63)
                    vlen = 63;
                strncpy(varname, &in[start], (usize)vlen);
                varname[vlen] = '\0';
                char *val = getenv(varname);
                while (val && *val && o < max_out - 1)
                    out_buf[o++] = *val++;
                i = end + 1;
            }
            else
            {
                out_buf[o++] = in[i++];
            }
        }
        else
        {
            out_buf[o++] = in[i++];
        }
    }
    out_buf[o] = '\0';
}
static void builtin__set_env_assign(char *arg)
{
    char *eq = strchr(arg, '=');
    if (!eq)
        return;
    *eq = '\0';
    char *val = eq + 1;
    if (val[0] == '"')
    {
        val++;
        int vlen = (int)strlen(val);
        if (vlen > 0 && val[vlen - 1] == '"')
            val[vlen - 1] = '\0';
    }
    setenv(arg, val, 1);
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
    char drv_label[12];
    if (is_drive_switch_cmd(input, drv_label, sizeof(drv_label)))
    {
        char target[16];
        snprintf(target, sizeof(target), "%s\\", drv_label);
        if (chdir(target) != 0)
        {
            fprintf(stderr, "The system cannot find the drive specified.\n\n");
            *out_exit_code = 1;
        }
        else
        {
            *out_exit_code = 0;
        }
        return true;
    }
    if (strcmp(input, "cls /?") == 0 || strcmp(input, "cls -h") == 0 ||
        strcmp(input, "cls --help") == 0 || strcmp(input, "clear /?") == 0 ||
        strcmp(input, "clear -h") == 0 || strcmp(input, "clear --help") == 0)
    {
        static const char *const usage[] = {"cls", "clear"};
        static const struct cmd_opt_doc opts[] = {
            {"-h, --help, /?", "display this help and exit"}};
        static const struct cmd_help_spec spec = {"cls", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
        cmd__print_help(&spec);
        *out_exit_code = 0;
        return true;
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
        char cwd[256];
        if (getcwd(cwd, sizeof(cwd)))
            printf("%s\n", cwd);
        cmd__tty_gap();
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "cd..") == 0 || strcmp(input, "chdir..") == 0)
    {
        if (chdir("..") != 0)
        {
            fprintf(stderr, "%s\n\n", shell__win_err_msg(errno, true));
            *out_exit_code = 1;
        }
        else
        {
            *out_exit_code = 0;
        }
        return true;
    }
    if (strcmp(input, "cd\\") == 0)
    {
        if (chdir("\\") != 0)
        {
            fprintf(stderr, "%s\n\n", shell__win_err_msg(errno, true));
            *out_exit_code = 1;
        }
        else
        {
            *out_exit_code = 0;
        }
        return true;
    }
    if (strcmp(input, "cd/") == 0)
    {
        if (chdir("/") != 0)
        {
            fprintf(stderr, "%s\n\n", shell__win_err_msg(errno, true));
            *out_exit_code = 1;
        }
        else
        {
            *out_exit_code = 0;
        }
        return true;
    }
    if (has_prefix(input, "cd ") || has_prefix(input, "chdir "))
    {
        char *path = input + (has_prefix(input, "chdir ") ? 6 : 3);
        while (*path == ' ')
            path++;
        if (is_help_flag(path))
        {
            static const char *const usage[] = {"cd [path]", "chdir [path]"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"cd", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        if (path[0] == '"')
        {
            path++;
            int plen = (int)strlen(path);
            if (plen > 0 && path[plen - 1] == '"')
                path[plen - 1] = '\0';
        }
        char target_buf[256];
        if (path[0] == '~')
        {
            const char *home = getenv("HOME");
            if (!home || !*home)
                home = "C:\\Users\\User";
            if (path[1] == '\0')
                snprintf(target_buf, sizeof(target_buf), "%s", home);
            else if (path[1] == '/' || path[1] == '\\')
                snprintf(target_buf, sizeof(target_buf), "%s%s", home, path + 1);
            else
                snprintf(target_buf, sizeof(target_buf), "%s", path);
            path = target_buf;
        }
        int plen = (int)strlen(path);
        while (plen > 1 &&
               (path[plen - 1] == '/' || path[plen - 1] == '\\'))
        {
            if (plen == 3 && path[1] == ':')
                break;
            path[--plen] = '\0';
        }
        if (chdir(path) != 0)
        {
            fprintf(stderr, "%s\n\n", shell__win_err_msg(errno, true));
            *out_exit_code = 1;
        }
        else
        {
            *out_exit_code = 0;
        }
        return true;
    }
    if (strcmp(input, "exit /?") == 0 || strcmp(input, "exit -h") == 0 ||
        strcmp(input, "exit --help") == 0 || strcmp(input, "quit /?") == 0 ||
        strcmp(input, "quit -h") == 0 || strcmp(input, "quit --help") == 0)
    {
        static const char *const usage[] = {"exit [code]", "quit [code]"};
        static const struct cmd_opt_doc opts[] = {
            {"-h, --help, /?", "display this help and exit"}};
        static const struct cmd_help_spec spec = {"exit", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
        cmd__print_help(&spec);
        *out_exit_code = 0;
        return true;
    }
    if ((strncmp(input, "exit", 4) == 0 &&
         (input[4] == '\0' || input[4] == ' ' || input[4] == '\t')) ||
        (strncmp(input, "quit", 4) == 0 &&
         (input[4] == '\0' || input[4] == ' ' || input[4] == '\t')))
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
                fprintf(stderr, "The syntax of the command is incorrect.\n\n");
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
        if (strstr(input, "/?") || strstr(input, "-h") ||
            strstr(input, "--help"))
        {
            static const char *const usage[] = {"shutdown [options]"};
            static const struct cmd_opt_doc opts[] = {
                {"-s, /s, --poweroff", "power off the system"},
                {"-r, /r, --reboot", "reboot the system"},
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"shutdown", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        bool is_reboot = has_prefix(input, "reboot") || strstr(input, "/r") != NULL || strstr(input, "-r") != NULL;
        if (is_reboot)
        {
            printf("Restarting TriestaOS...\n");
            if (reboot() < 0)
            {
                fprintf(stderr, "reboot: Access is denied.\n\n");
                *out_exit_code = 1;
                return true;
            }
        }
        else
        {
            printf("Shutting down TriestaOS...\n");
            if (poweroff() < 0)
            {
                fprintf(stderr, "shutdown: Access is denied.\n\n");
                *out_exit_code = 1;
                return true;
            }
        }
        *out_exit_code = 999;
        return true;
    }
    if (strcmp(input, "null") == 0 || strcmp(input, "true") == 0 ||
        strcmp(input, ":") == 0)
    {
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "false") == 0)
    {
        *out_exit_code = 1;
        return true;
    }
    if (has_prefix(input, "echo ") || strcmp(input, "echo") == 0)
    {
        if (strcmp(input, "echo") == 0)
        {
            printf("ECHO is on.\n\n");
            *out_exit_code = 0;
            return true;
        }
        char *str = input + 5;
        while (*str == ' ')
            str++;
        int slen = (int)strlen(str);
        if (slen >= 2 &&
            ((str[0] == '"' && str[slen - 1] == '"') ||
             (str[0] == '\'' && str[slen - 1] == '\'')))
        {
            str[slen - 1] = '\0';
            str++;
        }
        printf("%s\n", str);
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
            static const char *const export_usage[] = {"export [NAME=VALUE]"};
            static const char *const set_usage[] = {"set [NAME=VALUE]"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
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
        builtin__set_env_assign(arg);
        *out_exit_code = 0;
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
            static const char *const usage[] = {"unset <NAME>"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"unset", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        unsetenv(arg);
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
                {"-h, --help, /?", "display this help and exit"}};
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
        if (strstr(input, "/?") || strstr(input, "-h") ||
            strstr(input, "--help"))
        {
            static const char *const usage[] = {"jobs"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"jobs", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        jobs__list();
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "wait") == 0 || has_prefix(input, "wait "))
    {
        if (strstr(input, "/?") || strstr(input, "-h") ||
            strstr(input, "--help"))
        {
            static const char *const usage[] = {"wait [%job | pid]"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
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
            jid = (*p == '%') ? atoi(p + 1) : atoi(p);
        }
        *out_exit_code = jobs__wait(jid);
        return true;
    }
    if (strcmp(input, "fg") == 0 || has_prefix(input, "fg "))
    {
        if (strstr(input, "/?") || strstr(input, "-h") ||
            strstr(input, "--help"))
        {
            static const char *const usage[] = {"fg [%job | pid]"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"fg", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        int jid = 0;
        if (has_prefix(input, "fg "))
        {
            char *p = input + 3;
            while (*p == ' ')
                p++;
            jid = (*p == '%') ? atoi(p + 1) : atoi(p);
        }
        *out_exit_code = jobs__fg(jid);
        return true;
    }
    if (has_prefix(input, "kill ") && strchr(input, '%'))
    {
        char *p = input + 5;
        while (*p == ' ')
            p++;
        int sig = 15;
        if (*p == '-')
        {
            p++;
            sig = atoi(p);
            while (*p && *p != ' ')
                p++;
            while (*p == ' ')
                p++;
        }
        int pid = jobs__resolve_pid(p);
        if (pid <= 0)
        {
            fprintf(stderr, "kill: %s: no such job.\n\n", p);
            *out_exit_code = 1;
            return true;
        }
        int ret = kill(pid, sig);
        if (ret == 0)
        {
            printf("kill: signal %d sent to process %d\n\n", sig, pid);
            *out_exit_code = 0;
        }
        else
        {
            fprintf(stderr, "kill: failed signal %d for process %d.\n\n", sig, pid);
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
                {"-c, /c", "clear saved command history"},
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"history", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        if (strcmp(arg, "-c") == 0 || strcmp(arg, "/c") == 0)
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
    return false;
}

// end