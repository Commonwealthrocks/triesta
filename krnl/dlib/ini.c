// ini.c
// last updated: 21/11/2026
#include "dlib/ini.h"
#include "dlib/string.h"
#include "posix/errno.h"
bool ini__case_eq(const char *a, const char *b)
{
    if (!a || !b)
        return false;
    while (*a && *b)
    {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z')
            ca += 32;
        if (cb >= 'A' && cb <= 'Z')
            cb += 32;
        if (ca != cb)
            return false;
    }
    return *a == '\0' && *b == '\0';
}
bool ini__case_prefix(const char *s, const char *prefix)
{
    if (!s || !prefix)
        return false;
    while (*prefix)
    {
        char a = *s++;
        char b = *prefix++;
        if (a >= 'A' && a <= 'Z')
            a += 32;
        if (b >= 'A' && b <= 'Z')
            b += 32;
        if (a != b)
            return false;
    }
    return true;
}
void ini__set_diag(struct ini_diag *diag, int line, const char *a, const char *b)
{
    if (!diag)
        return;
    diag->line_ = line;
    usize i = 0;
    while (a && *a && i + 1 < sizeof(diag->msg_))
        diag->msg_[i++] = *a++;
    while (b && *b && i + 1 < sizeof(diag->msg_))
        diag->msg_[i++] = *b++;
    diag->msg_[i] = '\0';
}
static char *ini__trim(char *s)
{
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
        s++;
    usize len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r' || s[len - 1] == '\n'))
        s[--len] = '\0';
    return s;
}
static void ini__strip_comment(char *s)
{
    bool prev_ws = true;
    for (usize i = 0; s[i]; i++)
    {
        if (prev_ws && (s[i] == ';' || s[i] == '#'))
        {
            s[i] = '\0';
            return;
        }
        prev_ws = (s[i] == ' ' || s[i] == '\t');
    }
}
bool ini__parse_bool(const char *val, bool *out_val)
{
    if (!val || !out_val)
        return false;
    if (ini__case_eq(val, "1") || ini__case_eq(val, "true") || ini__case_eq(val, "yes") || ini__case_eq(val, "on"))
    {
        *out_val = true;
        return true;
    }
    if (ini__case_eq(val, "0") || ini__case_eq(val, "false") || ini__case_eq(val, "no") || ini__case_eq(val, "off"))
    {
        *out_val = false;
        return true;
    }
    return false;
}
bool ini__parse_i32_range(const char *val, i32 min_v, i32 max_v, i32 *out_val)
{
    if (!val || !val[0] || !out_val)
        return false;
    i64 sign = 1;
    usize i = 0;
    if (val[i] == '+')
        i++;
    else if (val[i] == '-')
    {
        sign = -1;
        i++;
    }
    if (val[i] < '0' || val[i] > '9')
        return false;
    i64 acc = 0;
    while (val[i] >= '0' && val[i] <= '9')
    {
        acc = acc * 10 + (val[i] - '0');
        if (acc > 2147483648LL)
            return false;
        i++;
    }
    if (val[i] != '\0')
        return false;
    acc *= sign;
    if (acc < (i64)min_v || acc > (i64)max_v)
        return false;
    *out_val = (i32)acc;
    return true;
}
int ini__parse(const char *text, bool require_sec, ini_visit_fn cb, void *ctx, struct ini_diag *out_diag)
{
    if (!text)
    {
        ini__set_diag(out_diag, 0, "null config text", 0);
        return -err_inval;
    }
    if (out_diag)
    {
        out_diag->line_ = 0;
        out_diag->msg_[0] = '\0';
    }
    char sec[96];
    sec[0] = '\0';
    bool has_sec = false;
    int line_no = 0;
    const char *p = text;
    while (*p)
    {
        line_no++;
        char raw[512];
        usize len = 0;
        bool overflow = false;
        while (*p && *p != '\n')
        {
            if (*p != '\r')
            {
                if (len + 1 < sizeof(raw))
                    raw[len++] = *p;
                else
                    overflow = true;
            }
            p++;
        }
        if (*p == '\n')
            p++;
        raw[len] = '\0';
        ini__strip_comment(raw);
        char *line = ini__trim(raw);
        if (!line[0])
            continue;
        if (overflow)
        {
            ini__set_diag(out_diag, line_no, "line exceeds maximum length", 0);
            return -err_inval;
        }
        if (line[0] == '[')
        {
            char *rbr = 0;
            for (usize i = 1; line[i]; i++)
            {
                if (line[i] == ']')
                {
                    rbr = &line[i];
                    break;
                }
            }
            if (!rbr)
            {
                ini__set_diag(out_diag, line_no, "unclosed section header", 0);
                return -err_inval;
            }
            char *after = ini__trim(rbr + 1);
            if (after[0] != '\0')
            {
                ini__set_diag(out_diag, line_no, "unexpected trailing characters after ']'", 0);
                return -err_inval;
            }
            *rbr = '\0';
            char *sname = ini__trim(line + 1);
            if (!sname[0] || strlen(sname) >= sizeof(sec))
            {
                ini__set_diag(out_diag, line_no, "empty or invalid section name", 0);
                return -err_inval;
            }
            strncpy(sec, sname, sizeof(sec) - 1);
            sec[sizeof(sec) - 1] = '\0';
            has_sec = true;
            continue;
        }
        if (require_sec && !has_sec)
        {
            ini__set_diag(out_diag, line_no, "key-value entry outside any [section]", 0);
            return -err_inval;
        }
        char *eq = 0;
        for (usize i = 0; line[i]; i++)
        {
            if (line[i] == '=')
            {
                eq = &line[i];
                break;
            }
        }
        if (!eq)
        {
            ini__set_diag(out_diag, line_no, "syntax error: missing '=' in ", line);
            return -err_inval;
        }
        *eq = '\0';
        char *key = ini__trim(line);
        char *val = ini__trim(eq + 1);
        if (!key[0])
        {
            ini__set_diag(out_diag, line_no, "empty key name before '='", 0);
            return -err_inval;
        }
        if (cb)
        {
            int crc = cb(ctx, line_no, has_sec ? sec : "", key, val, out_diag);
            if (crc != 0)
            {
                if (out_diag && out_diag->line_ == 0)
                    out_diag->line_ = line_no;
                return crc;
            }
        }
    }
    return 0;
}

// end