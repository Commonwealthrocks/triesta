// autocomplete.c
// last updated: 26/12/2026
#include "shell.h"
#include <dirent.h>
#include <sys/stat.h>
#define AC_MAX_MATCHES 1024
static int last_tab_pos__ = -1;
static int tab_match_idx__ = -1;
static struct tin_dirent tab_matches__[AC_MAX_MATCHES];
static int tab_match_cnt__ = 0;
static int tab_token_start__ = -1;
static char tab_path_prefix__[PATH_MAX];
static char tab_tail__[4096];
static int tab_tail_len__ = 0;
static bool tab_quoted__ = false;
static bool is_ac_drive_prefix(const char *s, usize *out_len)
{
    if (!s || !s[0])
        return false;
    if (((s[0] >= 'a' && s[0] <= 'z') || (s[0] >= 'A' && s[0] <= 'Z')) && s[1] == ':')
    {
        *out_len = 2;
        return true;
    }
    if (s[0] == '_' && s[1] >= '2' && s[1] <= '9')
    {
        usize i = 1;
        while (s[i] >= '0' && s[i] <= '9' && i < 8)
            i++;
        if (((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z')) && s[i + 1] == ':')
        {
            *out_len = i + 2;
            return true;
        }
    }
    return false;
}
void ac__reset(void)
{
    last_tab_pos__ = -1;
    tab_match_idx__ = -1;
    tab_match_cnt__ = 0;
    tab_token_start__ = -1;
    tab_path_prefix__[0] = '\0';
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
        while (j >= 0)
        {
            int cmp = ac__strcasecmp(tab_matches__[j].name, key.name);
            if (cmp == 0)
                cmp = strcmp(tab_matches__[j].name, key.name);
            if (cmp <= 0)
                break;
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
        if (strcmp(tab_matches__[i].name, name) == 0 &&
            (tab_matches__[i].is_dir != 0) == is_dir)
            return;
    }
    struct tin_dirent *e = &tab_matches__[tab_match_cnt__++];
    memset(e, 0, sizeof(*e));
    snprintf(e->name, sizeof(e->name), "%s", name);
    e->is_dir = is_dir ? 1 : 0;
    e->size = size;
}
static bool is_ac_dir_path(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}
static bool is_ac_append_comp(char *cur, usize cap, const char *comp)
{
    usize clen = strlen(cur);
    usize nlen = strlen(comp);
    bool is_need_sep = (clen > 0 && cur[clen - 1] != '/' && cur[clen - 1] != ':');
    if (clen + (is_need_sep ? 1U : 0U) + nlen >= cap)
        return false;
    if (is_need_sep)
        cur[clen++] = '/';
    memcpy(cur + clen, comp, nlen + 1U);
    return true;
}
int shell__resolve_ci_dir(const char *path, char *out_buf, usize out_cap)
{
    if (!path || !path[0] || !out_buf || out_cap < 4U)
        return -1;
    char *cur = (char *)malloc(PATH_MAX);
    char *cand = (char *)malloc(PATH_MAX);
    char *probe = (char *)malloc(PATH_MAX);
    if (!cur || !cand || !probe)
    {
        free(cur);
        free(cand);
        free(probe);
        return -1;
    }
    cur[0] = '\0';
    const char *p = path;
    usize dlen = 0;
    if (is_ac_drive_prefix(p, &dlen) && dlen < PATH_MAX - 2U)
    {
        for (usize i = 0; i < dlen; i++)
        {
            char c = p[i];
            if (c >= 'a' && c <= 'z')
                c = (char)(c - 32);
            cur[i] = c;
        }
        cur[dlen] = '\0';
        p += dlen;
        if (*p == '\0')
        {
            if (dlen + 2U > out_cap)
            {
                free(cur);
                free(cand);
                free(probe);
                return -1;
            }
            snprintf(out_buf, out_cap, "%s/", cur);
            free(cur);
            free(cand);
            free(probe);
            return 0;
        }
        if (is_shell_path_sep(*p))
        {
            cur[dlen] = '/';
            cur[dlen + 1U] = '\0';
            while (is_shell_path_sep(*p))
                p++;
        }
    }
    else if (is_shell_path_sep(*p))
    {
        cur[0] = '/';
        cur[1] = '\0';
        while (is_shell_path_sep(*p))
            p++;
    }
    while (*p)
    {
        char comp[256];
        usize clen = 0;
        while (*p && !is_shell_path_sep(*p) && clen < sizeof(comp) - 1U)
            comp[clen++] = *p++;
        if (*p && !is_shell_path_sep(*p))
        {
            free(cur);
            free(cand);
            free(probe);
            return -1;
        }
        comp[clen] = '\0';
        while (is_shell_path_sep(*p))
            p++;
        if (clen == 0)
            continue;
        if (strcmp(comp, ".") == 0 || strcmp(comp, "..") == 0)
        {
            if (!is_ac_append_comp(cur, PATH_MAX, comp))
            {
                free(cur);
                free(cand);
                free(probe);
                return -1;
            }
            continue;
        }
        snprintf(cand, PATH_MAX, "%s", cur);
        if (!is_ac_append_comp(cand, PATH_MAX, comp))
        {
            free(cur);
            free(cand);
            free(probe);
            return -1;
        }
        if (is_ac_dir_path(cand))
        {
            snprintf(cur, PATH_MAX, "%s", cand);
            continue;
        }
        const char *scan_dir = cur[0] ? cur : ".";
        DIR *d = opendir(scan_dir);
        if (!d)
        {
            free(cur);
            free(cand);
            free(probe);
            return -1;
        }
        int hits = 0;
        char matched[256];
        matched[0] = '\0';
        struct dirent *de;
        while ((de = readdir(d)) != NULL)
        {
            if (ac__strcasecmp(de->d_name, comp) != 0)
                continue;
            bool is_dir = (de->d_type == DT_DIR);
            if (!is_dir)
            {
                snprintf(probe, PATH_MAX, "%s", cur);
                if (is_ac_append_comp(probe, PATH_MAX, de->d_name) && is_ac_dir_path(probe))
                    is_dir = true;
            }
            if (!is_dir)
                continue;
            hits++;
            if (hits == 1)
                snprintf(matched, sizeof(matched), "%s", de->d_name);
            else
                break;
        }
        closedir(d);
        if (hits > 1)
        {
            free(cur);
            free(cand);
            free(probe);
            return 1;
        }
        if (hits == 0 || !is_ac_append_comp(cur, PATH_MAX, matched))
        {
            free(cur);
            free(cand);
            free(probe);
            return -1;
        }
    }
    int ret = -1;
    if (cur[0] && strlen(cur) < out_cap)
    {
        snprintf(out_buf, out_cap, "%s", cur);
        ret = 0;
    }
    free(cur);
    free(cand);
    free(probe);
    return ret;
}
static void ac__apply_match(char *buf, int *out_len, int *out_cursor, int max_len, int idx, bool force_quote, const char *cwd_buf)
{
    bool is_dir = tab_matches__[idx].is_dir != 0;
    const char *name = tab_matches__[idx].name;
    char *full_cand = (char *)malloc(PATH_MAX);
    char *completed = (char *)malloc(PATH_MAX + 4);
    if (!full_cand || !completed)
    {
        free(full_cand);
        free(completed);
        return;
    }
    snprintf(full_cand, PATH_MAX, "%s%s%s", tab_path_prefix__, name, is_dir ? "/" : "");
    if (strchr(full_cand, ' ') || force_quote)
        snprintf(completed, PATH_MAX + 4, "\"%s\"", full_cand);
    else
        snprintf(completed, PATH_MAX + 4, "%s", full_cand);
    int pos = tab_token_start__;
    for (int i = 0; completed[i] && pos < max_len - 1; i++)
        buf[pos++] = completed[i];
    int new_cursor = pos;
    for (int i = 0; i < tab_tail_len__ && pos < max_len - 1; i++)
        buf[pos++] = tab_tail__[i];
    buf[pos] = '\0';
    free(full_cand);
    free(completed);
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
            if (prefix[k] == '/' || prefix[k] == ':')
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
        path_env = "/System/Commands:/usr/bin:/bin";
    char *pbuf = strdup(path_env);
    if (!pbuf)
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
                bool is_drv = (next == dir + 1) && (((dir[0] >= 'a' && dir[0] <= 'z') || (dir[0] >= 'A' && dir[0] <= 'Z'))) && next[1] == '/';
                if (!is_drv)
                    break;
            }
            next++;
        }
        char save = *next;
        *next = '\0';
        DIR *d = opendir(dir);
        if (d)
        {
            struct dirent *de;
            while ((de = readdir(d)) != NULL)
            {
                if (de->d_type == DT_DIR)
                    continue;
                char name[256];
                snprintf(name, sizeof(name), "%s", de->d_name);
                usize nl = strlen(name);
                if (nl > 4 && (ac__strcasecmp(name + nl - 4, ".elf") == 0 || ac__strcasecmp(name + nl - 4, ".exe") == 0))
                    name[nl - 4] = '\0';
                if (has_prefix_ci(name, match_prefix))
                    ac__add_match(name, false, 0);
            }
            closedir(d);
        }
        if (!save)
            break;
        dir = next + 1;
    }
    free(pbuf);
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
    char *prefix = (char *)malloc(PATH_MAX);
    char *dir_to_search = (char *)malloc(PATH_MAX);
    char *match_prefix = (char *)malloc(PATH_MAX);
    if (!prefix || !dir_to_search || !match_prefix)
    {
        free(prefix);
        free(dir_to_search);
        free(match_prefix);
        return;
    }
    int plen = *out_cursor - start;
    if (plen >= PATH_MAX - 1)
        plen = PATH_MAX - 2;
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
    if (prefix[0] == '~' && (prefix[1] == '\0' || is_shell_path_sep(prefix[1])))
    {
        const char *home = getenv("HOME");
        if (!home || !home[0])
            home = "/Users/Common";
        char *expanded_pre = (char *)malloc(PATH_MAX);
        if (expanded_pre)
        {
            snprintf(expanded_pre, PATH_MAX, "%s%s", home, prefix + 1);
            snprintf(prefix, PATH_MAX, "%s", expanded_pre);
            free(expanded_pre);
        }
        plen = (int)strlen(prefix);
        last_slash = -1;
        for (int i = 0; i < plen; i++)
        {
            if (is_shell_path_sep(prefix[i]))
                last_slash = i;
        }
    }
    if (last_slash == -1)
    {
        usize dlen = 0;
        if (is_ac_drive_prefix(prefix, &dlen) && dlen + 2 < PATH_MAX)
        {
            memcpy(dir_to_search, prefix, dlen);
            dir_to_search[dlen] = '/';
            dir_to_search[dlen + 1] = '\0';
            memcpy(tab_path_prefix__, prefix, dlen);
            tab_path_prefix__[dlen] = '\0';
            snprintf(match_prefix, PATH_MAX, "%s", prefix + dlen);
        }
        else
        {
            snprintf(dir_to_search, PATH_MAX, ".");
            snprintf(match_prefix, PATH_MAX, "%s", prefix);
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
        snprintf(match_prefix, PATH_MAX, "%s", prefix + last_slash + 1);
    }
    tab_match_cnt__ = 0;
    DIR *d = opendir(dir_to_search);
    if (!d && strcmp(dir_to_search, ".") != 0)
    {
        char *canon_dir = (char *)malloc(PATH_MAX);
        if (canon_dir && shell__resolve_ci_dir(dir_to_search, canon_dir, PATH_MAX) == 0)
        {
            d = opendir(canon_dir);
            if (d)
            {
                usize clen = strlen(canon_dir);
                if (clen > 0 && canon_dir[clen - 1] == '/')
                    snprintf(tab_path_prefix__, sizeof(tab_path_prefix__), "%s", canon_dir);
                else
                    snprintf(tab_path_prefix__, sizeof(tab_path_prefix__), "%s/", canon_dir);
            }
        }
        free(canon_dir);
    }
    if (d)
    {
        struct dirent *de;
        while ((de = readdir(d)) != NULL)
        {
            if (strcmp(de->d_name, "lost+found") == 0)
                continue;
            if (de->d_name[0] == '.' && match_prefix[0] != '.')
                continue;
            bool is_dir = (de->d_type == DT_DIR);
            if (dirs_only && !is_dir)
                continue;
            if (has_prefix_ci(de->d_name, match_prefix))
                ac__add_match(de->d_name, is_dir, 0);
        }
        closedir(d);
    }
    if (is_cmd_pos && match_prefix[0] != '\0')
        ac__scan_path_cmds(match_prefix);
    free(prefix);
    free(dir_to_search);
    free(match_prefix);
    if (tab_match_cnt__ > 0)
    {
        ac__sort_matches();
        tab_match_idx__ = 0;
        ac__apply_match(buf, out_len, out_cursor, max_len, 0, tab_quoted__, cwd_buf);
    }
}

// end