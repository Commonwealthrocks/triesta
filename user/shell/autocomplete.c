// autocomplete.c
// last updated: 02/12/2026
#include "shell.h"
#define AC_MAX_MATCHES 1024
static int last_tab_pos__ = -1;
static int tab_match_idx__ = -1;
static struct tin_dirent tab_matches__[AC_MAX_MATCHES];
static int tab_match_cnt__ = 0;
static int tab_token_start__ = -1;
static char tab_path_prefix__[256];
static char tab_dir_sep__ = '\\';
static char tab_tail__[1024];
static int tab_tail_len__ = 0;
static bool tab_quoted__ = false;
void ac__reset(void)
{
    last_tab_pos__ = -1;
    tab_match_idx__ = -1;
    tab_match_cnt__ = 0;
    tab_token_start__ = -1;
    tab_path_prefix__[0] = '\0';
    tab_dir_sep__ = '\\';
    tab_tail__[0] = '\0';
    tab_tail_len__ = 0;
    tab_quoted__ = false;
}
static int ac__strcasecmp(const char *a, const char *b)
{
    while (*a && *b)
    {
        char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
        char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (ca != cb)
            return (u8)ca - (u8)cb;
        a++;
        b++;
    }
    char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
    char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
    return (u8)ca - (u8)cb;
}
static void ac__sort_matches(void)
{
    for (int i = 1; i < tab_match_cnt__; i++)
    {
        struct tin_dirent key = tab_matches__[i];
        int j = i - 1;
        while (j >= 0 && ac__strcasecmp(tab_matches__[j].name, key.name) > 0)
        {
            tab_matches__[j + 1] = tab_matches__[j];
            j--;
        }
        tab_matches__[j + 1] = key;
    }
}
static void ac__add_match(const char *name, bool is_dir, u32 size)
{
    if (!name || !name[0] || tab_match_cnt__ >= AC_MAX_MATCHES)
        return;
    for (int i = 0; i < tab_match_cnt__; i++)
    {
        if (ac__strcasecmp(tab_matches__[i].name, name) == 0 &&
            (tab_matches__[i].is_dir != 0) == is_dir)
            return;
    }
    struct tin_dirent *e = &tab_matches__[tab_match_cnt__++];
    memset(e, 0, sizeof(*e));
    snprintf(e->name, sizeof(e->name), "%s", name);
    e->is_dir = is_dir ? 1 : 0;
    e->size = size;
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
    int pos = tab_token_start__;
    for (int i = 0; completed[i] && pos < max_len - 1; i++)
        buf[pos++] = completed[i];
    int new_cursor = pos;
    for (int i = 0; i < tab_tail_len__ && pos < max_len - 1; i++)
        buf[pos++] = tab_tail__[i];
    buf[pos] = '\0';
    *out_len = pos;
    *out_cursor = new_cursor;
    last_tab_pos__ = new_cursor;
    shell__redraw_line(buf, *out_len, *out_cursor, cwd_buf);
}
static bool ac__is_stop_char(char c)
{
    return c == ' ' || c == '\t' || c == ';' || c == '|' ||
           c == '&' || c == '<' || c == '>' || c == '(' ||
           c == ')' || c == '=';
}
static bool ac__detect_cmd_context(const char *buf, int token_start, const char *prefix, bool *out_dirs_only)
{
    *out_dirs_only = false;
    int i = token_start;
    while (i > 0 && (buf[i - 1] == ' ' || buf[i - 1] == '\t'))
        i--;
    if (i == 0 || buf[i - 1] == ';' || buf[i - 1] == '|' || buf[i - 1] == '&' || buf[i - 1] == '(')
    {
        for (int k = 0; prefix[k]; k++)
        {
            if (prefix[k] == '/' || prefix[k] == '\\' || prefix[k] == ':')
                return false;
        }
        return true;
    }
    int wend = i;
    while (i > 0 && !ac__is_stop_char(buf[i - 1]))
        i--;
    int wlen = wend - i;
    if (wlen > 0 && wlen < 32)
    {
        char prev[32];
        memcpy(prev, buf + i, (usize)wlen);
        prev[wlen] = '\0';
        int s = i;
        while (s > 0 && (buf[s - 1] == ' ' || buf[s - 1] == '\t'))
            s--;
        bool prev_is_cmd = (s == 0 || buf[s - 1] == ';' || buf[s - 1] == '|' || buf[s - 1] == '&' || buf[s - 1] == '(');
        if (prev_is_cmd &&
            (ac__strcasecmp(prev, "cd") == 0 || ac__strcasecmp(prev, "chdir") == 0 ||
             ac__strcasecmp(prev, "rmdir") == 0 || ac__strcasecmp(prev, "pushd") == 0))
            *out_dirs_only = true;
    }
    return false;
}
static void ac__scan_path_cmds(const char *match_prefix)
{
    static const char *const shell_builtins__[] = {
        "alias", "bg", "call", "cd", "chdir", "cls", "clear", "dirs", "echo", "env",
        "exit", "export", "fg", "history", "jobs", "popd", "pushd", "quit",
        "reload", "set", "source", "unalias", "unset", "wait"};
    for (usize bi = 0; bi < sizeof(shell_builtins__) / sizeof(shell_builtins__[0]); bi++)
    {
        if (has_prefix_ci(shell_builtins__[bi], match_prefix))
            ac__add_match(shell_builtins__[bi], false, 0);
    }
    int acnt = alias__count();
    for (int ai = 0; ai < acnt; ai++)
    {
        const char *aname = NULL;
        alias__entry(ai, &aname, NULL);
        if (aname && has_prefix_ci(aname, match_prefix))
            ac__add_match(aname, false, 0);
    }
    const char *path_env = getenv("PATH");
    if (!path_env || !path_env[0])
        path_env = "/System/Commands;/usr/bin;/bin";
    char pbuf[512];
    snprintf(pbuf, sizeof(pbuf), "%s", path_env);
    struct tin_dirent *entries = (struct tin_dirent *)malloc(sizeof(struct tin_dirent) * AC_MAX_MATCHES);
    if (!entries)
        return;
    char *dir = pbuf;
    while (*dir)
    {
        while (*dir == ' ' || *dir == ';' || *dir == ':')
            dir++;
        if (!*dir)
            break;
        char *next = dir;
        while (*next && *next != ';')
        {
            if (*next == ':')
            {
                bool is_drv = (next == dir + 1) && (((dir[0] >= 'a' && dir[0] <= 'z') || (dir[0] >= 'A' && dir[0] <= 'Z'))) && (next[1] == '\\' || next[1] == '/');
                if (!is_drv)
                    break;
            }
            next++;
        }
        char save = *next;
        *next = '\0';
        int cnt = triesta_readdir(dir, entries, AC_MAX_MATCHES);
        for (int i = 0; i < cnt; i++)
        {
            if (entries[i].is_dir)
                continue;
            char name[256];
            snprintf(name, sizeof(name), "%s", entries[i].name);
            usize nl = strlen(name);
            if (nl > 4 && (ac__strcasecmp(name + nl - 4, ".elf") == 0 || ac__strcasecmp(name + nl - 4, ".exe") == 0))
                name[nl - 4] = '\0';
            if (has_prefix_ci(name, match_prefix))
                ac__add_match(name, false, entries[i].size);
        }
        if (!save)
            break;
        dir = next + 1;
    }
    free(entries);
}
void ac__handle(char *buf, int *out_len, int *out_cursor, int max_len, bool is_reverse, const char *cwd_buf)
{
    if (*out_cursor == last_tab_pos__ && tab_match_cnt__ > 1 && tab_token_start__ >= 0)
    {
        if (is_reverse)
            tab_match_idx__ = (tab_match_idx__ - 1 + tab_match_cnt__) % tab_match_cnt__;
        else
            tab_match_idx__ = (tab_match_idx__ + 1) % tab_match_cnt__;
        ac__apply_match(buf, out_len, out_cursor, max_len, tab_match_idx__, tab_quoted__, cwd_buf);
        return;
    }
    if (is_reverse)
        return;
    char quote_ch = 0;
    int qstart = -1;
    for (int i = 0; i < *out_cursor; i++)
    {
        if (buf[i] == '"' || buf[i] == '\'')
        {
            if (quote_ch == 0)
            {
                quote_ch = buf[i];
                qstart = i;
            }
            else if (quote_ch == buf[i])
            {
                quote_ch = 0;
                qstart = -1;
            }
        }
    }
    int start = *out_cursor;
    if (quote_ch != 0 && qstart >= 0)
    {
        start = qstart + 1;
        tab_token_start__ = qstart;
        tab_quoted__ = true;
    }
    else
    {
        while (start > 0 && !ac__is_stop_char(buf[start - 1]))
            start--;
        tab_token_start__ = start;
        tab_quoted__ = false;
    }
    tab_tail_len__ = *out_len - *out_cursor;
    if (tab_tail_len__ < 0)
        tab_tail_len__ = 0;
    if (tab_tail_len__ >= (int)sizeof(tab_tail__))
        tab_tail_len__ = (int)sizeof(tab_tail__) - 1;
    if (tab_tail_len__ > 0)
        memcpy(tab_tail__, buf + *out_cursor, (usize)tab_tail_len__);
    tab_tail__[tab_tail_len__] = '\0';
    char prefix[256];
    int plen = *out_cursor - start;
    if (plen >= 255)
        plen = 254;
    for (int i = 0; i < plen; i++)
        prefix[i] = buf[start + i];
    prefix[plen] = '\0';
    bool dirs_only = false;
    bool is_cmd_pos = !tab_quoted__ && ac__detect_cmd_context(buf, tab_token_start__, prefix, &dirs_only);
    int last_slash = -1;
    for (int i = 0; i < plen; i++)
    {
        if (is_shell_path_sep(prefix[i]))
            last_slash = i;
    }
    if (shell_posix_mode__ || shell_path_div__ == CMD_DIV_SLASH)
        tab_dir_sep__ = '/';
    else if (shell_path_div__ == CMD_DIV_BACKSLASH)
        tab_dir_sep__ = '\\';
    else if (prefix[0] == '/' || strchr(prefix, '/') != NULL)
        tab_dir_sep__ = '/';
    else if (strchr(prefix, '\\') != NULL || strchr(prefix, ':') != NULL)
        tab_dir_sep__ = '\\';
    else
        tab_dir_sep__ = (shell__eff_path_display() == CMD_DISP_POSIX) ? '/' : '\\';
    char dir_to_search[256];
    char match_prefix[256];
    if (prefix[0] == '~' && (prefix[1] == '\0' || is_shell_path_sep(prefix[1])))
    {
        const char *home = getenv("HOME");
        if (!home || !home[0])
            home = "/Users/Common";
        char expanded_pre[256];
        snprintf(expanded_pre, sizeof(expanded_pre), "%s%s", home, prefix + 1);
        snprintf(prefix, sizeof(prefix), "%s", expanded_pre);
        plen = (int)strlen(prefix);
        last_slash = -1;
        for (int i = 0; i < plen; i++)
        {
            if (is_shell_path_sep(prefix[i]) || prefix[i] == '/')
                last_slash = i;
        }
        if (shell_path_div__ == CMD_DIV_BACKSLASH)
            tab_dir_sep__ = '\\';
        else
            tab_dir_sep__ = (strchr(home, '/') != NULL) ? '/' : '\\';
    }
    if (last_slash == -1)
    {
        const char *colon = (!shell_posix_mode__ && shell_path_div__ != CMD_DIV_SLASH) ? strchr(prefix, ':') : NULL;
        if (colon && colon > prefix && (colon - prefix) <= 6)
        {
            usize dlen = (usize)(colon - prefix + 1);
            memcpy(dir_to_search, prefix, dlen);
            dir_to_search[dlen] = '\\';
            dir_to_search[dlen + 1] = '\0';
            memcpy(tab_path_prefix__, prefix, dlen);
            tab_path_prefix__[dlen] = '\0';
            snprintf(match_prefix, sizeof(match_prefix), "%s", colon + 1);
        }
        else
        {
            strcpy(dir_to_search, ".");
            snprintf(match_prefix, sizeof(match_prefix), "%s", prefix);
            tab_path_prefix__[0] = '\0';
        }
    }
    else
    {
        if (last_slash == 0)
        {
            dir_to_search[0] = prefix[0];
            dir_to_search[1] = '\0';
            tab_path_prefix__[0] = prefix[0];
            tab_path_prefix__[1] = '\0';
        }
        else if (last_slash > 0 && prefix[last_slash - 1] == ':')
        {
            for (int i = 0; i <= last_slash; i++)
            {
                dir_to_search[i] = prefix[i];
                tab_path_prefix__[i] = prefix[i];
            }
            dir_to_search[last_slash + 1] = '\0';
            tab_path_prefix__[last_slash + 1] = '\0';
        }
        else
        {
            for (int i = 0; i < last_slash; i++)
                dir_to_search[i] = prefix[i];
            dir_to_search[last_slash] = '\0';
            for (int i = 0; i <= last_slash; i++)
                tab_path_prefix__[i] = prefix[i];
            tab_path_prefix__[last_slash + 1] = '\0';
        }
        snprintf(match_prefix, sizeof(match_prefix), "%s", prefix + last_slash + 1);
    }
    struct tin_dirent *all_entries = (struct tin_dirent *)malloc(sizeof(struct tin_dirent) * AC_MAX_MATCHES);
    int count = all_entries ? triesta_readdir(dir_to_search, all_entries, AC_MAX_MATCHES) : 0;
    tab_match_cnt__ = 0;
    if (count > 0)
    {
        for (int i = 0; i < count; i++)
        {
            if (strcmp(all_entries[i].name, "lost+found") == 0)
                continue;
            if (all_entries[i].name[0] == '.' && match_prefix[0] != '.')
                continue;
            if (dirs_only && !all_entries[i].is_dir)
                continue;
            if (has_prefix_ci(all_entries[i].name, match_prefix))
                ac__add_match(all_entries[i].name, all_entries[i].is_dir != 0, all_entries[i].size);
        }
    }
    if (all_entries)
        free(all_entries);
    if (is_cmd_pos && match_prefix[0] != '\0')
        ac__scan_path_cmds(match_prefix);
    if (tab_match_cnt__ > 0)
    {
        ac__sort_matches();
        tab_match_idx__ = 0;
        ac__apply_match(buf, out_len, out_cursor, max_len, 0, tab_quoted__, cwd_buf);
    }
}

// end