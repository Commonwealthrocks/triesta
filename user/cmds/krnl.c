// krnl.c
// last updated: 02/12/2026
#include <crypto/argon2id.h>
#include <ini.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#define USERS_CONF "/System/Configuration/users.ini"
static const char *resolve_cmd_alias(const char *cmd_name)
{
    static const struct
    {
        const char *alias_;
        const char *target_;
    } map[] = {
        {"type", "cat"},
        {"copy", "cp"},
        {"del", "rm"},
        {"erase", "rm"},
        {"ren", "mv"},
        {"move", "mv"},
        {"md", "mkdir"},
        {"clear", "cls"},
        {"amievil?", "amievil"},
        {"ifconfig", "ipconfig"},
        {"nslookup", "host"},
        {"curl", "fetch"},
        {"wget", "fetch"},
        {"taskkill", "kill"},
        {"checkdisk", "chkdsk"},
        {"where", "which"},
        {"tasklist", "ps"},
        {"poweroff", "shutdown"},
        {"reboot", "shutdown"},
        {"man", "help"}};
    for (usize i = 0; i < sizeof(map) / sizeof(map[0]); i++)
    {
        if (strcmp(cmd_name, map[i].alias_) == 0)
            return map[i].target_;
    }
    return cmd_name;
}
static void scrub_env_allowlist(void)
{
    if (!environ)
        return;
    char *kept[12] = {0};
    int nkept = 0;
    static const char *const allow[] = {"TERM=", "PWD=", "LANG=", "TZ=", "TRIESTA_PATH_DIVISOR=", "TRIESTA_PATH_DISPLAY="};
    for (int i = 0; environ[i] && nkept < 11; i++)
    {
        for (usize j = 0; j < sizeof(allow) / sizeof(allow[0]); j++)
        {
            usize alen = strlen(allow[j]);
            if (strncmp(environ[i], allow[j], alen) == 0)
            {
                kept[nkept++] = strdup(environ[i]);
                break;
            }
        }
    }
    for (int i = 0; environ[i];)
    {
        char *eq = strchr(environ[i], '=');
        if (!eq)
        {
            i++;
            continue;
        }
        usize klen = (usize)(eq - environ[i]);
        char key[128];
        if (klen >= sizeof(key))
            klen = sizeof(key) - 1;
        memcpy(key, environ[i], klen);
        key[klen] = '\0';
        unsetenv(key);
    }
    for (int i = 0; i < nkept; i++)
    {
        if (kept[i])
        {
            char *eq = strchr(kept[i], '=');
            if (eq)
            {
                *eq = '\0';
                setenv(kept[i], eq + 1, 1);
            }
            free(kept[i]);
        }
    }
}
int main(int argc, char **argv)
{
    int ruid = getuid();
    char cur_user[32] = {0};
    if (getusername(cur_user, sizeof(cur_user)) != 0 || cur_user[0] == '\0')
    {
        if (ruid == 0)
            strcpy(cur_user, "root");
        else
        {
            cmd__err("krnl", "unable to determine invoking username");
            return 1;
        }
    }
    if (argc < 2)
    {
        cmd__usage_err("krnl", "missing command or flag");
        return 1;
    }
    if (is_help_flag(argv[1]))
    {
        static const char *const usage[] = {
            "krnl [options] <command> [arguments...]",
            "krnl [-i | -s | /i | /s]"};
        static const struct cmd_opt_doc opts[] = {
            {"-i, /i, -s, /s", "launch an interactive root shell"},
            {"-c, /c <cmd>", "execute command string in elevated shell"},
            {"-h, --help, /?, /h", "display this help and exit"}};
        static const struct cmd_help_spec spec = {"krnl", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
        cmd__print_help(&spec);
        return 0;
    }
    bool is_interactive = (strcmp(argv[1], "-i") == 0 || strcmp(argv[1], "-s") == 0 || cmd__match_slash_ci(argv[1], "i") || cmd__match_slash_ci(argv[1], "s"));
    if (is_interactive && ruid == 0)
    {
        cmd__err("krnl", "already running in an elevated root shell (type 'exit' to return)");
        return 1;
    }
    if (ruid != 0)
    {
        char role[32] = {0};
        if (ini_get_string(USERS_CONF, cur_user, "role", role, sizeof(role), "") != 0 || strcmp(role, "admin") != 0)
        {
            cmd__err("krnl", "%s is not in the krnlers file; this incident will be reported", cur_user);
            return 1;
        }
        char stored_hash[160] = {0};
        if (ini_get_string(USERS_CONF, cur_user, "password", stored_hash, sizeof(stored_hash), "") != 0 || stored_hash[0] == '\0')
        {
            explicit_bzero(stored_hash, sizeof(stored_hash));
            cmd__err("krnl", "no password record found for %s", cur_user);
            return 1;
        }
        printf("krnl: password for %s: ", cur_user);
        char entered[128] = {0};
        if (cmd__read_password(entered, sizeof(entered)) != 0)
        {
            explicit_bzero(stored_hash, sizeof(stored_hash));
            return 130;
        }
        int auth_res = argon2id_verify_encoded(entered, stored_hash);
        explicit_bzero(entered, sizeof(entered));
        explicit_bzero(stored_hash, sizeof(stored_hash));
        if (auth_res != 0)
        {
            cmd__err("krnl", "1 incorrect password attempt");
            return 1;
        }
    }
    if (setuid(0) != 0)
    {
        cmd__err("krnl", "failed to elevate UID to 0");
        return 1;
    }
    scrub_env_allowlist();
    setenv("PATH", "/System/Commands", 1);
    setenv("USER", "root", 1);
    setenv("HOME", "/Users/root", 1);
    if (strcmp(argv[1], "-c") == 0 || cmd__match_slash_ci(argv[1], "c"))
    {
        char shell_line[512] = {0};
        for (int i = 2; i < argc; i++)
        {
            if (i > 2)
                strncat(shell_line, " ", sizeof(shell_line) - strlen(shell_line) - 1);
            strncat(shell_line, argv[i], sizeof(shell_line) - strlen(shell_line) - 1);
        }
        char *sh_argv[] = {"shell", "-c", shell_line, NULL};
        execve("/System/shell.elf", sh_argv, environ);
        cmd__err("krnl", "failed to execute elevated shell");
        return 1;
    }
    if (is_interactive)
    {
        if (chdir("/Users/root") != 0)
            chdir("/");
        setenv("KRNL_ELEVATED", "1", 1);
        char *sh_argv[] = {"shell", NULL};
        execve("/System/shell.elf", sh_argv, environ);
        cmd__err("krnl", "failed to launch interactive root shell");
        return 1;
    }
    const char *cmd_name = resolve_cmd_alias(argv[1]);
    int start_idx = 2;
    char cmd_path[256];
    cmd_path[0] = '\0';
    if (strchr(cmd_name, '/') || strchr(cmd_name, '\\') || (cmd_name[0] && cmd_name[1] == ':'))
    {
        strncpy(cmd_path, cmd_name, sizeof(cmd_path) - 1);
        cmd_path[sizeof(cmd_path) - 1] = '\0';
    }
    else
    {
        snprintf(cmd_path, sizeof(cmd_path), "/System/Commands/%s.elf", cmd_name);
        int fd = open(cmd_path, 0);
        if (fd < 0)
        {
            snprintf(cmd_path, sizeof(cmd_path), "/System/Commands/%s", cmd_name);
            fd = open(cmd_path, 0);
        }
        if (fd < 0)
        {
            snprintf(cmd_path, sizeof(cmd_path), "/System/%s.elf", cmd_name);
            fd = open(cmd_path, 0);
        }
        if (fd >= 0)
        {
            close(fd);
        }
    }
    char *exec_argv[64];
    int narg = 0;
    exec_argv[narg++] = argv[1];
    for (int i = start_idx; i < argc && narg < 63; i++)
    {
        exec_argv[narg++] = argv[i];
    }
    exec_argv[narg] = NULL;
    execve(cmd_path, exec_argv, environ);
    cmd__err("krnl", "command '%s' not found", cmd_name);
    return 1;
}

// end