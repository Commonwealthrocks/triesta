// main.c
// last updated: 28/11/2026
#include "shell.h"
bool has_shell_exit__ = false;
int shell_exit_code__ = 0;
int main(int argc, char **argv)
{
    const char *script_file = NULL;
    const char *cmd_to_eval = NULL;
    const char *switch_user = NULL;
    for (int i = 1; i < argc; i++)
    {
        if (is_help_flag(argv[i]))
        {
            static const char *const usage[] = {"shell [options] [script.sh | script.bat]"};
            static const struct cmd_opt_doc opts[] = {
                {"-u, /u <user>", "run session under account"},
                {"-c, /c <command>", "execute command and exit"},
                {"-h, --help, /?, /h", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"shell", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        else if ((strcmp(argv[i], "-u") == 0 || strcmp(argv[i], "/u") == 0) && i + 1 < argc)
        {
            switch_user = argv[++i];
        }
        else if ((strcmp(argv[i], "-c") == 0 || strcmp(argv[i], "/c") == 0) && i + 1 < argc)
        {
            cmd_to_eval = argv[++i];
        }
        else
        {
            script_file = argv[i];
        }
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
    shell__sync_cwd();
    if (cmd_to_eval)
    {
        shell__source_rc(false);
        return shell__exec_cmd((char *)cmd_to_eval);
    }
    if (script_file)
    {
        shell__source_rc(false);
        return shell__exec_script(script_file);
    }
    if (isatty(0))
    {
        signal(SIGINT, SIG_IGN);
        signal(SIGTSTP, SIG_IGN);
        signal(SIGTTIN, SIG_IGN);
        signal(SIGTTOU, SIG_IGN);
        setpgid(0, 0);
        tcsetpgrp(0, getpid());
    }
    shell__restore_termios();
    shell__probe_winsize();
    printf("TriestaOS user space shell\n");
    printf("Type 'help' for commands\n\n");
    shell__source_rc(true);
    hist__set_persist(true);
    hist__load();
    jobs__init();
    char input[2048];
    char cwd_buf[256];
    for (;;)
    {
        jobs__poll();
        shell__restore_termios();
        if (__triesta_getcwd_win(cwd_buf, sizeof(cwd_buf)))
            printf("\033[32m%s>\033[0m ", cwd_buf);
        else
            printf("\033[32mC:\\>\033[0m ");
        fflush(stdout);
        shell__readline(input, sizeof(input), cwd_buf);
        char exp_buf[2048];
        bool did_expand = false;
        if (hist__expand_line(input, exp_buf, (int)sizeof(exp_buf), &did_expand) < 0)
        {
            shell_last_exit__ = 1;
            continue;
        }
        if (did_expand)
        {
            snprintf(input, sizeof(input), "%s", exp_buf);
            printf("%s\n", input);
        }
        if (input[0] != '\0')
            hist__add(input);
        shell_last_exit__ = shell__exec_cmd(input);
        shell__restore_termios();
        if (has_shell_exit__ || shell_last_exit__ == 999)
            break;
    }
    hist__save();
    return has_shell_exit__ ? shell_exit_code__ : 0;
}

// end