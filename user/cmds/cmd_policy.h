// cmd_policy.h
// last updated: 02/12/2026
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
enum cmd_path_divisor
{
    CMD_DIV_SLASH = 0,
    CMD_DIV_BACKSLASH = 1,
    CMD_DIV_HYBRID = 2
};
enum cmd_path_display
{
    CMD_DISP_DOS = 0,
    CMD_DISP_POSIX = 1
};
static inline bool cmd__ascii_eq_ci(const char *a, const char *b)
{
    if (!a || !b)
        return false;
    while (*a && *b)
    {
        char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
        char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (ca != cb)
            return false;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}
static inline bool cmd__parse_path_divisor(const char *val, enum cmd_path_divisor *out_div)
{
    if (!val || !val[0] || !out_div)
        return false;
    if (cmd__ascii_eq_ci(val, "slash"))
    {
        *out_div = CMD_DIV_SLASH;
        return true;
    }
    if (cmd__ascii_eq_ci(val, "backslash"))
    {
        *out_div = CMD_DIV_BACKSLASH;
        return true;
    }
    if (cmd__ascii_eq_ci(val, "hybrid"))
    {
        *out_div = CMD_DIV_HYBRID;
        return true;
    }
    return false;
}
static inline bool cmd__parse_path_display(const char *val, enum cmd_path_display *out_disp)
{
    if (!val || !val[0] || !out_disp)
        return false;
    if (cmd__ascii_eq_ci(val, "dos-like") || cmd__ascii_eq_ci(val, "dos"))
    {
        *out_disp = CMD_DISP_DOS;
        return true;
    }
    if (cmd__ascii_eq_ci(val, "posix-like") || cmd__ascii_eq_ci(val, "posix"))
    {
        *out_disp = CMD_DISP_POSIX;
        return true;
    }
    return false;
}
static inline bool cmd__is_slash_switch_token_ex(const char *arg, enum cmd_path_divisor div, bool path_exists)
{
    if (!arg || arg[0] != '/' || arg[1] == '\0')
        return false;
    if (strchr(arg + 1, '/') != NULL || strchr(arg + 1, '\\') != NULL)
        return false;
    if (div == CMD_DIV_SLASH)
        return false;
    if (div == CMD_DIV_BACKSLASH)
        return true;
    if (arg[1] == '?' && arg[2] == '\0')
        return true;
    return !path_exists;
}
static inline bool cmd__fmt_help_flags_ex(const char *raw, bool allow_slash, char *out, size_t cap)
{
    if (!out || cap == 0)
        return false;
    out[0] = '\0';
    if (!raw || !raw[0])
        return false;
    if (allow_slash)
    {
        snprintf(out, cap, "%s", raw);
        return true;
    }
    size_t pos = 0;
    const char *p = raw;
    bool has_any = false;
    while (*p)
    {
        while (*p == ' ' || *p == ',')
            p++;
        if (!*p)
            break;
        const char *seg = p;
        while (*p && *p != ',')
            p++;
        const char *end = p;
        while (end > seg && end[-1] == ' ')
            end--;
        if (seg < end && seg[0] == '/')
            continue;
        size_t slen = (size_t)(end - seg);
        if (has_any && pos + 2 < cap)
        {
            out[pos++] = ',';
            out[pos++] = ' ';
        }
        if (slen > 0 && pos + slen < cap)
        {
            memcpy(out + pos, seg, slen);
            pos += slen;
            has_any = true;
        }
    }
    out[pos] = '\0';
    return has_any;
}

// end