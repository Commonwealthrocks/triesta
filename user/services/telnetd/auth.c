// auth.c
// last updated: 17/11/2026
#include "telnetd.h"
#include <crypto/argon2id.h>
#include <ini.h>
#define USERS_CONF "/System/Configuration/users.ini"
int telnet__auth(int sock, char *out_username, int max_len, int *out_uid)
{
    if (!out_username || max_len <= 1 || !out_uid)
        return -err_inval;
    char user[64] = {0};
    char pass[128] = {0};
    telnet__send_str(sock, "login: ");
    if (telnet__read_line(sock, user, sizeof(user), true) <= 0)
        return -err_io;
    int len = (int)strlen(user);
    while (len > 0 && (user[len - 1] == ' ' || user[len - 1] == '\r' || user[len - 1] == '\n'))
        user[--len] = '\0';
    if (len == 0)
        return -err_inval;
    int uid = ini_get_int(USERS_CONF, user, "uid", -1, 0, 65535);
    bool is_nologin = ini_get_bool(USERS_CONF, user, "nologin", 0) != 0;
    if (uid < 0 || uid == 0 || strcmp(user, "root") == 0)
    {
        // reject unknown accounts and direct remote root logins
        sleep(200);
        telnet__send_str(sock, "Login incorrect.\r\n");
        return -err_acces;
    }
    if (is_nologin)
    {
        sleep(200);
        telnet__send_str(sock, "This account is currently not available.\r\n");
        return -err_acces;
    }
    char stored_hash[160] = {0};
    ini_get_string(USERS_CONF, user, "password", stored_hash, sizeof(stored_hash), "");
    if (stored_hash[0] == '\0')
    {
        // refuse passwordless remote login
        sleep(200);
        telnet__send_str(sock, "Login incorrect.\r\n");
        return -err_acces;
    }
    telnet__send_str(sock, "Password: ");
    if (telnet__read_line(sock, pass, sizeof(pass), false) < 0)
    {
        explicit_bzero(pass, sizeof(pass));
        explicit_bzero(stored_hash, sizeof(stored_hash));
        return -err_io;
    }
    int plen = (int)strlen(pass);
    while (plen > 0 && (pass[plen - 1] == '\r' || pass[plen - 1] == '\n'))
        pass[--plen] = '\0';
    bool is_ok = (argon2id_verify_encoded(pass, stored_hash) == 0);
    explicit_bzero(pass, sizeof(pass));
    explicit_bzero(stored_hash, sizeof(stored_hash));
    if (!is_ok)
    {
        sleep(200);
        telnet__send_str(sock, "Login incorrect.\r\n");
        return -err_acces;
    }
    strncpy(out_username, user, (usize)(max_len - 1));
    out_username[max_len - 1] = '\0';
    *out_uid = uid;
    return 0;
}

// end