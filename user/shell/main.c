// main.c
// last updated: 17/11/2026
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
        if (strcmp(argv[i], "-h") == 0 ||
            strcmp(argv[i], "--help") == 0 ||
            strcmp(argv[i], "/?") == 0)
        {
            printf("Usage: shell [options] [script.sh | script.bat]\n");
            printf("TriestaOS usr space shell.\n\n");
            printf("Options:\n");
            printf("  -u, /u <user>      Run session under account\n");
            printf("  -c, /c <command>   Execute command and exit\n");
            printf("  -h, /?             Show this help message\n\n");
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
        if (uid >= 0)
        {
            setuser(uid, switch_user);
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
    }
    if (cmd_to_eval)
        return shell__exec_cmd((char *)cmd_to_eval);
    if (script_file)
        return shell__exec_script(script_file);
    shell__restore_termios();
    shell__probe_winsize();
    printf("TriestaOS usr space shell\n");
    printf("Type 'help' for commands.\n\n");
    jobs__init();
    char input[2048];
    char cwd_buf[256];
    for (;;)
    {
        jobs__poll();
        shell__restore_termios();
        if (getcwd(cwd_buf, sizeof(cwd_buf)))
            printf("\033[32m%s>\033[0m ", cwd_buf);
        else
            printf("\033[32mC:\\>\033[0m ");
        fflush(stdout);
        shell__readline(input, sizeof(input), cwd_buf);
        shell_last_exit__ = shell__exec_cmd(input);
        shell__restore_termios();
        if (has_shell_exit__ || shell_last_exit__ == 999)
            break;
    }
    return has_shell_exit__ ? shell_exit_code__ : 0;
}

// end