// su.c
// last updated: 24/11/2026
#include <crypto/argon2id.h>
#include <ini.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#define USERS_CONF "/System/Configuration/users.ini"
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
    if (ini_get_bool(USERS_CONF, target_user, "nologin", 0))
    {
        cmd__err("su", "this account is currently not available");
        return 1;
    }
    // root can su without a password
    if (ruid != 0)
    {
        char stored_hash[160] = {0};
        ini_get_string(USERS_CONF, target_user, "password", stored_hash, sizeof(stored_hash), "");
        if (stored_hash[0] == '\0')
        {
            cmd__err("su", "authentication failure (no password configured)");
            return 1;
        }
        printf("password: ");
        char pass[128] = {0};
        if (cmd__read_password(pass, sizeof(pass)) != 0)
            return 130;
        bool is_ok = (argon2id_verify_encoded(pass, stored_hash) == 0);
        explicit_bzero(pass, sizeof(pass));
        if (!is_ok)
        {
            cmd__err("su", "authentication failure");
            return 1;
        }
    }
    if (setuser(target_uid, target_user) != 0)
    {
        cmd__err("su", "setuid failed for UID %d", target_uid);
        return 1;
    }
    cmd__info("su", "switched session to '%s' (UID %d)", target_user, target_uid);
    char home[128];
    if (target_uid == 0)
    {
        strcpy(home, "/Users/root");
        setenv("PATH", "/System/Commands", 1);
    }
    else
        snprintf(home, sizeof(home), "/Users/%s", target_user);
    setenv("USER", target_user, 1);
    setenv("HOME", home, 1);
    if (chdir(home) != 0)
        chdir("/");
    return exec("/System/shell.elf");
}

// end