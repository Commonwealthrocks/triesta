// ini.c
// last updated: 22/12/2026
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <ini.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#define MAX_LINE_LEN 512
static volatile int ini_lock__ = 0;
static inline void ini__lock(void)
{
    while (__atomic_test_and_set(&ini_lock__, __ATOMIC_ACQUIRE))
        __asm__ __volatile__("pause");
}
static inline void ini__unlock(void)
{
    __atomic_clear(&ini_lock__, __ATOMIC_RELEASE);
}
static int strcasecmp_safe(const char *s1, const char *s2)
{
    while (*s1 && *s2)
    {
        char c1 = (*s1 >= 'A' && *s1 <= 'Z') ? (*s1 + 32) : *s1;
        char c2 = (*s2 >= 'A' && *s2 <= 'Z') ? (*s2 + 32) : *s2;
        if (c1 != c2)
            return c1 - c2;
        s1++;
        s2++;
    }
    return (u8)*s1 - (u8)*s2;
}
static bool ini__process_line(char *line, const char *section, const char *key, char *cur_sec, usize sec_cap, char *out_buf, usize max_len)
{
    char *p = line;
    while (*p == ' ' || *p == '\t')
        p++;
    if (*p == '\0' || *p == '#' || *p == ';')
        return false;
    if (*p == '[')
    {
        p++;
        usize sidx = 0;
        while (*p && *p != ']' && sidx + 1 < sec_cap)
            cur_sec[sidx++] = *p++;
        cur_sec[sidx] = '\0';
        return false;
    }
    if (section && strcasecmp_safe(cur_sec, section) != 0)
        return false;
    char *eq = strchr(p, '=');
    if (!eq)
        return false;
    char kbuf[64];
    int kidx = 0;
    for (char *kp = p; kp < eq && kidx < (int)sizeof(kbuf) - 1; kp++)
    {
        if (*kp != ' ' && *kp != '\t')
            kbuf[kidx++] = *kp;
    }
    kbuf[kidx] = '\0';
    if (strcasecmp_safe(kbuf, key) != 0)
        return false;
    char *val_p = eq + 1;
    while (*val_p == ' ' || *val_p == '\t')
        val_p++;
    if (*val_p == '"' || *val_p == '\'')
    {
        char quote = *val_p++;
        char *end_q = strchr(val_p, quote);
        if (end_q)
            *end_q = '\0';
    }
    else
    {
        int vlen = (int)strlen(val_p);
        while (vlen > 0 && (val_p[vlen - 1] == ' ' || val_p[vlen - 1] == '\t'))
            val_p[--vlen] = '\0';
    }
    strncpy(out_buf, val_p, max_len - 1);
    out_buf[max_len - 1] = '\0';
    return true;
}
int ini_get_string(const char *path, const char *section, const char *key, char *out_buf, size_t max_len, const char *default_val)
{
    if (!out_buf || max_len == 0)
        return -err_inval;
    out_buf[0] = '\0';
    if (default_val)
    {
        strncpy(out_buf, default_val, max_len - 1);
        out_buf[max_len - 1] = '\0';
    }
    int fd = open(path, 0);
    if (fd < 0)
        return -err_noent;
    char cur_sec[64] = "";
    char line[MAX_LINE_LEN];
    int line_pos = 0;
    bool is_found = false;
    char io_buf[1024];
    while (!is_found)
    {
        i64 n = read(fd, (u8 *)io_buf, sizeof(io_buf));
        if (n <= 0)
            break;
        for (i64 i = 0; i < n; i++)
        {
            char ch = io_buf[i];
            if (ch == '\r')
                continue;
            if (ch == '\n')
            {
                line[line_pos] = '\0';
                line_pos = 0;
                if (ini__process_line(line, section, key, cur_sec, sizeof(cur_sec), out_buf, max_len))
                {
                    is_found = true;
                    break;
                }
            }
            else if (line_pos < MAX_LINE_LEN - 1)
                line[line_pos++] = ch;
        }
    }
    if (!is_found && line_pos > 0)
    {
        line[line_pos] = '\0';
        if (ini__process_line(line, section, key, cur_sec, sizeof(cur_sec), out_buf, max_len))
            is_found = true;
    }
    close(fd);
    return is_found ? 0 : -err_noent;
}
int ini_get_int(const char *path, const char *section, const char *key, int default_val, int min_val, int max_val)
{
    char buf[64];
    if (ini_get_string(path, section, key, buf, sizeof(buf), NULL) != 0)
        return default_val;
    char *p = buf;
    while (*p == ' ' || *p == '\t')
        p++;
    int sign = 1;
    if (*p == '+')
        p++;
    else if (*p == '-')
    {
        sign = -1;
        p++;
    }
    if (!(*p >= '0' && *p <= '9'))
        return default_val;
    i64 val = 0;
    while (*p >= '0' && *p <= '9')
    {
        val = val * 10 + (*p - '0');
        if (val > 1000000000LL)
            break;
        p++;
    }
    val *= sign;
    if (val < min_val)
        val = min_val;
    if (val > max_val)
        val = max_val;
    return (int)val;
}
int ini_get_bool(const char *path, const char *section, const char *key, int default_val)
{
    char buf[32];
    if (ini_get_string(path, section, key, buf, sizeof(buf), NULL) != 0)
        return default_val;
    if (strcasecmp_safe(buf, "1") == 0 || strcasecmp_safe(buf, "true") == 0 || strcasecmp_safe(buf, "yes") == 0 || strcasecmp_safe(buf, "on") == 0)
        return 1;
    if (strcasecmp_safe(buf, "0") == 0 || strcasecmp_safe(buf, "false") == 0 || strcasecmp_safe(buf, "no") == 0 || strcasecmp_safe(buf, "off") == 0)
        return 0;
    return default_val;
}
static int ini__write_all_fd(int fd, const char *data, usize len)
{
    usize sent = 0;
    while (sent < len)
    {
        int w = write(fd, (const u8 *)(data + sent), (u32)(len - sent));
        if (w <= 0)
            return -err_io;
        sent += (usize)w;
    }
    return 0;
}
static int strncasecmp_safe(const char *s1, const char *s2, usize n)
{
    for (usize i = 0; i < n; i++)
    {
        unsigned char c1 = (unsigned char)s1[i];
        unsigned char c2 = (unsigned char)s2[i];
        if (c1 >= 'A' && c1 <= 'Z')
            c1 = (unsigned char)(c1 + 32);
        if (c2 >= 'A' && c2 <= 'Z')
            c2 = (unsigned char)(c2 + 32);
        if (c1 != c2)
            return (int)c1 - (int)c2;
        if (c1 == '\0')
            return 0;
    }
    return 0;
}
static char *grp_ini_section(char *content, const char *target_sec)
{
    usize slen = strlen(target_sec);
    char *p = content;
    while (*p)
    {
        if ((p == content || *(p - 1) == '\n') && strncasecmp_safe(p, target_sec, slen) == 0)
        {
            char after = p[slen];
            if (after == '\0' || after == '\n' || after == '\r' || after == ' ' || after == '\t')
                return p;
        }
        p++;
    }
    return NULL;
}
static char *grp_ini_key_in_sec(char *sec_pos, char *next_sec, const char *key)
{
    usize klen = strlen(key);
    char *line = strchr(sec_pos, '\n');
    if (!line)
        return NULL;
    line++;
    while (*line && (!next_sec || line < next_sec))
    {
        char *p = line;
        while (*p == ' ' || *p == '\t')
            p++;
        if (strncasecmp_safe(p, key, klen) == 0)
        {
            char *eq = p + klen;
            while (*eq == ' ' || *eq == '\t')
                eq++;
            if (*eq == '=')
                return p;
        }
        char *nl = strchr(line, '\n');
        if (!nl)
            break;
        line = nl + 1;
    }
    return NULL;
}
static int ini__atomic_write_text(const char *path, const char *text)
{
    char tmp_path[256];
    if (strlen(path) + 16 >= sizeof(tmp_path))
        return -err_nametoolong;
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%d", path, getpid());
    unlink(tmp_path);
    mode_t target_mode = 0644;
    struct stat st;
    if (stat(path, &st) == 0)
        target_mode = (mode_t)(st.st_mode & 0777);
    else if (strstr(path, "users.ini") != NULL)
        target_mode = 0600;
    int wfd = open(tmp_path, O_WRONLY | O_CREAT | O_EXCL | O_TRUNC, (int)target_mode);
    if (wfd < 0)
        return -err_io;
    (void)fchmod(wfd, target_mode);
    int wr = ini__write_all_fd(wfd, text, strlen(text));
    close(wfd);
    if (wr != 0)
    {
        unlink(tmp_path);
        return wr;
    }
    if (rename(tmp_path, path) != 0)
    {
        unlink(tmp_path);
        return -err_io;
    }
    return 0;
}
static bool is_valid_ini_token(const char *s, bool is_key, bool is_section)
{
    for (const char *p = s; *p; p++)
    {
        if (*p == '\r' || *p == '\n')
            return false;
        if ((is_key || is_section) && (*p == '[' || *p == ']'))
            return false;
        if (is_key && *p == '=')
            return false;
    }
    return true;
}
static int ini__read_all_fd(int fd, char *buf, int cap)
{
    int total = 0;
    while (total < cap)
    {
        int n = read(fd, (u8 *)(buf + total), (u32)(cap - total));
        if (n < 0)
            return -err_io;
        if (n == 0)
            break;
        total += n;
    }
    return total;
}
int ini_set_string(const char *path, const char *section, const char *key, const char *value)
{
    if (!path || !section || !key || !value || section[0] == '\0' || key[0] == '\0')
        return -err_inval;
    if (!is_valid_ini_token(section, false, true) || !is_valid_ini_token(key, true, false) || !is_valid_ini_token(value, false, false))
        return -err_inval;
    ini__lock();
    static char content__[16384];
    static char new_content__[16384];
    int fd = open(path, O_RDONLY);
    int len = 0;
    if (fd >= 0)
    {
        (void)flock(fd, LOCK_EX);
        len = ini__read_all_fd(fd, content__, (int)sizeof(content__) - 1024);
        if (len < 0)
        {
            (void)flock(fd, LOCK_UN);
            close(fd);
            ini__unlock();
            return -err_io;
        }
    }
    else if (errno != ENOENT)
    {
        ini__unlock();
        return -err_io;
    }
    if (len >= (int)(sizeof(content__) - 1024))
    {
        if (fd >= 0)
        {
            (void)flock(fd, LOCK_UN);
            close(fd);
        }
        ini__unlock();
        return -err_fbig;
    }
    content__[len] = '\0';
    char target_sec[128];
    snprintf(target_sec, sizeof(target_sec), "[%s]", section);
    char *sec_pos = grp_ini_section(content__, target_sec);
    if (sec_pos)
    {
        char *next_sec = strstr(sec_pos + 1, "\n[");
        if (next_sec)
            next_sec++;
        char *key_pos = grp_ini_key_in_sec(sec_pos, next_sec, key);
        if (key_pos)
        {
            char *line_end = strchr(key_pos, '\n');
            if (!line_end)
                line_end = key_pos + strlen(key_pos);
            else
                line_end++;
            usize pre_len = (usize)(key_pos - content__);
            char kv_line[512];
            int kv_len = snprintf(kv_line, sizeof(kv_line), "%s=%s\n", key, value);
            usize post_len = strlen(line_end);
            if (kv_len < 0 || pre_len + (usize)kv_len + post_len >= sizeof(new_content__) - 1)
            {
                if (fd >= 0)
                {
                    (void)flock(fd, LOCK_UN);
                    close(fd);
                }
                ini__unlock();
                return -err_fbig;
            }
            memcpy(new_content__, content__, pre_len);
            new_content__[pre_len] = '\0';
            strcat(new_content__, kv_line);
            strcat(new_content__, line_end);
        }
        else
        {
            char *sec_end = strchr(sec_pos, '\n');
            if (!sec_end)
                sec_end = sec_pos + strlen(sec_pos);
            else
                sec_end++;
            usize pre_len = (usize)(sec_end - content__);
            char kv_line[512];
            int kv_len = snprintf(kv_line, sizeof(kv_line), "%s=%s\n", key, value);
            usize post_len = strlen(sec_end);
            if (kv_len < 0 || pre_len + (usize)kv_len + post_len >= sizeof(new_content__) - 1)
            {
                if (fd >= 0)
                {
                    (void)flock(fd, LOCK_UN);
                    close(fd);
                }
                ini__unlock();
                return -err_fbig;
            }
            memcpy(new_content__, content__, pre_len);
            new_content__[pre_len] = '\0';
            strcat(new_content__, kv_line);
            strcat(new_content__, sec_end);
        }
    }
    else
    {
        usize cur_len = strlen(content__);
        char block[512];
        int b_len = snprintf(block, sizeof(block), "%s[%s]\n%s=%s\n", (cur_len > 0 && content__[cur_len - 1] != '\n') ? "\n" : "", section, key, value);
        if (b_len < 0 || cur_len + (usize)b_len >= sizeof(new_content__) - 1)
        {
            if (fd >= 0)
            {
                (void)flock(fd, LOCK_UN);
                close(fd);
            }
            ini__unlock();
            return -err_fbig;
        }
        strcpy(new_content__, content__);
        strcat(new_content__, block);
    }
    int wres = ini__atomic_write_text(path, new_content__);
    if (fd >= 0)
    {
        (void)flock(fd, LOCK_UN);
        close(fd);
    }
    ini__unlock();
    return wres;
}
int ini_delete_section(const char *path, const char *section)
{
    if (!path || !section || section[0] == '\0')
        return -err_inval;
    if (!is_valid_ini_token(section, false, true))
        return -err_inval;
    ini__lock();
    static char content__[16384];
    static char new_content__[16384];
    int fd = open(path, O_RDONLY);
    if (fd < 0)
    {
        ini__unlock();
        return -err_noent;
    }
    (void)flock(fd, LOCK_EX);
    int len = ini__read_all_fd(fd, content__, (int)sizeof(content__) - 1024);
    if (len < 0)
    {
        (void)flock(fd, LOCK_UN);
        close(fd);
        ini__unlock();
        return -err_io;
    }
    if (len >= (int)(sizeof(content__) - 1024))
    {
        (void)flock(fd, LOCK_UN);
        close(fd);
        ini__unlock();
        return -err_fbig;
    }
    content__[len] = '\0';
    char target_sec[128];
    snprintf(target_sec, sizeof(target_sec), "[%s]", section);
    char *sec_pos = grp_ini_section(content__, target_sec);
    if (!sec_pos)
    {
        (void)flock(fd, LOCK_UN);
        close(fd);
        ini__unlock();
        return -err_noent;
    }
    char *next_sec = sec_pos + strlen(target_sec);
    while (*next_sec)
    {
        if (*next_sec == '\n')
        {
            char *scan = next_sec + 1;
            while (*scan == ' ' || *scan == '\t')
                scan++;
            if (*scan == '[')
            {
                next_sec = next_sec + 1;
                break;
            }
        }
        next_sec++;
    }
    char *pre = sec_pos;
    if (pre > content__ && *(pre - 1) == '\n')
        pre--;
    usize pre_len = (usize)(pre - content__);
    usize post_len = strlen(next_sec);
    if (pre_len + post_len + 2 >= sizeof(new_content__))
    {
        (void)flock(fd, LOCK_UN);
        close(fd);
        ini__unlock();
        return -err_fbig;
    }
    memcpy(new_content__, content__, pre_len);
    new_content__[pre_len] = '\0';
    if (*next_sec)
    {
        strcat(new_content__, "\n");
        strcat(new_content__, next_sec);
    }
    int wres = ini__atomic_write_text(path, new_content__);
    (void)flock(fd, LOCK_UN);
    close(fd);
    ini__unlock();
    return wres;
}

// end