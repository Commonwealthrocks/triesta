// main.c
// last updated: 27/12/2026
#include "shell.h"
bool has_shell_exit__ = false;
int shell_exit_code__ = 0;
int shell_root_pid__ = 0;
int shell_last_bg_pid__ = 0;
static const char *main__basename(const char *p)
{
    if (!p)
        return "shell";
    const char *s = strrchr(p, '/');
    return s ? (s + 1) : p;
}
static int check_line_cont_mode(const char *line)
{
    if (!line || !line[0])
        return 0;
    char q = 0;
    usize len = strlen(line);
    usize i = 0;
    while (i < len)
    {
        if (q != '\'' && line[i] == '\\')
        {
            if (i + 1 == len)
                return 1;
            i += 2;
            continue;
        }
        if (line[i] == '\'' || line[i] == '"')
        {
            if (q == 0)
                q = line[i];
            else if (q == line[i])
                q = 0;
        }
        i++;
    }
    return (q != 0) ? 2 : 0;
}
static bool scan_heredoc_delim(const char *line, char *out_delim, usize cap, bool *out_strip_tabs)
{
    if (!line || !out_delim || cap < 2)
        return false;
    out_delim[0] = '\0';
    if (out_strip_tabs)
        *out_strip_tabs = false;
    char q = 0;
    usize len = strlen(line);
    for (usize i = 0; i < len; i++)
    {
        char c = line[i];
        if (q)
        {
            if (q == '"' && c == '\\' && i + 1 < len)
                i++;
            else if (c == q)
                q = 0;
            continue;
        }
        if (c == '\\' && i + 1 < len)
        {
            i++;
            continue;
        }
        if (c == '\'' || c == '"')
        {
            q = c;
            continue;
        }
        if (c == '#' && (i == 0 || line[i - 1] == ' ' || line[i - 1] == '\t' || line[i - 1] == ';'))
            break;
        if (c == '<' && i + 2 < len && line[i + 1] == '<' && line[i + 2] == '<')
        {
            i += 2;
            continue;
        }
        if (c == '<' && i + 1 < len && line[i + 1] == '<')
        {
            usize p = i + 2;
            if (p < len && line[p] == '-')
            {
                if (out_strip_tabs)
                    *out_strip_tabs = true;
                p++;
            }
            while (p < len && (line[p] == ' ' || line[p] == '\t'))
                p++;
            usize o = 0;
            char dq = 0;
            while (p < len)
            {
                char dc = line[p];
                if (dq)
                {
                    if (dc == dq)
                        dq = 0;
                    else if (o + 1 < cap)
                        out_delim[o++] = dc;
                    p++;
                    continue;
                }
                if (dc == ' ' || dc == '\t' || dc == ';' || dc == '|' || dc == '&' || dc == '<' || dc == '>' || dc == '\n')
                    break;
                if (dc == '\'' || dc == '"')
                {
                    dq = dc;
                    p++;
                    continue;
                }
                if (dc == '\\' && p + 1 < len)
                    p++;
                if (o + 1 < cap)
                    out_delim[o++] = line[p];
                p++;
            }
            out_delim[o] = '\0';
            return (o > 0);
        }
    }
    return false;
}
static int main__run_stdin_script(void)
{
    usize cap = 4096;
    usize len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf)
        return 1;
    for (;;)
    {
        if (len + 1024 >= cap)
        {
            usize ncap = cap * 2;
            if (ncap > 64 * 1024 * 1024)
                break;
            char *nb = (char *)realloc(buf, ncap);
            if (!nb)
                break;
            buf = nb;
            cap = ncap;
        }
        int n = read(0, (u8 *)(buf + len), (u32)(cap - len - 1));
        if (n <= 0)
            break;
        len += (usize)n;
    }
    buf[len] = '\0';
    int rc = shell__exec_posix_block(buf);
    free(buf);
    return has_shell_exit__ ? shell_exit_code__ : shell__normalize_exit(rc);
}
int main(int argc, char **argv)
{
    const char *script_file = NULL;
    const char *cmd_to_eval = NULL;
    const char *switch_user = NULL;
    bool read_stdin = false;
    const char *prog = main__basename(argc > 0 ? argv[0] : "shell");
    shell_arg0__ = (argc > 0 && argv[0]) ? argv[0] : "shell";
    bool is_sh_mode = (strcmp(prog, "sh") == 0 || strcmp(prog, "sh.elf") == 0);
    if (is_sh_mode)
    {
        shell__set_path_display("posix-like");
    }
    else
    {
        const char *env_disp = getenv("TRIESTA_PATH_DISPLAY");
        if (env_disp)
            shell__set_path_display(env_disp);
        shell__sync_path_policy_env();
    }
    for (int i = 1; i < argc; i++)
    {
        const char *a = argv[i];
        if (strcmp(a, "--") == 0)
        {
            if (i + 1 < argc)
            {
                script_file = argv[++i];
                shell_arg0__ = script_file;
                if (i + 1 < argc)
                {
                    shell_pos_argv__ = &argv[i + 1];
                    shell_pos_argc__ = argc - (i + 1);
                }
            }
            break;
        }
        if (is_help_flag(a))
        {
            static const char *const usage[] = {"shell [options] [script.sh]"};
            static const struct cmd_opt_doc opts[] = {
                {"-u <user>", "run session under account"},
                {"-c <command>", "execute command and exit"},
                {"-e", "exit immediately on command failure"},
                {"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"shell", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (!is_sh_mode && strcmp(a, "-u") == 0 && i + 1 < argc)
        {
            switch_user = argv[++i];
            continue;
        }
        if (strcmp(a, "-c") == 0 && i + 1 < argc)
        {
            cmd_to_eval = argv[++i];
            if (i + 1 < argc)
            {
                shell_arg0__ = argv[++i];
                if (i + 1 < argc)
                {
                    shell_pos_argv__ = &argv[i + 1];
                    shell_pos_argc__ = argc - (i + 1);
                }
            }
            break;
        }
        if ((strcmp(a, "-o") == 0 || strcmp(a, "+o") == 0) && i + 1 < argc)
        {
            if (!shell__set_opt_by_name(argv[++i], a[0] == '-'))
            {
                fprintf(stderr, "sh: invalid option name: %s\n", argv[i]);
                return 2;
            }
            continue;
        }
        if (a[0] == '-' && a[1] != '\0' && a[1] != '-')
        {
            bool has_c = false;
            for (int k = 1; a[k]; k++)
            {
                if (a[k] == 'e')
                    shell_errexit__ = true;
                else if (a[k] == 'u')
                    is_shell_nounset__ = true;
                else if (a[k] == 'x')
                    is_shell_xtrace__ = true;
                else if (a[k] == 'f')
                    is_shell_noglob__ = true;
                else if (a[k] == 'o')
                {
                    const char *opt = NULL;
                    if (a[k + 1] != '\0')
                        opt = a + k + 1;
                    else if (i + 1 < argc)
                        opt = argv[++i];
                    if (opt && !shell__set_opt_by_name(opt, true))
                    {
                        fprintf(stderr, "sh: invalid option name: %s\n", opt);
                        return 2;
                    }
                    break;
                }
                else if (a[k] == 'c')
                    has_c = true;
                else if (a[k] == 's')
                    read_stdin = true;
            }
            if (has_c && i + 1 < argc)
            {
                cmd_to_eval = argv[++i];
                if (i + 1 < argc)
                {
                    shell_arg0__ = argv[++i];
                    if (i + 1 < argc)
                    {
                        shell_pos_argv__ = &argv[i + 1];
                        shell_pos_argc__ = argc - (i + 1);
                    }
                }
                break;
            }
            continue;
        }
        script_file = a;
        shell_arg0__ = script_file;
        if (i + 1 < argc)
        {
            shell_pos_argv__ = &argv[i + 1];
            shell_pos_argc__ = argc - (i + 1);
        }
        break;
    }
    if (switch_user)
    {
        int uid = ini_get_int("/System/Configuration/users.ini", switch_user, "uid", -1, 0, 65535);
        if (uid < 0)
        {
            if (strcmp(switch_user, "root") == 0)
                uid = 0;
            else if (strcmp(switch_user, "Common") == 0)
                uid = 1000;
        }
        if (uid < 0)
        {
            fprintf(stderr, "shell: unknown user '%s'\n", switch_user);
            return 1;
        }
        int gid = ini_get_int("/System/Configuration/users.ini", switch_user, "gid", uid, 0, 65535);
        gid_t g = (gid_t)gid;
        if (getuid() != uid || geteuid() != uid || (int)getgid() != gid || (int)getegid() != gid)
        {
            if (setgroups(1, &g) != 0 || setgid(g) != 0 || setuser(uid, switch_user) != 0)
            {
                fprintf(stderr, "shell: failed to switch identity to '%s'\n", switch_user);
                return 1;
            }
        }
        if (uid == 0)
        {
            chdir("/");
        }
        else
        {
            char home[128];
            snprintf(home, sizeof(home), "/Users/%s", switch_user);
            chdir(home);
        }
    }
    shell_root_pid__ = (int)getpid();
    shell__sync_cwd();
    if (cmd_to_eval)
    {
        int rc = shell__exec_posix_block(cmd_to_eval);
        int final_rc = has_shell_exit__ ? shell_exit_code__ : shell__normalize_exit(rc);
        shell_last_exit__ = final_rc;
        shell__run_exit_trap();
        return has_shell_exit__ ? shell_exit_code__ : final_rc;
    }
    if (script_file)
    {
        int rc = shell__exec_script(script_file);
        int final_rc = has_shell_exit__ ? shell_exit_code__ : shell__normalize_exit(rc);
        shell_last_exit__ = final_rc;
        shell__run_exit_trap();
        return has_shell_exit__ ? shell_exit_code__ : final_rc;
    }
    if (read_stdin || (is_sh_mode && !isatty(0)))
    {
        int final_rc = main__run_stdin_script();
        shell_last_exit__ = final_rc;
        shell__run_exit_trap();
        return has_shell_exit__ ? shell_exit_code__ : final_rc;
    }
    if (isatty(0))
    {
        signal(SIGINT, SIG_IGN);
        signal(SIGQUIT, SIG_IGN);
        signal(SIGTSTP, SIG_IGN);
        signal(SIGTTIN, SIG_IGN);
        signal(SIGTTOU, SIG_IGN);
        setpgid(0, 0);
        tcsetpgrp(0, getpid());
    }
    is_shell_interactive__ = true;
    shell__restore_termios();
    shell__probe_winsize();
    printf("TriestaOS user space shell\n");
    printf("Type 'help' for commands\n\n");
    if (!is_sh_mode)
        shell__source_rc(true);
    hist__set_persist(true);
    hist__load();
    jobs__init();
    char *input = (char *)malloc(SHELL_LINE_MAX);
    if (!input)
        return 1;
    char prompt_buf[PATH_MAX + 32];
    for (;;)
    {
        jobs__poll();
        shell__restore_termios();
        shell__fmt_prompt(prompt_buf, sizeof(prompt_buf));
        printf("\033[32m%s>\033[0m ", prompt_buf);
        fflush(stdout);
        shell__readline(input, SHELL_LINE_MAX, prompt_buf);
        int cont_mode = 0;
        while ((cont_mode = check_line_cont_mode(input)) != 0)
        {
            usize cur_len = strlen(input);
            if (cont_mode == 1 && cur_len > 0)
                input[--cur_len] = '\0';
            if (cur_len + 4 >= SHELL_LINE_MAX)
                break;
            char *cont = (char *)malloc(SHELL_LINE_MAX - cur_len);
            if (!cont)
                break;
            printf("> ");
            fflush(stdout);
            cont[0] = '\0';
            shell__readline(cont, (int)(SHELL_LINE_MAX - cur_len - 2), "");
            if (cont_mode == 2)
                snprintf(input + cur_len, SHELL_LINE_MAX - cur_len, "\n%s", cont);
            else
                snprintf(input + cur_len, SHELL_LINE_MAX - cur_len, "%s", cont);
            free(cont);
        }
        char *exp_buf = (char *)malloc(SHELL_LINE_MAX);
        bool did_expand = false;
        if (exp_buf && hist__expand_line(input, exp_buf, SHELL_LINE_MAX, &did_expand) < 0)
        {
            free(exp_buf);
            shell_last_exit__ = 1;
            continue;
        }
        if (did_expand && exp_buf)
        {
            snprintf(input, SHELL_LINE_MAX, "%s", exp_buf);
            printf("%s\n", input);
        }
        free(exp_buf);
        if (input[0] != '\0')
            hist__add(input);
        char hd_delim[128];
        bool is_hd_strip = false;
        bool has_hd = scan_heredoc_delim(input, hd_delim, sizeof(hd_delim), &is_hd_strip);
        if (has_hd)
        {
            usize cur_len = strlen(input);
            char *hline = (char *)malloc(4096);
            if (hline)
            {
                for (;;)
                {
                    if (cur_len + 4 >= SHELL_LINE_MAX)
                        break;
                    printf("> ");
                    fflush(stdout);
                    hline[0] = '\0';
                    shell__readline(hline, 4096, "");
                    const char *chk = hline;
                    if (is_hd_strip)
                    {
                        while (*chk == '\t')
                            chk++;
                    }
                    int nadd = snprintf(input + cur_len, SHELL_LINE_MAX - cur_len, "\n%s", hline);
                    if (nadd > 0)
                        cur_len += (usize)nadd;
                    if (strcmp(chk, hd_delim) == 0)
                        break;
                }
                free(hline);
            }
            if (cur_len + 2 < SHELL_LINE_MAX)
            {
                input[cur_len++] = '\n';
                input[cur_len] = '\0';
            }
            shell_last_exit__ = shell__exec_posix_block(input);
        }
        else
        {
            shell_last_exit__ = shell__exec_cmd(input);
        }
        shell__restore_termios();
        if (has_shell_exit__ || shell_last_exit__ == 999)
            break;
    }
    jobs__hup_stopped();
    shell__run_exit_trap();
    hist__save();
    return has_shell_exit__ ? shell_exit_code__ : 0;
}

// end