// heredoc.c
// last updated: 05/12/2026
#include "shell.h"
#include <stdlib.h>
static char (*hd_exp_paths__)[64] = NULL;
static int hd_exp_cnt__ = 0;
static int hd_exp_cap__ = 0;
static int hd__register_expand(const char *path)
{
    if (!path || !path[0])
        return 0;
    for (int i = 0; i < hd_exp_cnt__; i++)
    {
        if (strcmp(hd_exp_paths__[i], path) == 0)
            return 0;
    }
    if (hd_exp_cnt__ >= hd_exp_cap__)
    {
        int ncap = (hd_exp_cap__ == 0) ? 128 : (hd_exp_cap__ * 2);
        char (*np)[64] = (char (*)[64])realloc(hd_exp_paths__, (usize)ncap * 64U);
        if (!np)
            return -1;
        hd_exp_paths__ = np;
        hd_exp_cap__ = ncap;
    }
    snprintf(hd_exp_paths__[hd_exp_cnt__++], 64, "%s", path);
    return 0;
}
static void hd__unregister_expand(const char *path)
{
    if (!path || !path[0] || !hd_exp_paths__)
        return;
    for (int i = 0; i < hd_exp_cnt__; i++)
    {
        if (strcmp(hd_exp_paths__[i], path) == 0)
        {
            for (int j = i + 1; j < hd_exp_cnt__; j++)
                memcpy(hd_exp_paths__[j - 1], hd_exp_paths__[j], 64);
            hd_exp_cnt__--;
            return;
        }
    }
}
bool is_shell_heredoc_expand_path(const char *path)
{
    if (!path || !path[0] || !hd_exp_paths__)
        return false;
    for (int i = 0; i < hd_exp_cnt__; i++)
    {
        if (strcmp(hd_exp_paths__[i], path) == 0)
            return true;
    }
    return false;
}
void shell__heredoc_cleanup(char (*hd_paths)[64], int hd_cnt)
{
    for (int h = 0; h < hd_cnt; h++)
    {
        hd__unregister_expand(hd_paths[h]);
        unlink(hd_paths[h]);
    }
    free(hd_paths);
}
char *ctrl__rewrite_heredocs(const char *src, char (**out_hd_paths)[64], int *out_hd_cnt)
{
    *out_hd_paths = NULL;
    *out_hd_cnt = 0;
    int hd_cap = 0;
    usize len = strlen(src);
    usize cap = len + 1024;
    char *out = (char *)malloc(cap);
    if (!out)
        return NULL;
    usize o = 0;
    usize i = 0;
    while (i < len)
    {
        usize line_start = i;
        while (i < len && src[i] != '\n')
            i++;
        usize line_end = i;
        if (i < len && src[i] == '\n')
            i++;
        usize hd_pos = (usize)-1;
        char q = 0;
        bool is_in_bt = false;
        int paren = 0;
        for (usize k = line_start; k + 1 < line_end; k++)
        {
            char c = src[k];
            if (q)
            {
                if (q == '"' && c == '\\' && k + 1 < line_end)
                    k++;
                else if (c == q)
                    q = 0;
                continue;
            }
            if (is_in_bt)
            {
                if (c == '\\' && k + 1 < line_end)
                    k++;
                else if (c == '`')
                    is_in_bt = false;
                continue;
            }
            if (c == '\'' || c == '"')
            {
                q = c;
                continue;
            }
            if (c == '`')
            {
                is_in_bt = true;
                continue;
            }
            if (c == '\\' && k + 1 < line_end)
            {
                k++;
                continue;
            }
            if (c == '(')
            {
                paren++;
                continue;
            }
            if (c == ')' && paren > 0)
            {
                paren--;
                continue;
            }
            if (paren > 0)
                continue;
            if (c == '#')
                break;
            if (c == '<' && src[k + 1] == '<' && (k + 2 >= line_end || src[k + 2] != '<'))
            {
                hd_pos = k;
                break;
            }
        }
        if (hd_pos == (usize)-1)
        {
            usize chunk = line_end - line_start + (line_end < len ? 1U : 0U);
            if (o + chunk + 1 >= cap)
            {
                cap = (o + chunk + 1024) * 2;
                char *nb = (char *)realloc(out, cap);
                if (!nb)
                {
                    free(out);
                    return NULL;
                }
                out = nb;
            }
            memcpy(out + o, src + line_start, line_end - line_start);
            o += line_end - line_start;
            if (line_end < len)
                out[o++] = '\n';
            continue;
        }
        usize p = hd_pos + 2;
        bool is_strip_tabs = false;
        if (p < line_end && src[p] == '-')
        {
            is_strip_tabs = true;
            p++;
        }
        while (p < line_end && (src[p] == ' ' || src[p] == '\t'))
            p++;
        char delim[128];
        int dlen = 0;
        bool is_quoted_delim = false;
        char dq = 0;
        while (p < line_end && dlen < 127)
        {
            char c = src[p];
            if (!dq && (c == ' ' || c == '\t' || c == ';' || c == '|' || c == '&' || c == '>' || c == '<'))
                break;
            p++;
            if (c == '\'' || c == '"')
            {
                is_quoted_delim = true;
                if (!dq)
                    dq = c;
                else if (dq == c)
                    dq = 0;
                continue;
            }
            if (c == '\\' && p < line_end)
            {
                is_quoted_delim = true;
                delim[dlen++] = src[p++];
                continue;
            }
            delim[dlen++] = c;
        }
        delim[dlen] = '\0';
        if (dlen == 0)
        {
            usize chunk = line_end - line_start + (line_end < len ? 1U : 0U);
            if (o + chunk + 1 >= cap)
            {
                cap = (o + chunk + 1024) * 2;
                char *nb = (char *)realloc(out, cap);
                if (!nb)
                {
                    free(out);
                    return NULL;
                }
                out = nb;
            }
            memcpy(out + o, src + line_start, line_end - line_start);
            o += line_end - line_start;
            if (line_end < len)
                out[o++] = '\n';
            continue;
        }
        char tmp_path[64];
        snprintf(tmp_path, sizeof(tmp_path), is_quoted_delim ? "/tmp/shhdXXXXXX" : "/tmp/shhxXXXXXX");
        int hfd = mkstemp(tmp_path);
        if (hfd < 0)
        {
            free(out);
            return NULL;
        }
        while (i < len)
        {
            usize bls = i;
            while (i < len && src[i] != '\n')
                i++;
            usize ble = i;
            if (i < len && src[i] == '\n')
                i++;
            usize chk_s = bls;
            if (is_strip_tabs)
                while (chk_s < ble && src[chk_s] == '\t')
                    chk_s++;
            if ((int)(ble - chk_s) == dlen && strncmp(src + chk_s, delim, (usize)dlen) == 0)
                break;
            usize raw_len = ble - chk_s;
            if (raw_len > 0)
                write(hfd, src + chk_s, raw_len);
            write(hfd, "\n", 1);
        }
        close(hfd);
        if (*out_hd_cnt >= hd_cap)
        {
            int ncap = (hd_cap == 0) ? 32 : (hd_cap * 2);
            char (*np)[64] = (char (*)[64])realloc(*out_hd_paths, (usize)ncap * 64U);
            if (!np)
            {
                unlink(tmp_path);
                free(out);
                return NULL;
            }
            *out_hd_paths = np;
            hd_cap = ncap;
        }
        snprintf((*out_hd_paths)[*out_hd_cnt], 64, "%s", tmp_path);
        (*out_hd_cnt)++;
        if (!is_quoted_delim && hd__register_expand(tmp_path) != 0)
        {
            free(out);
            return NULL;
        }
        char rep[96];
        int rlen = snprintf(rep, sizeof(rep), " < %s ", tmp_path);
        usize need = (hd_pos - line_start) + (usize)rlen + (line_end - p) + 2;
        if (o + need >= cap)
        {
            cap = (o + need + 1024) * 2;
            char *nb = (char *)realloc(out, cap);
            if (!nb)
            {
                free(out);
                return NULL;
            }
            out = nb;
        }
        memcpy(out + o, src + line_start, hd_pos - line_start);
        o += hd_pos - line_start;
        memcpy(out + o, rep, (usize)rlen);
        o += (usize)rlen;
        memcpy(out + o, src + p, line_end - p);
        o += line_end - p;
        if (line_end < len)
            out[o++] = '\n';
    }
    out[o] = '\0';
    return out;
}

// end