// passwd.c
// last updated: 17/11/2026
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
    printf("Usage: passwd [options] [username]\n");
    printf("Change password for a user account.\n\n");
    printf("Options:\n");
    printf("  -d, /d       Delete/clear password (root only)\n");
    printf("  -h, /?       Display this help information\n\n");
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
        printf("passwd: only administrator (root) can change passwords for other users.\n\n");
        return 1;
    }
    int target_uid = ini_get_int(USERS_CONF, target_user, "uid", -1, 0, 65535);
    if (target_uid < 0)
    {
        printf("passwd: user '%s' does not exist.\n\n", target_user);
        return 1;
    }
    if (is_delete)
    {
        if (ruid != 0)
        {
            printf("passwd: only administrator (root) can delete passwords.\n\n");
            return 1;
        }
        if (ini_set_string(USERS_CONF, target_user, "password", "") != 0)
        {
            printf("passwd: error updating %s\n\n", USERS_CONF);
            return 1;
        }
        printf("passwd: password deleted for '%s'.\n\n", target_user);
        return 0;
    }
    if (ruid != 0)
    {
        char stored_hash[160] = {0};
        ini_get_string(USERS_CONF, cur_user, "password", stored_hash, sizeof(stored_hash), "");
        if (stored_hash[0] != '\0')
        {
            printf("Current password: ");
            char old_pass[128] = {0};
            if (cmd__read_password(old_pass, sizeof(old_pass)) != 0)
                return 130;
            bool is_ok = (argon2id_verify_encoded(old_pass, stored_hash) == 0);
            explicit_bzero(old_pass, sizeof(old_pass));
            if (!is_ok)
            {
                printf("passwd: authentication failure\n\n");
                return 1;
            }
        }
    }
    printf("New password: ");
    char new_pass[128] = {0};
    if (cmd__read_password(new_pass, sizeof(new_pass)) != 0)
        return 130;
    printf("Retype new password: ");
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
        printf("passwd: passwords do not match.\n\n");
        return 1;
    }
    if (new_pass[0] == '\0')
    {
        ini_set_string(USERS_CONF, target_user, "password", "");
        printf("passwd: password cleared for user '%s'.\n\n", target_user);
        return 0;
    }
    u8 salt[ARGON2ID_SALTLEN];
    if (getentropy(salt, ARGON2ID_SALTLEN) != 0)
    {
        explicit_bzero(new_pass, sizeof(new_pass));
        printf("passwd: CSPRNG failure gathering salt.\n\n");
        return 1;
    }
    u8 hash[ARGON2ID_HASHLEN];
    int hres = argon2id_hash(new_pass, strlen(new_pass), salt, ARGON2ID_SALTLEN, hash);
    explicit_bzero(new_pass, sizeof(new_pass));
    if (hres != 0)
    {
        explicit_bzero(hash, sizeof(hash));
        explicit_bzero(salt, sizeof(salt));
        printf("passwd: cryptographic failure in Argon2id\n\n");
        return 1;
    }
    char encoded[ARGON2ID_ENCODED_LEN];
    argon2id_encode(hash, ARGON2ID_HASHLEN, salt, ARGON2ID_SALTLEN, encoded);
    explicit_bzero(hash, sizeof(hash));
    explicit_bzero(salt, sizeof(salt));
    if (ini_set_string(USERS_CONF, target_user, "password", encoded) != 0)
    {
        printf("passwd: failed to write user database\n\n");
        return 1;
    }
    printf("passwd: password updated successfully for '%s'.\n\n", target_user);
    return 0;
}

// end