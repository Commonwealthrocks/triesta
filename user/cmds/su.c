// su.c
// last updated: 01/12/2026
#include <crypto/argon2id.h>
#include <ini.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#define USERS_CONF "/System/Configuration/users.ini"
static void scrub_env_allowlist(void)
{
    if (!environ)
        return;
    char *kept[8] = {0};
    int nkept = 0;
    static const char *const allow[] = {"TERM=", "LANG=", "TZ="};
    for (int i = 0; environ[i] && nkept < 7; i++)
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
    scrub_env_allowlist();
    cmd__info("su", "switched session to '%s' (UID %d)", target_user, target_uid);
    char home[128];
    if (target_uid == 0)
        strcpy(home, "/Users/root");
    else
        snprintf(home, sizeof(home), "/Users/%s", target_user);
    setenv("PATH", "/System/Commands", 1);
    setenv("USER", target_user, 1);
    setenv("HOME", home, 1);
    if (chdir(home) != 0)
        chdir("/");
    return exec("/System/shell.elf");
}

// end