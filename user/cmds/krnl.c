// krnl.c
// last updated: 26/12/2026
#include <crypto/argon2id.h>
#include <errno.h>
#include <ini.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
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
static void build_clean_envp(char *out_envp[16], bool is_interactive)
{
    int n = 0;
    static const char *const allow[] = {
        "TERM=", "PWD=", "LANG=", "TZ=",
        "TRIESTA_PATH_DISPLAY="};
    if (environ)
    {
        for (int i = 0; environ[i] && n < 10; i++)
        {
            for (usize j = 0; j < sizeof(allow) / sizeof(allow[0]); j++)
            {
                usize alen = strlen(allow[j]);
                if (strncmp(environ[i], allow[j], alen) == 0)
                {
                    out_envp[n++] = environ[i];
                    break;
                }
            }
        }
    }
    out_envp[n++] = "PATH=/System/Commands";
    out_envp[n++] = "USER=root";
    out_envp[n++] = "HOME=/Users/root";
    if (is_interactive)
        out_envp[n++] = "KRNL_ELEVATED=1";
    out_envp[n] = NULL;
}
static int try_exec_with_script_fallback(const char *path, char *const argv[], char *const envp[])
{
    execve(path, argv, envp);
    int saved_err = errno;
    if (saved_err == ENOEXEC)
    {
        int cnt = 0;
        while (argv[cnt])
            cnt++;
        char **sh_argv = (char **)malloc((usize)(cnt + 3) * sizeof(*sh_argv));
        if (!sh_argv)
            return ENOMEM;
        int si = 0;
        sh_argv[si++] = "shell";
        sh_argv[si++] = (char *)path;
        for (int i = 1; i < cnt; i++)
            sh_argv[si++] = argv[i];
        sh_argv[si] = NULL;
        execve("/System/shell.elf", sh_argv, envp);
        free(sh_argv);
    }
    return saved_err;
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
            "krnl [-i | -s]"};
        static const struct cmd_opt_doc opts[] = {
            {"-i, -s", "launch an interactive root shell"},
            {"-c <cmd>", "execute command string in elevated shell"},
            {"-h, --help", "display this help and exit"}};
        static const struct cmd_help_spec spec = {"krnl", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
        cmd__print_help(&spec);
        return 0;
    }
    bool is_interactive = (strcmp(argv[1], "-i") == 0 || strcmp(argv[1], "-s") == 0);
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
    gid_t root_gid = 0;
    if (setgroups(1, &root_gid) != 0 || setgid(0) != 0 || setuid(0) != 0)
    {
        cmd__err("krnl", "failed to elevate credentials to root");
        return 1;
    }
    char *clean_envp[16];
    build_clean_envp(clean_envp, is_interactive);
    if (strcmp(argv[1], "-c") == 0)
    {
        usize slen = 1;
        for (int i = 2; i < argc; i++)
            slen += strlen(argv[i]) + 1;
        char *shell_line = (char *)malloc(slen);
        if (!shell_line)
        {
            cmd__err("krnl", "out of memory");
            return 1;
        }
        shell_line[0] = '\0';
        for (int i = 2; i < argc; i++)
        {
            if (i > 2)
                strcat(shell_line, " ");
            strcat(shell_line, argv[i]);
        }
        char *sh_argv[] = {"shell", "-c", shell_line, NULL};
        execve("/System/shell.elf", sh_argv, clean_envp);
        free(shell_line);
        cmd__err("krnl", "failed to execute elevated shell");
        return 1;
    }
    if (is_interactive)
    {
        if (chdir("/Users/root") != 0)
            chdir("/");
        char *sh_argv[] = {"shell", NULL};
        execve("/System/shell.elf", sh_argv, clean_envp);
        cmd__err("krnl", "failed to launch interactive root shell");
        return 1;
    }
    int cmd_idx = 1;
    if (strcmp(argv[1], "--") == 0)
    {
        if (argc < 3)
        {
            cmd__usage_err("krnl", "missing command");
            return 1;
        }
        cmd_idx = 2;
    }
    const char *raw_cmd = argv[cmd_idx];
    bool has_path_sep = (strchr(raw_cmd, '/') != NULL || (raw_cmd[0] && raw_cmd[1] == ':'));
    const char *cmd_name = has_path_sep ? raw_cmd : resolve_cmd_alias(raw_cmd);
    char **exec_argv = (char **)malloc((usize)(argc - cmd_idx + 2) * sizeof(*exec_argv));
    if (!exec_argv)
    {
        cmd__err("krnl", "out of memory");
        return 1;
    }
    int narg = 0;
    exec_argv[narg++] = (char *)cmd_name;
    for (int i = cmd_idx + 1; i < argc; i++)
        exec_argv[narg++] = argv[i];
    exec_argv[narg] = NULL;
    char cmd_path[PATH_MAX];
    cmd_path[0] = '\0';
    if (has_path_sep)
    {
        snprintf(cmd_path, sizeof(cmd_path), "%s", cmd_name);
        int err = try_exec_with_script_fallback(cmd_path, exec_argv, clean_envp);
        if (err == ENOENT)
        {
            snprintf(cmd_path, sizeof(cmd_path), "%s.elf", cmd_name);
            int err2 = try_exec_with_script_fallback(cmd_path, exec_argv, clean_envp);
            if (err2 != ENOENT)
                err = err2;
        }
        free(exec_argv);
        cmd__err_errno("krnl", err, "cannot execute '%s'", cmd_name);
        return (err == ENOENT) ? 127 : 126;
    }
    static const char *const search_fmts[] = {
        "/System/Commands/%s",
        "/System/Commands/%s.elf",
        "/System/%s.elf"};
    int last_err = ENOENT;
    for (usize i = 0; i < sizeof(search_fmts) / sizeof(search_fmts[0]); i++)
    {
        snprintf(cmd_path, sizeof(cmd_path), search_fmts[i], cmd_name);
        struct stat st;
        if (stat(cmd_path, &st) == 0 && !st.is_dir && !S_ISDIR(st.st_mode))
        {
            last_err = try_exec_with_script_fallback(cmd_path, exec_argv, clean_envp);
            free(exec_argv);
            cmd__err_errno("krnl", last_err, "cannot execute '%s'", cmd_path);
            return 126;
        }
    }
    free(exec_argv);
    struct stat cwd_st;
    char local_elf[PATH_MAX];
    snprintf(local_elf, sizeof(local_elf), "%s.elf", cmd_name);
    const char *local_hint = NULL;
    if (stat(cmd_name, &cwd_st) == 0 && !cwd_st.is_dir && !S_ISDIR(cwd_st.st_mode))
        local_hint = cmd_name;
    else if (stat(local_elf, &cwd_st) == 0 && !cwd_st.is_dir && !S_ISDIR(cwd_st.st_mode))
        local_hint = local_elf;
    if (local_hint)
        cmd__err("krnl", "command '%s' not found in system path (use 'krnl ./%s' to run from current directory)", cmd_name, local_hint);
    else
        cmd__err("krnl", "command '%s' not found", cmd_name);
    return 127;
}

// end