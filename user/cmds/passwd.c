// passwd.c
// last updated: 25/11/2026
#include <crypto/argon2id.h>
#include <ini.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#define USERS_CONF "/System/Configuration/users.ini"
static void print_help(void)
{
    static const char *const usage[] = {"passwd [options] [username]"};
    static const struct cmd_opt_doc opts[] = {
        {"-d, /d", "delete or clear password (root only)"},
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"passwd", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    int ruid = getuid();
    char cur_user[32] = {0};
    getusername(cur_user, sizeof(cur_user));
    if (cur_user[0] == '\0')
        cmd__uid_to_name((u32)ruid, cur_user, sizeof(cur_user));
    const char *target_user = cur_user;
    bool is_delete = false;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "/?") == 0 || strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0)
        {
            print_help();
            return 0;
        }
        if (strcmp(argv[i], "-d") == 0 || strcmp(argv[i], "/d") == 0)
            is_delete = true;
        else if (argv[i][0] != '-' && argv[i][0] != '/')
            target_user = argv[i];
    }
    if (strcmp(target_user, cur_user) != 0 && ruid != 0)
    {
        cmd__err("passwd", "only administrator (root) can change passwords for other users");
        return 1;
    }
    int target_uid = ini_get_int(USERS_CONF, target_user, "uid", -1, 0, 65535);
    if (target_uid < 0)
    {
        cmd__err("passwd", "user '%s' does not exist", target_user);
        return 1;
    }
    if (is_delete)
    {
        if (ruid != 0)
        {
            cmd__err("passwd", "only administrator (root) can delete passwords");
            return 1;
        }
        if (ini_set_string(USERS_CONF, target_user, "password", "") != 0)
        {
            cmd__err("passwd", "error updating %s", USERS_CONF);
            return 1;
        }
        cmd__info("passwd", "password deleted for '%s'", target_user);
        return 0;
    }
    if (ruid != 0)
    {
        char stored_hash[160] = {0};
        ini_get_string(USERS_CONF, cur_user, "password", stored_hash, sizeof(stored_hash), "");
        if (stored_hash[0] != '\0')
        {
            printf("current password: ");
            char old_pass[128] = {0};
            if (cmd__read_password(old_pass, sizeof(old_pass)) != 0)
            {
                explicit_bzero(stored_hash, sizeof(stored_hash));
                return 130;
            }
            bool is_ok = (argon2id_verify_encoded(old_pass, stored_hash) == 0);
            explicit_bzero(old_pass, sizeof(old_pass));
            explicit_bzero(stored_hash, sizeof(stored_hash));
            if (!is_ok)
            {
                cmd__err("passwd", "authentication failure");
                return 1;
            }
        }
        explicit_bzero(stored_hash, sizeof(stored_hash));
    }
    printf("new password: ");
    char new_pass[128] = {0};
    if (cmd__read_password(new_pass, sizeof(new_pass)) != 0)
        return 130;
    printf("retype new password: ");
    char confirm_pass[128] = {0};
    if (cmd__read_password(confirm_pass, sizeof(confirm_pass)) != 0)
    {
        explicit_bzero(new_pass, sizeof(new_pass));
        return 130;
    }
    bool is_mismatch = (strcmp(new_pass, confirm_pass) != 0);
    explicit_bzero(confirm_pass, sizeof(confirm_pass));
    if (is_mismatch)
    {
        explicit_bzero(new_pass, sizeof(new_pass));
        cmd__err("passwd", "passwords do not match");
        return 1;
    }
    if (new_pass[0] == '\0')
    {
        if (ruid != 0)
        {
            cmd__err("passwd", "password cannot be empty");
            return 1;
        }
        ini_set_string(USERS_CONF, target_user, "password", "");
        cmd__info("passwd", "password cleared for user '%s'", target_user);
        return 0;
    }
    u8 salt[ARGON2ID_SALTLEN];
    if (getentropy(salt, ARGON2ID_SALTLEN) != 0)
    {
        explicit_bzero(new_pass, sizeof(new_pass));
        cmd__err("passwd", "CSPRNG failure gathering salt");
        return 1;
    }
    u8 hash[ARGON2ID_HASHLEN];
    int hres = argon2id_hash(new_pass, strlen(new_pass), salt, ARGON2ID_SALTLEN, hash);
    explicit_bzero(new_pass, sizeof(new_pass));
    if (hres != 0)
    {
        explicit_bzero(hash, sizeof(hash));
        explicit_bzero(salt, sizeof(salt));
        cmd__err("passwd", "cryptographic failure in Argon2id");
        return 1;
    }
    char encoded[ARGON2ID_ENCODED_LEN];
    argon2id_encode(hash, ARGON2ID_HASHLEN, salt, ARGON2ID_SALTLEN, encoded);
    explicit_bzero(hash, sizeof(hash));
    explicit_bzero(salt, sizeof(salt));
    int wres = ini_set_string(USERS_CONF, target_user, "password", encoded);
    explicit_bzero(encoded, sizeof(encoded));
    if (wres != 0)
    {
        cmd__err("passwd", "failed to write user database");
        return 1;
    }
    cmd__info("passwd", "password updated successfully for '%s'", target_user);
    return 0;
}

// end