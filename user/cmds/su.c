// su.c
// last updated: 04/12/2026
#include <crypto/argon2id.h>
#include <ini.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#define USERS_CONF "/System/Configuration/users.ini"
static void build_clean_envp(char *out_envp[16], const char *target_user, const char *home, char user_kv[64], char home_kv[160])
{
    int n = 0;
    static const char *const allow[] = {"TERM=", "LANG=", "TZ="};
    if (environ)
    {
        for (int i = 0; environ[i] && n < 8; i++)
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
    snprintf(user_kv, 64, "USER=%s", target_user);
    snprintf(home_kv, 160, "HOME=%s", home);
    out_envp[n++] = "PATH=/System/Commands";
    out_envp[n++] = user_kv;
    out_envp[n++] = home_kv;
    out_envp[n] = NULL;
}
int main(int argc, char **argv)
{
    if (argc > 1 && is_help_flag(argv[1]))
    {
        static const char *const usage[] = {"su [options] [username]"};
        static const struct cmd_opt_doc opts[] = {
            {"-h, --help, /?, /h", "display this help and exit"}};
        static const struct cmd_help_spec spec = {"su", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
        cmd__print_help(&spec);
        return 0;
    }
    const char *target_user = (argc > 1) ? argv[1] : "root";
    int ruid = getuid();
    int target_uid = ini_get_int(USERS_CONF, target_user, "uid", -1, 0, 65535);
    if (target_uid < 0)
    {
        cmd__err("su", "user '%s' does not exist", target_user);
        return 1;
    }
    int target_gid = ini_get_int(USERS_CONF, target_user, "gid", target_uid, 0, 65535);
    if (ini_get_bool(USERS_CONF, target_user, "nologin", 0))
    {
        cmd__err("su", "this account is currently not available");
        return 1;
    }
    if (ruid != 0)
    {
        char role[32] = {0};
        ini_get_string(USERS_CONF, target_user, "role", role, sizeof(role), "user");
        char stored_hash[160] = {0};
        ini_get_string(USERS_CONF, target_user, "password", stored_hash, sizeof(stored_hash), "");
        if (stored_hash[0] == '\0')
        {
            explicit_bzero(stored_hash, sizeof(stored_hash));
            if (target_uid == 0 || strcmp(role, "admin") == 0)
            {
                cmd__err("su", "authentication failure (no password configured)");
                return 1;
            }
        }
        else
        {
            printf("password: ");
            char pass[128] = {0};
            if (cmd__read_password(pass, sizeof(pass)) != 0)
            {
                explicit_bzero(stored_hash, sizeof(stored_hash));
                return 130;
            }
            bool is_ok = (argon2id_verify_encoded(pass, stored_hash) == 0);
            explicit_bzero(pass, sizeof(pass));
            explicit_bzero(stored_hash, sizeof(stored_hash));
            if (!is_ok)
            {
                cmd__err("su", "authentication failure");
                return 1;
            }
        }
    }
    gid_t g = (gid_t)target_gid;
    if (setgroups(1, &g) != 0 || setgid((gid_t)target_gid) != 0 || setuser(target_uid, target_user) != 0)
    {
        cmd__err("su", "setuid failed for UID %d", target_uid);
        return 1;
    }
    cmd__info("su", "switched session to '%s' (UID %d)", target_user, target_uid);
    char home[128];
    if (target_uid == 0)
        strcpy(home, "/Users/root");
    else
        snprintf(home, sizeof(home), "/Users/%s", target_user);
    char user_kv[64];
    char home_kv[160];
    char *clean_envp[16];
    build_clean_envp(clean_envp, target_user, home, user_kv, home_kv);
    if (chdir(home) != 0)
        chdir("/");
    char *sh_argv[] = {"shell", NULL};
    execve("/System/shell.elf", sh_argv, clean_envp);
    cmd__err("su", "failed to launch shell");
    return 1;
}

// end