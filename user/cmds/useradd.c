// useradd.c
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
static void print_help(void)
{
    static const char *const usage[] = {"useradd [options] <username>"};
    static const struct cmd_opt_doc opts[] = {
        {"-u, /u <UID>", "specify numerical user ID (default: auto)"},
        {"-r, /r <role>", "specify user role ('user' or 'admin')"},
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"useradd", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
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
        cmd__usage_err("useradd", "missing username operand");
        return 1;
    }
    if (is_help_flag(argv[1]))
    {
        print_help();
        return 0;
    }
    if (getuid() != 0)
    {
        cmd__err("useradd", "permission denied; root privileges required (try 'krnl useradd')");
        return 1;
    }
    const char *username = NULL;
    int custom_uid = -1;
    const char *role = "user";
    for (int i = 1; i < argc; i++)
    {
        if (is_help_flag(argv[i]))
        {
            print_help();
            return 0;
        }
        if ((strcmp(argv[i], "-u") == 0 || cmd__match_slash_ci(argv[i], "u")) && i + 1 < argc)
        {
            char *endp = NULL;
            long v = strtol(argv[++i], &endp, 10);
            if (!endp || *endp != '\0' || v < 0 || v > 65534)
            {
                cmd__err("useradd", "invalid UID '%s'", argv[i]);
                return 1;
            }
            custom_uid = (int)v;
        }
        else if ((strcmp(argv[i], "-r") == 0 || cmd__match_slash_ci(argv[i], "r")) && i + 1 < argc)
            role = argv[++i];
        else if (!is_switch_or_flag(argv[i]))
            username = argv[i];
    }
    if (!username || username[0] == '\0')
    {
        cmd__err("useradd", "username must be specified");
        return 1;
    }
    usize ulen = strlen(username);
    if (ulen > 30)
    {
        cmd__err("useradd", "username too long (max 30 characters)");
        return 1;
    }
    for (usize i = 0; i < ulen; i++)
    {
        char c = username[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
        {
            cmd__err("useradd", "invalid character '%c' in username", c);
            return 1;
        }
    }
    if (ini_get_int(USERS_CONF, username, "uid", -1, 0, 65535) >= 0)
    {
        cmd__err("useradd", "user '%s' already exists", username);
        return 1;
    }
    int uid = (custom_uid >= 0) ? custom_uid : grp_next_uid();
    printf("enter password for '%s' (press ENTER for no password): ", username);
    char pass[128] = {0};
    if (cmd__read_password(pass, sizeof(pass)) != 0)
        return 130;
    char pass_encoded[ARGON2ID_ENCODED_LEN] = {0};
    if (pass[0] != '\0')
    {
        printf("retype password: ");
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
            cmd__err("useradd", "passwords do not match");
            return 1;
        }
        u8 salt[ARGON2ID_SALTLEN];
        if (getentropy(salt, ARGON2ID_SALTLEN) != 0)
        {
            explicit_bzero(pass, sizeof(pass));
            cmd__err("useradd", "CSPRNG failure gathering salt");
            return 1;
        }
        u8 hash[ARGON2ID_HASHLEN];
        int hres = argon2id_hash(pass, strlen(pass), salt, ARGON2ID_SALTLEN, hash);
        explicit_bzero(pass, sizeof(pass));
        if (hres != 0)
        {
            explicit_bzero(hash, sizeof(hash));
            explicit_bzero(salt, sizeof(salt));
            cmd__err("useradd", "cryptographic error in Argon2id");
            return 1;
        }
        argon2id_encode(hash, ARGON2ID_HASHLEN, salt, ARGON2ID_SALTLEN, pass_encoded);
        explicit_bzero(hash, sizeof(hash));
        explicit_bzero(salt, sizeof(salt));
    }
    char uid_str[32];
    snprintf(uid_str, sizeof(uid_str), "%d", uid);
    int wrc = (ini_set_string(USERS_CONF, username, "uid", uid_str) != 0 || ini_set_string(USERS_CONF, username, "role", role) != 0 || ini_set_string(USERS_CONF, username, "password", pass_encoded) != 0) ? -1 : 0;
    explicit_bzero(pass_encoded, sizeof(pass_encoded));
    if (wrc != 0)
    {
        cmd__err("useradd", "failed to write record to %s", USERS_CONF);
        return 1;
    }
    char home_dir[128];
    snprintf(home_dir, sizeof(home_dir), "/Users/%s", username);
    mkdir(home_dir, 0700);
    chown(home_dir, (u32)uid, (u32)uid);
    char desktop_dir[128];
    snprintf(desktop_dir, sizeof(desktop_dir), "/Users/%s/Desktop", username);
    mkdir(desktop_dir, 0755);
    chown(desktop_dir, (u32)uid, (u32)uid);
    cmd__info("useradd", "user '%s' (UID %d, role '%s') created successfully", username, uid, role);
    return 0;
}

// end