// fuzz_path.c
// last updated: 02/12/2026
#include "fuzz_common.h"
#include "fs/path_handler.h"
#include "../user/cmds/cmd_policy.h"
#include <assert.h>
#include <stdint.h>
#include <string.h>
static int path_ci_eq(const char *a, const char *b)
{
    while (*a && *b)
    {
        char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
        char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (ca != cb)
            return 0;
        a++;
        b++;
    }
    return *a == *b;
}
int vfs__resolve_drive(const char *label, char *out_mp, int mp_cap)
{
    if (!label || !out_mp || mp_cap < 4)
        return -1;
    if (path_ci_eq(label, "C:"))
    {
        snprintf(out_mp, (size_t)mp_cap, "/");
        return 0;
    }
    if (path_ci_eq(label, "D:"))
    {
        snprintf(out_mp, (size_t)mp_cap, "/System/Drives/d");
        return 0;
    }
    if (path_ci_eq(label, "_2A:"))
    {
        snprintf(out_mp, (size_t)mp_cap, "/System/Drives/_2a");
        return 0;
    }
    return -1;
}
int vfs__match_drive_for_path(const char *path, char *out_label, int label_cap, const char **out_rel)
{
    if (!path)
        return -1;
    if (strncmp(path, "/System/Drives/d", 16) == 0 && (path[16] == '\0' || path[16] == '/'))
    {
        if (out_label && label_cap >= 3)
            snprintf(out_label, (size_t)label_cap, "D:");
        if (out_rel)
            *out_rel = path[16] ? (path + 16) : "/";
        return 0;
    }
    if (strncmp(path, "/System/Drives/_2a", 18) == 0 && (path[18] == '\0' || path[18] == '/'))
    {
        if (out_label && label_cap >= 5)
            snprintf(out_label, (size_t)label_cap, "_2A:");
        if (out_rel)
            *out_rel = path[18] ? (path + 18) : "/";
        return 0;
    }
    if (out_label && label_cap >= 3)
        snprintf(out_label, (size_t)label_cap, "C:");
    if (out_rel)
        *out_rel = path;
    return 0;
}
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    fz_tick("fuzz_path", size);
    if (size < 3)
        return 0;
    static int aliases_init__ = 0;
    if (!aliases_init__)
    {
        static const char pfx[4][64] = {"/usr/include", "/usr/bin", "/etc", "/mnt"};
        static const char tgt[4][128] = {"/System/POSIX/Include", "/System/Commands", "/System/Configuration", "/System/Drives"};
        path__set_posix_aliases(pfx, tgt, 4);
        aliases_init__ = 1;
    }
    int out_sz = 2 + (int)((data[0] * 17U + data[1]) % 511U);
    size_t split = (size > 3) ? (2 + (size_t)(data[1] % (size - 2))) : size;
    char cwd[256];
    char in_path[512];
    size_t cwd_len = split - 2;
    if (cwd_len >= sizeof(cwd))
        cwd_len = sizeof(cwd) - 1;
    memcpy(cwd, data + 2, cwd_len);
    cwd[cwd_len] = '\0';
    size_t in_len = size - split;
    if (in_len >= sizeof(in_path))
        in_len = sizeof(in_path) - 1;
    memcpy(in_path, data + split, in_len);
    in_path[in_len] = '\0';
    char out[512];
    memset(out, 0xAA, sizeof(out));
    path__norm_full(in_path, cwd, out, out_sz);
    size_t actual_len = strnlen(out, (size_t)out_sz);
    assert(actual_len < (size_t)out_sz);
    assert(out[0] == '/');
    assert(strstr(out, "/../") == NULL);
    if (actual_len + 1 < (size_t)out_sz)
        assert(strcmp(out, "/..") != 0);
    assert(strncmp(out, "/System/Drives/c/", 17) != 0);
    assert(strcmp(out, "/System/Drives/c") != 0);
    char norm_buf[512];
    path__norm(in_path, norm_buf, out_sz);
    assert(strnlen(norm_buf, (size_t)out_sz) < (size_t)out_sz);
    assert(norm_buf[0] == '/');
    char label[16];
    char id[16];
    int pfx_len = 0;
    path__parse_drive_prefix(in_path, &pfx_len, label, (int)sizeof(label), id, (int)sizeof(id));
    enum cmd_path_divisor pdiv = CMD_DIV_HYBRID;
    (void)cmd__parse_path_divisor(in_path, &pdiv);
    enum cmd_path_display pdisp = CMD_DISP_DOS;
    (void)cmd__parse_path_display(in_path, &pdisp);
    assert(!cmd__is_slash_switch_token_ex(in_path, CMD_DIV_SLASH, false));
    assert(!cmd__is_slash_switch_token_ex(in_path, CMD_DIV_SLASH, true));
    bool has_inner_sep = (in_path[0] == '/' && (strchr(in_path + 1, '/') != NULL || strchr(in_path + 1, '\\') != NULL));
    if (has_inner_sep)
    {
        assert(!cmd__is_slash_switch_token_ex(in_path, CMD_DIV_BACKSLASH, false));
        assert(!cmd__is_slash_switch_token_ex(in_path, CMD_DIV_HYBRID, false));
        assert(!cmd__is_slash_switch_token_ex(in_path, CMD_DIV_HYBRID, true));
    }
    if (strcmp(in_path, "/?") == 0)
    {
        assert(cmd__is_slash_switch_token_ex(in_path, CMD_DIV_HYBRID, true));
        assert(cmd__is_slash_switch_token_ex(in_path, CMD_DIV_BACKSLASH, true));
    }
    else if (in_path[0] == '/' && in_path[1] != '\0' && !has_inner_sep)
    {
        assert(!cmd__is_slash_switch_token_ex(in_path, CMD_DIV_HYBRID, true));
        assert(cmd__is_slash_switch_token_ex(in_path, CMD_DIV_HYBRID, false));
        assert(cmd__is_slash_switch_token_ex(in_path, CMD_DIV_BACKSLASH, true));
    }
    char hbuf[128];
    size_t hcap = 1 + (size_t)(data[0] % sizeof(hbuf));
    (void)cmd__fmt_help_flags_ex(in_path, false, hbuf, hcap);
    assert(strnlen(hbuf, hcap) < hcap);
    (void)cmd__fmt_help_flags_ex(in_path, true, hbuf, hcap);
    assert(strnlen(hbuf, hcap) < hcap);
    return 0;
}

// end