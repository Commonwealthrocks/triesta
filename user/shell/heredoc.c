// heredoc.c
// last updated: 27/12/2026
#include "shell.h"
#include <errno.h>
#include <stdlib.h>
#define SHELL_HD_PREFIX "/__shhd__/"
#define SHELL_HD_PIPE_MAX 61440U
struct shell_hd_slot
{
    char *body_;
    usize len_;
    bool is_expand_;
    bool is_used_;
};
static struct shell_hd_slot *hd_slots__ = NULL;
static int hd_slot_cap__ = 0;
static int hd_alloc_slot(char *body, usize len, bool is_expand)
{
    for (int i = 0; i < hd_slot_cap__; i++)
    {
        if (!hd_slots__[i].is_used_)
        {
            hd_slots__[i].body_ = body;
            hd_slots__[i].len_ = len;
            hd_slots__[i].is_expand_ = is_expand;
            hd_slots__[i].is_used_ = true;
            return i;
        }
    }
    int ncap = (hd_slot_cap__ == 0) ? 64 : (hd_slot_cap__ * 2);
    struct shell_hd_slot *ns = (struct shell_hd_slot *)realloc(hd_slots__, (usize)ncap * sizeof(*ns));
    if (!ns)
        return -1;
    for (int i = hd_slot_cap__; i < ncap; i++)
    {
        ns[i].body_ = NULL;
        ns[i].len_ = 0;
        ns[i].is_expand_ = false;
        ns[i].is_used_ = false;
    }
    int id = hd_slot_cap__;
    hd_slots__ = ns;
    hd_slot_cap__ = ncap;
    hd_slots__[id].body_ = body;
    hd_slots__[id].len_ = len;
    hd_slots__[id].is_expand_ = is_expand;
    hd_slots__[id].is_used_ = true;
    return id;
}
static void hd_free_slot(int id)
{
    if (id < 0 || id >= hd_slot_cap__ || !hd_slots__[id].is_used_)
        return;
    free(hd_slots__[id].body_);
    hd_slots__[id].body_ = NULL;
    hd_slots__[id].len_ = 0;
    hd_slots__[id].is_expand_ = false;
    hd_slots__[id].is_used_ = false;
}
bool is_shell_heredoc_path(const char *path)
{
    if (!path)
        return false;
    return strncmp(path, SHELL_HD_PREFIX, sizeof(SHELL_HD_PREFIX) - 1) == 0;
}
static bool write_all_fd(int fd, const char *buf, usize len)
{
    usize off = 0;
    while (off < len)
    {
        isize w = write(fd, buf + off, len - off);
        if (w < 0)
        {
            if (errno == EINTR)
                continue;
            return false;
        }
        if (w == 0)
            return false;
        off += (usize)w;
    }
    return true;
}
static int materialize_fd(const char *data, usize len)
{
    if (len <= SHELL_HD_PIPE_MAX)
    {
        int pfd[2];
        if (pipe(pfd) == 0)
        {
            if (len == 0 || write_all_fd(pfd[1], data, len))
            {
                close(pfd[1]);
                return pfd[0];
            }
            close(pfd[0]);
            close(pfd[1]);
        }
    }
    char tmp_path[64];
    snprintf(tmp_path, sizeof(tmp_path), "/tmp/shhdXXXXXX");
    int fd = mkstemp(tmp_path);
    if (fd >= 0)
    {
        unlink(tmp_path);
        if (len > 0 && !write_all_fd(fd, data, len))
        {
            close(fd);
            return -1;
        }
        lseek(fd, 0, SEEK_SET);
        return fd;
    }
    // fallback if /tmp is unavailable: feed large heredoc via child pipe
    int pfd[2];
    if (pipe(pfd) < 0)
        return -1;
    fflush(stdout);
    fflush(stderr);
    int pid = fork();
    if (pid < 0)
    {
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }
    if (pid == 0)
    {
        close(pfd[0]);
        write_all_fd(pfd[1], data, len);
        close(pfd[1]);
        _exit(0);
    }
    close(pfd[1]);
    return pfd[0];
}
int shell__open_heredoc_fd(const char *path)
{
    if (!is_shell_heredoc_path(path))
    {
        errno = ENOENT;
        return -1;
    }
    int id = atoi(path + (sizeof(SHELL_HD_PREFIX) - 1));
    if (id < 0 || id >= hd_slot_cap__ || !hd_slots__[id].is_used_)
    {
        errno = ENOENT;
        return -1;
    }
    const struct shell_hd_slot *slot = &hd_slots__[id];
    const char *raw = slot->body_ ? slot->body_ : "";
    if (!slot->is_expand_)
        return materialize_fd(raw, slot->len_);
    usize out_cap = slot->len_ + 1024U;
    char *out = (char *)malloc(out_cap);
    char *lbuf = (char *)malloc(SHELL_LINE_MAX);
    char *ebuf = (char *)malloc(SHELL_LINE_MAX);
    if (!out || !lbuf || !ebuf)
    {
        free(out);
        free(lbuf);
        free(ebuf);
        errno = ENOMEM;
        return -1;
    }
    usize out_len = 0;
    usize pos = 0;
    while (pos < slot->len_)
    {
        usize ls = pos;
        while (pos < slot->len_ && raw[pos] != '\n')
            pos++;
        bool has_nl = (pos < slot->len_ && raw[pos] == '\n');
        usize ll = pos - ls;
        if (has_nl)
            pos++;
        if (ll >= SHELL_LINE_MAX)
            ll = SHELL_LINE_MAX - 1;
        memcpy(lbuf, raw + ls, ll);
        lbuf[ll] = '\0';
        shell__expand_heredoc(lbuf, ebuf, SHELL_LINE_MAX);
        usize el = strlen(ebuf);
        if (out_len + el + 2U >= out_cap)
        {
            usize ncap = (out_len + el + 1024U) * 2U;
            char *nb = (char *)realloc(out, ncap);
            if (!nb)
            {
                free(out);
                free(lbuf);
                free(ebuf);
                errno = ENOMEM;
                return -1;
            }
            out = nb;
            out_cap = ncap;
        }
        if (el > 0)
        {
            memcpy(out + out_len, ebuf, el);
            out_len += el;
        }
        if (has_nl)
            out[out_len++] = '\n';
    }
    free(lbuf);
    free(ebuf);
    int fd = materialize_fd(out, out_len);
    free(out);
    return fd;
}
void shell__heredoc_cleanup(int *hd_ids, int hd_cnt, bool should_keep_slots)
{
    if (hd_ids && !should_keep_slots)
    {
        for (int h = 0; h < hd_cnt; h++)
            hd_free_slot(hd_ids[h]);
    }
    free(hd_ids);
}
static bool ensure_buf(char **io_buf, usize *io_cap, usize need)
{
    if (need <= *io_cap)
        return true;
    usize ncap = (need + 1024U) * 2U;
    char *nb = (char *)realloc(*io_buf, ncap);
    if (!nb)
        return false;
    *io_buf = nb;
    *io_cap = ncap;
    return true;
}
char *ctrl__rewrite_heredocs(const char *src, int **out_hd_ids, int *out_hd_cnt)
{
    *out_hd_ids = NULL;
    *out_hd_cnt = 0;
    int hd_cap = 0;
    usize len = strlen(src);
    usize cap = len + 1024U;
    char *out = (char *)malloc(cap);
    if (!out)
        return NULL;
    usize o = 0;
    usize i = 0;
    char q = 0;
    bool is_in_bt = false;
    while (i < len)
    {
        usize line_start = i;
        while (i < len && src[i] != '\n')
            i++;
        usize line_end = i;
        if (i < len && src[i] == '\n')
            i++;
        usize hd_pos = (usize)-1;
        int paren = 0;
        for (usize k = line_start; k < line_end; k++)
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
            if (c == '#' && (k == line_start || src[k - 1] == ' ' || src[k - 1] == '\t' || src[k - 1] == ';'))
                break;
            if (c == '<' && k + 2 < line_end && src[k + 1] == '<' && src[k + 2] == '<')
            {
                k += 2;
                continue;
            }
            if (c == '<' && k + 1 < line_end && src[k + 1] == '<')
            {
                hd_pos = k;
                break;
            }
        }
        if (hd_pos == (usize)-1)
        {
            usize chunk = line_end - line_start + (line_end < len ? 1U : 0U);
            if (!ensure_buf(&out, &cap, o + chunk + 1U))
            {
                free(out);
                return NULL;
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
        char delim[512];
        int dlen = 0;
        bool is_quoted_delim = false;
        char dq = 0;
        while (p < line_end && dlen < 511)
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
            if (!ensure_buf(&out, &cap, o + chunk + 1U))
            {
                free(out);
                return NULL;
            }
            memcpy(out + o, src + line_start, line_end - line_start);
            o += line_end - line_start;
            if (line_end < len)
                out[o++] = '\n';
            continue;
        }
        usize bcap = 256U;
        usize blen = 0;
        char *body = (char *)malloc(bcap);
        if (!body)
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
            if (!ensure_buf(&body, &bcap, blen + raw_len + 2U))
            {
                free(body);
                free(out);
                return NULL;
            }
            if (raw_len > 0)
            {
                memcpy(body + blen, src + chk_s, raw_len);
                blen += raw_len;
            }
            body[blen++] = '\n';
        }
        body[blen] = '\0';
        int slot_id = hd_alloc_slot(body, blen, !is_quoted_delim);
        if (slot_id < 0)
        {
            free(body);
            free(out);
            return NULL;
        }
        if (*out_hd_cnt >= hd_cap)
        {
            int ncap = (hd_cap == 0) ? 32 : (hd_cap * 2);
            int *np = (int *)realloc(*out_hd_ids, (usize)ncap * sizeof(int));
            if (!np)
            {
                hd_free_slot(slot_id);
                free(out);
                return NULL;
            }
            *out_hd_ids = np;
            hd_cap = ncap;
        }
        (*out_hd_ids)[(*out_hd_cnt)++] = slot_id;
        char rep[64];
        int rlen = snprintf(rep, sizeof(rep), " < %s%d ", SHELL_HD_PREFIX, slot_id);
        usize need = (hd_pos - line_start) + (usize)rlen + (line_end - p) + 2U;
        if (!ensure_buf(&out, &cap, o + need))
        {
            free(out);
            return NULL;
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
