// pwd.c
// last updated: 27/11/2026
#include <errno.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
static struct passwd pw_entry__;
static char pw_name_buf__[64];
static char pw_dir_buf__[128];
static char pw_passwd_buf__[4] = "x";
static char pw_gecos_buf__[64];
static char pw_shell_buf__[64] = "/System/shell.elf";
static FILE *pwent_fp__ = NULL;
static int pwent_fallback_idx__ = -1;
static char pwent_cur_name__[64];
static char pwent_cur_dir__[128];
static char pwent_cur_shell__[64];
static int pwent_cur_uid__ = -1;
static bool is_pwent_nologin__ = false;
static bool has_pwent_pending__ = false;
static struct passwd *fill_passwd(const char *name, uid_t uid, const char *dir_override, const char *shell_override, bool is_nologin)
{
    usize i = 0;
    while (name[i] && i + 1 < sizeof(pw_name_buf__))
    {
        pw_name_buf__[i] = name[i];
        pw_gecos_buf__[i] = name[i];
        i++;
    }
    pw_name_buf__[i] = '\0';
    pw_gecos_buf__[i] = '\0';
    if (dir_override && dir_override[0])
    {
        strncpy(pw_dir_buf__, dir_override, sizeof(pw_dir_buf__) - 1);
        pw_dir_buf__[sizeof(pw_dir_buf__) - 1] = '\0';
    }
    else if (strcmp(pw_name_buf__, "root") == 0)
        strcpy(pw_dir_buf__, "/");
    else
    {
        strcpy(pw_dir_buf__, "/Users/");
        usize base = strlen(pw_dir_buf__);
        usize j = 0;
        while (pw_name_buf__[j] && base + j + 1 < sizeof(pw_dir_buf__))
        {
            pw_dir_buf__[base + j] = pw_name_buf__[j];
            j++;
        }
        pw_dir_buf__[base + j] = '\0';
    }
    strcpy(pw_passwd_buf__, is_nologin ? "!" : "x");
    if (shell_override && shell_override[0])
    {
        strncpy(pw_shell_buf__, shell_override, sizeof(pw_shell_buf__) - 1);
        pw_shell_buf__[sizeof(pw_shell_buf__) - 1] = '\0';
    }
    else if (is_nologin)
        strcpy(pw_shell_buf__, "/sbin/nologin");
    else
        strcpy(pw_shell_buf__, "/System/shell.elf");
    pw_entry__.pw_name = pw_name_buf__;
    pw_entry__.pw_passwd = pw_passwd_buf__;
    pw_entry__.pw_uid = uid;
    pw_entry__.pw_gid = (gid_t)uid;
    pw_entry__.pw_gecos = pw_gecos_buf__;
    pw_entry__.pw_dir = pw_dir_buf__;
    pw_entry__.pw_shell = pw_shell_buf__;
    return &pw_entry__;
}
static struct passwd *lookup_users_ini(const char *target_name, uid_t target_uid, bool by_uid)
{
    FILE *f = fopen("/System/Configuration/users.ini", "r");
    if (f)
    {
        char line[256];
        char cur_name[64];
        char cur_dir[128];
        char cur_shell[64];
        int cur_uid = -1;
        bool is_cur_nologin = false;
        cur_name[0] = '\0';
        cur_dir[0] = '\0';
        cur_shell[0] = '\0';
        while (fgets(line, (int)sizeof(line), f))
        {
            usize len = strlen(line);
            while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
                line[--len] = '\0';
            if (line[0] == '[' && len > 2 && line[len - 1] == ']')
            {
                if (cur_name[0] && cur_uid >= 0)
                {
                    if ((!by_uid && strcmp(cur_name, target_name) == 0) || (by_uid && (uid_t)cur_uid == target_uid))
                    {
                        fclose(f);
                        return fill_passwd(cur_name, (uid_t)cur_uid, cur_dir, cur_shell, is_cur_nologin);
                    }
                }
                usize copy_len = len - 2;
                if (copy_len >= sizeof(cur_name))
                    copy_len = sizeof(cur_name) - 1;
                memcpy(cur_name, line + 1, copy_len);
                cur_name[copy_len] = '\0';
                cur_dir[0] = '\0';
                cur_shell[0] = '\0';
                cur_uid = -1;
                is_cur_nologin = false;
            }
            else if (strncmp(line, "uid=", 4) == 0)
                cur_uid = atoi(line + 4);
            else if (strncmp(line, "nologin=", 8) == 0)
                is_cur_nologin = atoi(line + 8) != 0;
            else if (strncmp(line, "dir=", 4) == 0)
            {
                strncpy(cur_dir, line + 4, sizeof(cur_dir) - 1);
                cur_dir[sizeof(cur_dir) - 1] = '\0';
            }
            else if (strncmp(line, "shell=", 6) == 0)
            {
                strncpy(cur_shell, line + 6, sizeof(cur_shell) - 1);
                cur_shell[sizeof(cur_shell) - 1] = '\0';
            }
        }
        fclose(f);
        if (cur_name[0] && cur_uid >= 0)
        {
            if ((!by_uid && strcmp(cur_name, target_name) == 0) || (by_uid && (uid_t)cur_uid == target_uid))
                return fill_passwd(cur_name, (uid_t)cur_uid, cur_dir, cur_shell, is_cur_nologin);
        }
    }
    if (!by_uid)
    {
        if (strcmp(target_name, "root") == 0)
            return fill_passwd("root", 0, "/", NULL, false);
        if (strcmp(target_name, "Common") == 0)
            return fill_passwd("Common", 1000, NULL, NULL, false);
        if (strcmp(target_name, "Guest") == 0)
            return fill_passwd("Guest", 1001, NULL, NULL, true);
        if (strcmp(target_name, "sshd") == 0)
            return fill_passwd("sshd", 74, "/System/Server/ssh-empty", NULL, true);
    }
    else
    {
        if (target_uid == 0)
            return fill_passwd("root", 0, "/", NULL, false);
        if (target_uid == 1000)
            return fill_passwd("Common", 1000, NULL, NULL, false);
        if (target_uid == 1001)
            return fill_passwd("Guest", 1001, NULL, NULL, true);
        if (target_uid == 74)
            return fill_passwd("sshd", 74, "/System/Server/ssh-empty", NULL, true);
    }
    return NULL;
}
struct passwd *getpwnam(const char *name)
{
    if (!name || !name[0])
        return NULL;
    return lookup_users_ini(name, 0, false);
}
struct passwd *getpwuid(uid_t uid)
{
    return lookup_users_ini(NULL, uid, true);
}
void endpwent(void)
{
    if (pwent_fp__)
    {
        fclose(pwent_fp__);
        pwent_fp__ = NULL;
    }
    pwent_fallback_idx__ = -1;
    pwent_cur_name__[0] = '\0';
    pwent_cur_dir__[0] = '\0';
    pwent_cur_shell__[0] = '\0';
    pwent_cur_uid__ = -1;
    is_pwent_nologin__ = false;
    has_pwent_pending__ = false;
}
void setpwent(void)
{
    endpwent();
    pwent_fp__ = fopen("/System/Configuration/users.ini", "r");
    if (!pwent_fp__)
        pwent_fallback_idx__ = 0;
}
struct passwd *getpwent(void)
{
    if (!pwent_fp__ && pwent_fallback_idx__ < 0)
        setpwent();
    if (!pwent_fp__)
    {
        static const char *fb_names__[4] = {"root", "Common", "Guest",
                                            "sshd"};
        static const uid_t fb_uids__[4] = {0, 1000, 1001, 74};
        static const bool fb_nologin__[4] = {false, false, true, true};
        static const char *fb_dirs__[4] = {"/", NULL, NULL,
                                           "/System/Server/ssh-empty"};
        if (pwent_fallback_idx__ >= 0 && pwent_fallback_idx__ < 4)
        {
            int idx = pwent_fallback_idx__++;
            return fill_passwd(fb_names__[idx], fb_uids__[idx], fb_dirs__[idx], NULL, fb_nologin__[idx]);
        }
        return NULL;
    }
    char line[256];
    while (fgets(line, (int)sizeof(line), pwent_fp__))
    {
        usize len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (line[0] == '[' && len > 2 && line[len - 1] == ']')
        {
            struct passwd *ready = NULL;
            if (has_pwent_pending__ && pwent_cur_name__[0] && pwent_cur_uid__ >= 0)
                ready = fill_passwd(pwent_cur_name__, (uid_t)pwent_cur_uid__, pwent_cur_dir__, pwent_cur_shell__, is_pwent_nologin__);
            usize copy_len = len - 2;
            if (copy_len >= sizeof(pwent_cur_name__))
                copy_len = sizeof(pwent_cur_name__) - 1;
            memcpy(pwent_cur_name__, line + 1, copy_len);
            pwent_cur_name__[copy_len] = '\0';
            pwent_cur_dir__[0] = '\0';
            pwent_cur_shell__[0] = '\0';
            pwent_cur_uid__ = -1;
            is_pwent_nologin__ = false;
            has_pwent_pending__ = true;
            if (ready)
                return ready;
        }
        else if (strncmp(line, "uid=", 4) == 0)
            pwent_cur_uid__ = atoi(line + 4);
        else if (strncmp(line, "nologin=", 8) == 0)
            is_pwent_nologin__ = atoi(line + 8) != 0;
        else if (strncmp(line, "dir=", 4) == 0)
        {
            strncpy(pwent_cur_dir__, line + 4, sizeof(pwent_cur_dir__) - 1);
            pwent_cur_dir__[sizeof(pwent_cur_dir__) - 1] = '\0';
        }
        else if (strncmp(line, "shell=", 6) == 0)
        {
            strncpy(pwent_cur_shell__, line + 6, sizeof(pwent_cur_shell__) - 1);
            pwent_cur_shell__[sizeof(pwent_cur_shell__) - 1] = '\0';
        }
    }
    if (has_pwent_pending__ && pwent_cur_name__[0] && pwent_cur_uid__ >= 0)
    {
        has_pwent_pending__ = false;
        return fill_passwd(pwent_cur_name__, (uid_t)pwent_cur_uid__, pwent_cur_dir__, pwent_cur_shell__, is_pwent_nologin__);
    }
    return NULL;
}
static int copy_passwd_r(const struct passwd *src, struct passwd *pwd, char *buf, size_t buflen, struct passwd **result)
{
    if (!result)
        return EINVAL;
    *result = NULL;
    if (!src)
        return 0;
    if (!pwd || !buf)
        return EINVAL;
    usize n_len = strlen(src->pw_name ? src->pw_name : "") + 1;
    usize p_len = strlen(src->pw_passwd ? src->pw_passwd : "") + 1;
    usize g_len = strlen(src->pw_gecos ? src->pw_gecos : "") + 1;
    usize d_len = strlen(src->pw_dir ? src->pw_dir : "") + 1;
    usize s_len = strlen(src->pw_shell ? src->pw_shell : "") + 1;
    if (n_len + p_len + g_len + d_len + s_len > buflen)
        return ERANGE;
    char *cur = buf;
    memcpy(cur, src->pw_name ? src->pw_name : "", n_len);
    pwd->pw_name = cur;
    cur += n_len;
    memcpy(cur, src->pw_passwd ? src->pw_passwd : "", p_len);
    pwd->pw_passwd = cur;
    cur += p_len;
    memcpy(cur, src->pw_gecos ? src->pw_gecos : "", g_len);
    pwd->pw_gecos = cur;
    cur += g_len;
    memcpy(cur, src->pw_dir ? src->pw_dir : "", d_len);
    pwd->pw_dir = cur;
    cur += d_len;
    memcpy(cur, src->pw_shell ? src->pw_shell : "", s_len);
    pwd->pw_shell = cur;
    pwd->pw_uid = src->pw_uid;
    pwd->pw_gid = src->pw_gid;
    *result = pwd;
    return 0;
}
int getpwnam_r(const char *name, struct passwd *pwd, char *buf, size_t buflen, struct passwd **result)
{
    return copy_passwd_r(getpwnam(name), pwd, buf, buflen, result);
}
int getpwuid_r(uid_t uid, struct passwd *pwd, char *buf, size_t buflen, struct passwd **result)
{
    return copy_passwd_r(getpwuid(uid), pwd, buf, buflen, result);
}

// end