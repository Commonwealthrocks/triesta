// cmd_policy.h
// last updated: 12/12/2026
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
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
static inline bool cmd__parse_path_display(const char *val, enum cmd_path_display *out_disp)
{
    if (!val || !val[0] || !out_disp)
        return false;
    if (cmd__ascii_eq_ci(val, "dos-like") || cmd__ascii_eq_ci(val, "dos") || cmd__ascii_eq_ci(val, "drive"))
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

// end