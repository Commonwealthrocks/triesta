// history.c
// last updated: 27/12/2026
#include "shell.h"
char shell_history__[HISTORY_MAX][1024];
int shell_history_cnt__ = 0;
int shell_last_exit__ = 0;
static bool hist_persist__ = false;
static void hist__build_path(char *out, int cap)
{
    if (!out || cap < 16)
        return;
    out[0] = '\0';
    const char *home = getenv("HOME");
    if (!home || !home[0])
        return;
    usize hl = strlen(home);
    if (hl > 0 && (home[hl - 1] == '/' || home[hl - 1] == '\\'))
        snprintf(out, (usize)cap, "%s.shell_history", home);
    else
        snprintf(out, (usize)cap, "%s/.shell_history", home);
}
void hist__set_persist(bool enabled)
{
    hist_persist__ = enabled;
}
static void hist__append_file(const char *line)
{
    if (!hist_persist__ || !line || !line[0])
        return;
    char path[256];
    hist__build_path(path, (int)sizeof(path));
    if (!path[0])
        return;
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd < 0)
        return;
    write(fd, line, strlen(line));
    write(fd, "\n", 1);
    close(fd);
}
static void hist__add_raw(const char *line, bool persist_now)
{
    if (!line || !line[0])
        return;
    if (shell_history_cnt__ > 0 &&
        strcmp(shell_history__[(shell_history_cnt__ - 1) % HISTORY_MAX], line) == 0)
        return;
    int len = (int)strlen(line);
    if (len >= 1023)
        len = 1023;
    int slot = shell_history_cnt__ % HISTORY_MAX;
    for (int i = 0; i < len; i++)
        shell_history__[slot][i] = line[i];
    shell_history__[slot][len] = '\0';
    shell_history_cnt__++;
    if (persist_now)
        hist__append_file(shell_history__[slot]);
}
void hist__add(const char *line)
{
    hist__add_raw(line, hist_persist__);
}
const char *hist__fetch(int idx)
{
    if (idx < 0 || idx >= shell_history_cnt__)
        return "";
    if (shell_history_cnt__ - idx > HISTORY_MAX)
        return "";
    return shell_history__[idx % HISTORY_MAX];
}
void hist__load(void)
{
    char path[256];
    hist__build_path(path, (int)sizeof(path));
    if (!path[0])
        return;
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return;
    char buf[512];
    char line[1024];
    int lpos = 0;
    for (;;)
    {
        int n = (int)read(fd, buf, sizeof(buf));
        if (n <= 0)
            break;
        for (int i = 0; i < n; i++)
        {
            char c = buf[i];
            if (c == '\r')
                continue;
            if (c == '\n')
            {
                line[lpos] = '\0';
                if (lpos > 0)
                    hist__add_raw(line, false);
                lpos = 0;
            }
            else if (lpos < (int)sizeof(line) - 1)
            {
                line[lpos++] = c;
            }
        }
    }
    if (lpos > 0)
    {
        line[lpos] = '\0';
        hist__add_raw(line, false);
    }
    close(fd);
}
void hist__save(void)
{
    if (!hist_persist__)
        return;
    char path[256];
    hist__build_path(path, (int)sizeof(path));
    if (!path[0])
        return;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        return;
    int start = (shell_history_cnt__ > HISTORY_MAX) ? (shell_history_cnt__ - HISTORY_MAX) : 0;
    for (int i = start; i < shell_history_cnt__; i++)
    {
        const char *h = hist__fetch(i);
        if (h && h[0])
        {
            write(fd, h, strlen(h));
            write(fd, "\n", 1);
        }
    }
    close(fd);
}
void hist__clear(void)
{
    shell_history_cnt__ = 0;
    memset(shell_history__, 0, sizeof(shell_history__));
    hist__save();
}
static int hist__split_spans(const char *line, int starts[64], int ends[64])
{
    if (!line)
        return 0;
    int ntok = 0;
    int i = 0;
    while (line[i] && ntok < 64)
    {
        while (line[i] == ' ' || line[i] == '\t')
            i++;
        if (!line[i])
            break;
        starts[ntok] = i;
        char q = 0;
        while (line[i])
        {
            if (line[i] == '\\' && q != '\'' && line[i + 1])
            {
                i += 2;
                continue;
            }
            if (line[i] == '"' || line[i] == '\'')
            {
                if (q == 0)
                    q = line[i];
                else if (q == line[i])
                    q = 0;
                i++;
                continue;
            }
            if (q == 0 && (line[i] == ' ' || line[i] == '\t'))
                break;
            i++;
        }
        ends[ntok] = i;
        ntok++;
    }
    return ntok;
}
bool hist__extract_arg(const char *line, int which, char *out, int cap)
{
    if (!out || cap <= 0)
        return false;
    out[0] = '\0';
    int starts[64];
    int ends[64];
    int ntok = hist__split_spans(line, starts, ends);
    if (ntok <= 0)
        return false;
    if (which == -2)
    {
        if (ntok < 2)
            return true;
        int pos = 0;
        for (int s = starts[1]; s < ends[ntok - 1] && pos < cap - 1; s++)
            out[pos++] = line[s];
        out[pos] = '\0';
        return true;
    }
    int idx = (which < 0) ? (ntok - 1) : which;
    if (idx >= ntok)
        return false;
    int len = ends[idx] - starts[idx];
    if (len >= cap)
        len = cap - 1;
    memcpy(out, line + starts[idx], (usize)len);
    out[len] = '\0';
    return true;
}
static bool hist__append_str(char *out, int *out_pos, int cap, const char *s)
{
    while (s && *s)
    {
        if (*out_pos >= cap - 1)
            return false;
        out[(*out_pos)++] = *s++;
    }
    out[*out_pos] = '\0';
    return true;
}
int hist__expand_line(const char *in, char *out, int cap, bool *out_did_expand)
{
    if (out_did_expand)
        *out_did_expand = false;
    if (!in || !out || cap <= 1)
        return -1;
    const char *trim = in;
    while (*trim == ' ' || *trim == '\t')
        trim++;
    if (trim[0] == '^')
    {
        const char *mid = strchr(trim + 1, '^');
        if (mid)
        {
            if (shell_history_cnt__ <= 0)
            {
                fprintf(stderr, "shell: %s: event not found.\n\n", trim);
                return -1;
            }
            const char *prev = hist__fetch(shell_history_cnt__ - 1);
            int old_len = (int)(mid - (trim + 1));
            const char *new_start = mid + 1;
            const char *end_hat = strchr(new_start, '^');
            int new_len = end_hat ? (int)(end_hat - new_start) : (int)strlen(new_start);
            char old_pat[256];
            if (old_len >= (int)sizeof(old_pat))
                old_len = (int)sizeof(old_pat) - 1;
            memcpy(old_pat, trim + 1, (usize)old_len);
            old_pat[old_len] = '\0';
            const char *hit = old_pat[0] ? strstr(prev, old_pat) : prev;
            if (!hit)
            {
                fprintf(stderr, "shell: ^%s^ substitution failed.\n\n", old_pat);
                return -1;
            }
            int op = 0;
            for (const char *p = prev; p < hit && op < cap - 1; p++)
                out[op++] = *p;
            for (int k = 0; k < new_len && op < cap - 1; k++)
                out[op++] = new_start[k];
            if (!hist__append_str(out, &op, cap, hit + old_len))
                return -1;
            if (out_did_expand)
                *out_did_expand = true;
            return 0;
        }
    }
    int o = 0;
    out[0] = '\0';
    bool in_single = false;
    bool in_double = false;
    bool did = false;
    for (int i = 0; in[i];)
    {
        if (!in_double && in[i] == '\'')
        {
            in_single = !in_single;
            if (o < cap - 1)
                out[o++] = in[i++];
            else
                return -1;
            continue;
        }
        if (!in_single && in[i] == '"')
        {
            in_double = !in_double;
            if (o < cap - 1)
                out[o++] = in[i++];
            else
                return -1;
            continue;
        }
        if (in_single)
        {
            if (o < cap - 1)
                out[o++] = in[i++];
            else
                return -1;
            continue;
        }
        if (in[i] == '\\' && in[i + 1] == '!')
        {
            if (o < cap - 1)
                out[o++] = '!';
            else
                return -1;
            i += 2;
            did = true;
            continue;
        }
        if (in[i] == '!' && !(i > 0 && in[i - 1] == '$') && in[i + 1] != '\0' && in[i + 1] != ' ' && in[i + 1] != '\t' && in[i + 1] != '=' && in[i + 1] != '"' && in[i + 1] != '\'' && in[i + 1] != '/' && in[i + 1] != ';' && in[i + 1] != '&' && in[i + 1] != '|' && in[i + 1] != ')' && in[i + 1] != '}' && in[i + 1] != '\n')
        {
            char repl[1024];
            repl[0] = '\0';
            int advance = 0;
            bool ok = false;
            if (in[i + 1] == '!')
            {
                advance = 2;
                if (shell_history_cnt__ > 0)
                {
                    snprintf(repl, sizeof(repl), "%s", hist__fetch(shell_history_cnt__ - 1));
                    ok = (repl[0] != '\0');
                }
            }
            else if (in[i + 1] == '$' || in[i + 1] == '^' || in[i + 1] == '*')
            {
                advance = 2;
                if (shell_history_cnt__ > 0)
                {
                    int w = (in[i + 1] == '$') ? -1 : ((in[i + 1] == '^') ? 1 : -2);
                    ok = hist__extract_arg(hist__fetch(shell_history_cnt__ - 1), w, repl, (int)sizeof(repl));
                }
            }
            else if ((in[i + 1] >= '0' && in[i + 1] <= '9') ||
                     (in[i + 1] == '-' && in[i + 2] >= '0' && in[i + 2] <= '9'))
            {
                char *endp = NULL;
                long num = strtol(&in[i + 1], &endp, 10);
                advance = (int)(endp - &in[i]);
                int target = (num < 0) ? (shell_history_cnt__ + (int)num) : ((int)num - 1);
                const char *h = hist__fetch(target);
                if (h && h[0])
                {
                    snprintf(repl, sizeof(repl), "%s", h);
                    ok = true;
                }
            }
            else
            {
                int k = i + 1;
                while (in[k] && in[k] != ' ' && in[k] != '\t' && in[k] != ';' && in[k] != '|' && in[k] != '&' && in[k] != '>' && in[k] != '<' && in[k] != '"' && in[k] != '\'')
                    k++;
                advance = k - i;
                int plen = k - (i + 1);
                char pfx[256];
                if (plen >= (int)sizeof(pfx))
                    plen = (int)sizeof(pfx) - 1;
                memcpy(pfx, &in[i + 1], (usize)plen);
                pfx[plen] = '\0';
                int lowest = (shell_history_cnt__ > HISTORY_MAX) ? (shell_history_cnt__ - HISTORY_MAX) : 0;
                for (int hi = shell_history_cnt__ - 1; hi >= lowest; hi--)
                {
                    const char *h = hist__fetch(hi);
                    if (h && strncmp(h, pfx, (usize)plen) == 0)
                    {
                        snprintf(repl, sizeof(repl), "%s", h);
                        ok = true;
                        break;
                    }
                }
            }
            if (!ok)
            {
                fprintf(stderr, "shell: %.*s: event not found.\n\n", advance, &in[i]);
                return -1;
            }
            if (!hist__append_str(out, &o, cap, repl))
                return -1;
            i += advance;
            did = true;
            continue;
        }
        if (o >= cap - 1)
            return -1;
        out[o++] = in[i++];
    }
    out[o] = '\0';
    if (out_did_expand)
        *out_did_expand = did;
    return 0;
}

// end