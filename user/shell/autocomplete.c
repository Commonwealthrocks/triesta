// autocomplete.c
// last updated: 17/11/2026
#include "shell.h"
static int last_tab_pos__ = -1;
static int tab_match_idx__ = -1;
static struct tin_dirent tab_matches__[128];
static int tab_match_cnt__ = 0;
static int tab_token_start__ = -1;
static char tab_path_prefix__[256];
static char tab_dir_sep__ = '\\';
void ac__reset(void)
{
    last_tab_pos__ = -1;
    tab_match_idx__ = -1;
    tab_match_cnt__ = 0;
    tab_token_start__ = -1;
    tab_path_prefix__[0] = '\0';
    tab_dir_sep__ = '\\';
}
static void ac__apply_match(char *buf, int *out_len, int *out_cursor, int max_len, int idx, bool force_quote, const char *cwd_buf)
{
    bool is_dir = tab_matches__[idx].is_dir != 0;
    const char *name = tab_matches__[idx].name;
    char full_cand[256];
    char sep_str[2] = {tab_dir_sep__, '\0'};
    snprintf(full_cand, sizeof(full_cand), "%s%s%s", tab_path_prefix__, name, is_dir ? sep_str : "");
    char completed[300];
    if (strchr(full_cand, ' ') || force_quote)
        snprintf(completed, sizeof(completed), "\"%s\"", full_cand);
    else
        snprintf(completed, sizeof(completed), "%s", full_cand);
    *out_len = tab_token_start__;
    *out_cursor = tab_token_start__;
    for (int i = 0; completed[i] && *out_cursor < max_len - 1; i++)
    {
        buf[(*out_cursor)++] = completed[i];
        (*out_len)++;
    }
    buf[*out_len] = '\0';
    last_tab_pos__ = *out_cursor;
    shell__redraw_line(buf, *out_len, *out_cursor, cwd_buf);
}
void ac__handle(char *buf, int *out_len, int *out_cursor, int max_len, bool is_reverse, const char *cwd_buf)
{
    if (*out_cursor != *out_len)
        return;
    if (*out_cursor == last_tab_pos__ && tab_match_cnt__ > 1 && tab_token_start__ >= 0)
    {
        if (is_reverse)
            tab_match_idx__ = (tab_match_idx__ - 1 + tab_match_cnt__) % tab_match_cnt__;
        else
            tab_match_idx__ = (tab_match_idx__ + 1) % tab_match_cnt__;
        ac__apply_match(buf, out_len, out_cursor, max_len, tab_match_idx__, false, cwd_buf);
        return;
    }
    if (is_reverse)
        return;
    bool in_quote = false;
    for (int i = 0; i < *out_cursor; i++)
    {
        if (buf[i] == '"')
            in_quote = !in_quote;
    }
    int start = *out_cursor;
    if (in_quote)
    {
        while (start > 0 && buf[start - 1] != '"')
            start--;
        tab_token_start__ = start - 1;
    }
    else
    {
        while (start > 0 && buf[start - 1] != ' ')
            start--;
        tab_token_start__ = start;
    }
    char prefix[256];
    int plen = *out_cursor - start;
    if (plen >= 255)
        plen = 254;
    for (int i = 0; i < plen; i++)
        prefix[i] = buf[start + i];
    prefix[plen] = '\0';
    int last_slash = -1;
    for (int i = 0; i < plen; i++)
    {
        if (prefix[i] == '/' || prefix[i] == '\\')
            last_slash = i; } tab_dir_sep__ = (prefix[0] == '/' || strchr(prefix, '/') != NULL) ? '/' : '\\'; char dir_to_search[256]; char match_prefix[256]; if (last_slash == -1) { strcpy(dir_to_search, "."); strcpy(match_prefix, prefix); tab_path_prefix__[0] = '\0'; } else { if (last_slash == 0) { dir_to_search[0] = prefix[0]; dir_to_search[1] = '\0'; tab_path_prefix__[0] = prefix[0]; tab_path_prefix__[1] = '\0'; } else { for (int i = 0; i < last_slash; i++) dir_to_search[i] = prefix[i]; dir_to_search[last_slash] = '\0'; for (int i = 0; i <= last_slash; i++) tab_path_prefix__[i] = prefix[i]; tab_path_prefix__[last_slash + 1] = '\0'; } strcpy(match_prefix, prefix + last_slash + 1); } struct tin_dirent all_entries[128]; int count = triesta_readdir(dir_to_search, all_entries, 128); tab_match_cnt__ = 0; if (count > 0) { for (int i = 0; i < count; i++) { if (strcmp(all_entries[i].name, "lost+found") == 0) continue; if (all_entries[i].name[0] == '.' && match_prefix[0] != '.') continue; if (has_prefix_ci(all_entries[i].name, match_prefix) && tab_match_cnt__ < 128) tab_matches__[tab_match_cnt__++] = all_entries[i]; } } if (tab_match_cnt__ > 0) { tab_match_idx__ = 0; ac__apply_match(buf, out_len, out_cursor, max_len, 0, in_quote, cwd_buf); } }
// nend

// end