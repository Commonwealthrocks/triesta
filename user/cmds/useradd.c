// useradd.c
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
    printf("Usage: useradd [options] <username>\n");
    printf("Create a new user account on TriestaOS.\n\n");
    printf("Options:\n");
    printf("  -u, /u <UID>     Specify numerical user ID (default: auto)\n");
    printf("  -r, /r <role>    Specify user role: 'user' or 'admin' (default: user)\n");
    printf("  -h, /?           Display this help information\n\n");
}
static int grp_next_uid(void)
{
    int max_uid = 999;
    char content[4096];
    int fd = open(USERS_CONF, 0);
    if (fd >= 0)
    {
        int len = read(fd, content, sizeof(content) - 1);
        close(fd);
        if (len > 0)
        {
            content[len] = '\0';
            char *p = content;
            while ((p = strstr(p, "uid=")))
            {
                p += 4;
                int val = atoi(p);
                if (val > max_uid && val < 65000)
                    max_uid = val;
            }
        }
    }
    return max_uid + 1;
}
int main(int argc, char **argv)
{
    if (argc < 2)
    {
        print_help();
        return 1;
    }
    if (strcmp(argv[1], "/?") == 0 || strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)
    {
        print_help();
        return 0;
    }
    if (getuid() != 0)
    {
        printf("useradd: permission denied; root privileges required (try 'krnl useradd').\n\n");
        return 1;
    }
    const char *username = NULL;
    int custom_uid = -1;
    const char *role = "user";
    for (int i = 1; i < argc; i++)
    {
        if ((strcmp(argv[i], "-u") == 0 || strcmp(argv[i], "/u") == 0) && i + 1 < argc)
            custom_uid = atoi(argv[++i]);
        else if ((strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "/r") == 0) && i + 1 < argc)
            role = argv[++i];
        else if (argv[i][0] != '-' && argv[i][0] != '/')
            username = argv[i];
    }
    if (!username || username[0] == '\0')
    {
        printf("useradd: username must be specified.\n\n");
        return 1;
    }
    usize ulen = strlen(username);
    if (ulen > 30)
    {
        printf("useradd: username too long (max 30 characters).\n\n");
        return 1;
    }
    for (usize i = 0; i < ulen; i++)
    {
        char c = username[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
        {
            printf("useradd: invalid character '%c' in username.\n\n", c);
            return 1;
        }
    }
    if (ini_get_int(USERS_CONF, username, "uid", -1, 0, 65535) >= 0)
    {
        printf("useradd: user '%s' already exists.\n", username);
        return 1;
    }
    int uid = (custom_uid >= 0) ? custom_uid : grp_next_uid();
    printf("Enter password for '%s' (press ENTER for no password): ", username);
    char pass[128] = {0};
    if (cmd__read_password(pass, sizeof(pass)) != 0)
        return 130;
    char pass_encoded[ARGON2ID_ENCODED_LEN] = {0};
    if (pass[0] != '\0')
    {
        printf("Retype password: ");
        char confirm[128] = {0};
        if (cmd__read_password(confirm, sizeof(confirm)) != 0)
        {
            explicit_bzero(pass, sizeof(pass));
            return 130;
        }
        bool is_match = (strcmp(pass, confirm) == 0);
        explicit_bzero(confirm, sizeof(confirm));
        if (!is_match)
        {
            explicit_bzero(pass, sizeof(pass));
            printf("useradd: passwords do not match.\n\n");
            return 1;
        }
        u8 salt[ARGON2ID_SALTLEN];
        if (getentropy(salt, ARGON2ID_SALTLEN) != 0)
        {
            explicit_bzero(pass, sizeof(pass));
            printf("useradd: CSPRNG failure gathering salt.\n\n");
            return 1;
        }
        u8 hash[ARGON2ID_HASHLEN];
        int hres = argon2id_hash(pass, strlen(pass), salt, ARGON2ID_SALTLEN, hash);
        explicit_bzero(pass, sizeof(pass));
        if (hres != 0)
        {
            explicit_bzero(hash, sizeof(hash));
            explicit_bzero(salt, sizeof(salt));
            printf("useradd: cryptographic error in Argon2id\n\n");
            return 1;
        }
        argon2id_encode(hash, ARGON2ID_HASHLEN, salt, ARGON2ID_SALTLEN, pass_encoded);
        explicit_bzero(hash, sizeof(hash));
        explicit_bzero(salt, sizeof(salt));
    }
    char uid_str[32];
    snprintf(uid_str, sizeof(uid_str), "%d", uid);
    if (ini_set_string(USERS_CONF, username, "uid", uid_str) != 0 || ini_set_string(USERS_CONF, username, "role", role) != 0 || ini_set_string(USERS_CONF, username, "password", pass_encoded) != 0)
    {
        printf("useradd: failed to write record to %s\n\n", USERS_CONF);
        return 1;
    }
    char home_dir[128];
    snprintf(home_dir, sizeof(home_dir), "/Users/%s", username);
    mkdir(home_dir, 0755);
    chown(home_dir, (u32)uid, (u32)uid);
    char desktop_dir[128];
    snprintf(desktop_dir, sizeof(desktop_dir), "/Users/%s/Desktop", username);
    mkdir(desktop_dir, 0755);
    chown(desktop_dir, (u32)uid, (u32)uid);
    printf("useradd: user '%s' (UID %d, role '%s') created successfully.\n\n", username, uid, role);
    return 0;
}

// end