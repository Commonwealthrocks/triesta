// line_editor.c
// last updated: 26/12/2026
#include "shell.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
static int prev_cursor_row__ = 0;
static int cpr_probe_state__ = 0;
static char probe_pushback__[512];
static int probe_pb_head__ = 0;
static int probe_pb_tail__ = 0;
static int raw_ungetc__ = -1;
void shell__restore_termios(void)
{
    if (isatty(1))
    {
        const char *rst = "\033[?1000l\033[?1002l\033[?1003l\033[?1004l\033[?1006l\033[?2004l\033[?25h\033>";
        write(1, rst, (usize)strlen(rst));
    }
    if (!isatty(0))
        return;
    if (is_shell_interactive__)
    {
        pid_t pg = getpgrp();
        if (pg > 1 && tcgetpgrp(0) != pg)
            tcsetpgrp(0, pg);
    }
    int fl = fcntl(0, F_GETFL);
    if (fl >= 0 && (fl & O_NONBLOCK))
        fcntl(0, F_SETFL, fl & ~O_NONBLOCK);
    tcflow(0, TCOON);
    struct termios t;
    if (tcgetattr(0, &t) != 0)
        return;
    t.c_iflag = ICRNL | IXON;
    t.c_oflag = OPOST | ONLCR;
    t.c_cflag = CS8 | CREAD;
    t.c_lflag = ICANON | ECHO | ECHOE | ECHOK | ISIG | IEXTEN;
    t.c_cc[VINTR] = 3;
    t.c_cc[VQUIT] = 28;
    t.c_cc[VERASE] = 127;
    t.c_cc[VKILL] = 21;
    t.c_cc[VEOF] = 4;
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    t.c_cc[VSTART] = 17;
    t.c_cc[VSTOP] = 19;
    t.c_cc[VWERASE] = 23;
    t.c_cc[VSUSP] = 26;
    tcsetattr(0, TCSANOW, &t);
}
static void fetch_term_winsize(int *out_rows, int *out_cols)
{
    struct winsize ws = {0, 0, 0, 0};
    if ((ioctl(1, TIOCGWINSZ, &ws) == 0 || ioctl(0, TIOCGWINSZ, &ws) == 0) &&
        ws.ws_col > 0 && ws.ws_row > 0)
    {
        if (out_rows)
            *out_rows = (int)ws.ws_row;
        if (out_cols)
            *out_cols = (int)ws.ws_col;
        return;
    }
    if (out_rows)
        *out_rows = 24;
    if (out_cols)
        *out_cols = 80;
}
static int fetch_term_cols(void)
{
    int rows = 24;
    int cols = 80;
    fetch_term_winsize(&rows, &cols);
    return cols;
}
static int fetch_prompt_len(const char *cwd_buf)
{
    const char *cwd = cwd_buf ? cwd_buf : "C:";
    return (int)strlen(cwd) + 2;
}
void shell__probe_winsize(void)
{
    if (!isatty(0) || !isatty(1))
        return;
    // ptys get an exact size from their master, so a late cpr reply
    // would only leak into the line editor as stray input?
    unsigned int ptn = 0;
    if (ioctl(0, TIOCGPTN, &ptn) == 0)
        return;
    struct termios orig_term;
    if (tcgetattr(0, &orig_term) != 0)
        return;
    struct termios raw = orig_term;
    raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ECHOE | ECHOK | ISIG);
    raw.c_iflag &= ~(tcflag_t)(ICRNL | IXON);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(0, TCSANOW, &raw) != 0)
        return;
    const char *query = "\033[s\033[999;999H\033[6n\033[u";
    write(1, query, (usize)strlen(query));
    char resp[512];
    int rlen = 0;
    bool has_cpr_end = false;
    while (rlen < (int)sizeof(resp) - 1)
    {
        struct pollfd pfd;
        pfd.fd = 0;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int wait_ms = (rlen == 0) ? 40 : (has_cpr_end ? 15 : 25);
        int pr = poll(&pfd, 1, wait_ms);
        if (pr <= 0 || !(pfd.revents & POLLIN))
            break;
        u8 ch = 0;
        int n = read(0, &ch, 1);
        if (n <= 0)
            break;
        resp[rlen++] = (char)ch;
        if (ch == 'R')
            has_cpr_end = true;
    }
    resp[rlen] = '\0';
    tcsetattr(0, TCSANOW, &orig_term);
    int best_rows = 0;
    int best_cols = 0;
    u8 is_cpr_byte[512];
    memset(is_cpr_byte, 0, sizeof(is_cpr_byte));
    // prefer latest CPR reply so serial terminal wins after VGA probe
    for (int i = 0; i + 4 < rlen; i++)
    {
        if (resp[i] == '\033' && resp[i + 1] == '[')
        {
            int j = i + 2;
            int rows = 0;
            int cols = 0;
            while (j < rlen && resp[j] >= '0' && resp[j] <= '9')
                rows = rows * 10 + (resp[j++] - '0');
            if (j < rlen && resp[j] == ';')
            {
                j++;
                while (j < rlen && resp[j] >= '0' && resp[j] <= '9')
                    cols = cols * 10 + (resp[j++] - '0');
                if (j < rlen && resp[j] == 'R' &&
                    rows > 0 && cols > 0 && rows <= 500 && cols <= 500)
                {
                    best_rows = rows;
                    best_cols = cols;
                    for (int k = i; k <= j; k++)
                        is_cpr_byte[k] = 1;
                    i = j;
                }
            }
        }
    }
    if (best_rows > 0 && best_cols > 0)
    {
        cpr_probe_state__ = 1;
        struct winsize ws = {0, 0, 0, 0};
        ws.ws_row = (u16)best_rows;
        ws.ws_col = (u16)best_cols;
        ws.ws_xpixel = (u16)(best_cols * 9);
        ws.ws_ypixel = (u16)(best_rows * 16);
        ioctl(0, TIOCSWINSZ, &ws);
        ioctl(1, TIOCSWINSZ, &ws);
    }
    else if (cpr_probe_state__ == 0)
    {
        cpr_probe_state__ = -1;
    }
    for (int k = 0;
         k < rlen && probe_pb_tail__ < (int)sizeof(probe_pushback__); k++)
    {
        if (!is_cpr_byte[k])
            probe_pushback__[probe_pb_tail__++] = resp[k];
    }
}
int shell__has_cpr_terminal(void)
{
    return cpr_probe_state__;
}
static int editor__read_raw_byte(void)
{
    if (raw_ungetc__ >= 0)
    {
        int ch = raw_ungetc__;
        raw_ungetc__ = -1;
        return ch;
    }
    if (probe_pb_head__ < probe_pb_tail__)
        return (u8)probe_pushback__[probe_pb_head__++];
    probe_pb_head__ = 0;
    probe_pb_tail__ = 0;
    bool did_reclaim_pgrp = false;
    for (;;)
    {
        u8 ch = 0;
        int r = read(0, &ch, 1);
        if (r > 0)
            return (int)ch;
        if (r < 0 && errno == EINTR)
            continue;
        if (r < 0 && errno == EAGAIN)
        {
            int fl = fcntl(0, F_GETFL);
            if (fl >= 0 && (fl & O_NONBLOCK))
            {
                fcntl(0, F_SETFL, fl & ~O_NONBLOCK);
                continue;
            }
        }
        if (r < 0 && errno == EIO && !did_reclaim_pgrp && is_shell_interactive__ && isatty(0))
        {
            pid_t pg = getpgrp();
            if (pg > 1 && tcsetpgrp(0, pg) == 0)
            {
                did_reclaim_pgrp = true;
                continue;
            }
        }
        return -1;
    }
}
static int editor__read_raw_byte_timeout(int timeout_ms)
{
    if (raw_ungetc__ >= 0 || probe_pb_head__ < probe_pb_tail__)
        return editor__read_raw_byte();
    struct pollfd pfd;
    pfd.fd = 0;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int pr = poll(&pfd, 1, timeout_ms);
    if (pr <= 0 || !(pfd.revents & POLLIN))
        return -2;
    return editor__read_raw_byte();
}
static void editor__drain_st_seq(void)
{
    bool is_prev_esc = false;
    for (int i = 0; i < 256; i++)
    {
        int ch = editor__read_raw_byte_timeout(40);
        if (ch < 0 || ch == '\007')
            break;
        if (is_prev_esc)
        {
            if (ch == '\\')
                break;
            is_prev_esc = (ch == '\033');
            continue;
        }
        if (ch == '\033')
            is_prev_esc = true;
    }
}
static char kill_buf__[2048];
static int editor__append_fmt(char *out, int n, usize cap, const char *fmt, int arg)
{
    if ((usize)n >= cap)
        return n;
    int avail = (int)(cap - (usize)n);
    if (avail <= 1)
        return n;
    int w = snprintf(out + n, (usize)avail, fmt, arg);
    if (w <= 0)
        return n;
    return n + ((w < avail) ? w : (avail - 1));
}
static int editor__append_str_fmt(char *out, int n, usize cap, const char *cwd)
{
    if ((usize)n >= cap)
        return n;
    int avail = (int)(cap - (usize)n);
    if (avail <= 1)
        return n;
    int w = snprintf(out + n, (usize)avail, "\r\033[J\033[32m%s>\033[0m ", cwd);
    if (w <= 0)
        return n;
    return n + ((w < avail) ? w : (avail - 1));
}
void shell__redraw_line(char *buf, int len, int cursor, const char *cwd_buf)
{
    char stack_out[4096];
    const char *cwd = cwd_buf ? cwd_buf : "C:";
    int prompt_len = fetch_prompt_len(cwd_buf);
    usize need = (usize)len + (usize)prompt_len + 128;
    char *heap_out = (need > sizeof(stack_out)) ? malloc(need) : NULL;
    char *out = heap_out ? heap_out : stack_out;
    usize out_cap = heap_out ? need : sizeof(stack_out);
    int n = 0;
    int rows = 24;
    int cols = 80;
    fetch_term_winsize(&rows, &cols);
    if (cols < 1)
        cols = 80;
    if (rows < 1)
        rows = 24;
    if (prev_cursor_row__ > 0)
    {
        int up = prev_cursor_row__;
        if (up >= rows)
            up = rows - 1;
        n = editor__append_fmt(out, n, out_cap, "\033[%dA", up);
    }
    n = editor__append_str_fmt(out, n, out_cap, cwd);
    int avail = (int)out_cap - n - 48;
    int draw_len = (avail > 0) ? (len < avail ? len : avail) : 0;
    if (draw_len > 0)
    {
        memcpy(out + n, buf, (usize)draw_len);
        n += draw_len;
    }
    int end_pos = prompt_len + draw_len;
    int cur_pos = prompt_len + (cursor < draw_len ? cursor : draw_len);
    int end_row = (end_pos > 0) ? ((end_pos - 1) / cols) : 0;
    if (cur_pos < end_pos)
    {
        int cur_row = cur_pos / cols;
        int cur_col = cur_pos % cols;
        if (end_row > cur_row)
            n = editor__append_fmt(out, n, out_cap, "\033[%dA", end_row - cur_row);
        if (cur_col == 0 && (usize)n + 1 < out_cap)
            out[n++] = '\r';
        else
            n = editor__append_fmt(out, n, out_cap, "\033[%dG", cur_col + 1);
        prev_cursor_row__ = (cur_row >= rows) ? (rows - 1) : cur_row;
    }
    else
    {
        prev_cursor_row__ = (end_row >= rows) ? (rows - 1) : end_row;
    }
    out[n] = '\0';
    write(1, out, (usize)n);
    if (heap_out)
        free(heap_out);
}
static void editor__hist_step(char *buf, int max_len, int *out_len, int *out_cursor, int *out_hist_idx, bool is_up, char *draft_buf, int draft_cap, int *draft_len, const char *cwd_buf)
{
    if (is_up)
    {
        if (*out_hist_idx <= 0 ||
            (shell_history_cnt__ - *out_hist_idx >= HISTORY_MAX))
            return;
        if (*out_hist_idx == shell_history_cnt__ && draft_buf && draft_len && draft_cap > 0)
        {
            int dlen = (*out_len < max_len) ? *out_len : (max_len - 1);
            if (dlen >= draft_cap)
                dlen = draft_cap - 1;
            memcpy(draft_buf, buf, (usize)dlen);
            draft_buf[dlen] = '\0';
            *draft_len = dlen;
        }
        (*out_hist_idx)--;
    }
    else
    {
        if (*out_hist_idx >= shell_history_cnt__)
            return;
        (*out_hist_idx)++;
    }
    if (*out_hist_idx == shell_history_cnt__)
    {
        int dlen = (draft_buf && draft_len) ? *draft_len : 0;
        if (dlen >= max_len)
            dlen = max_len - 1;
        if (draft_cap > 0 && dlen >= draft_cap)
            dlen = draft_cap - 1;
        if (dlen > 0)
            memcpy(buf, draft_buf, (usize)dlen);
        buf[dlen] = '\0';
        *out_len = dlen;
        *out_cursor = dlen;
    }
    else
    {
        const char *h = hist__fetch(*out_hist_idx);
        int hlen = (int)strlen(h);
        if (hlen >= max_len)
            hlen = max_len - 1;
        for (int i = 0; i < hlen; i++)
            buf[i] = h[i];
        buf[hlen] = '\0';
        *out_len = hlen;
        *out_cursor = hlen;
    }
    shell__redraw_line(buf, *out_len, *out_cursor, cwd_buf);
}
static void editor__hist_prefix_step(char *buf, int max_len, int *out_len, int *out_cursor, int *out_hist_idx, int prefix_len, bool is_up, char *draft_buf, int draft_cap, int *draft_len, const char *cwd_buf)
{
    if (prefix_len <= 0)
    {
        editor__hist_step(buf, max_len, out_len, out_cursor, out_hist_idx, is_up, draft_buf, draft_cap, draft_len, cwd_buf);
        return;
    }
    int lowest = (shell_history_cnt__ > HISTORY_MAX) ? (shell_history_cnt__ - HISTORY_MAX) : 0;
    if (draft_cap > 0 && prefix_len >= draft_cap)
        prefix_len = draft_cap - 1;
    if (is_up)
    {
        if (*out_hist_idx == shell_history_cnt__ && draft_buf && draft_len && draft_cap > 0)
        {
            int dlen = (*out_len < max_len) ? *out_len : (max_len - 1);
            if (dlen >= draft_cap)
                dlen = draft_cap - 1;
            memcpy(draft_buf, buf, (usize)dlen);
            draft_buf[dlen] = '\0';
            *draft_len = dlen;
        }
        for (int idx = *out_hist_idx - 1; idx >= lowest; idx--)
        {
            const char *h = hist__fetch(idx);
            if (h && strncmp(h, draft_buf, (usize)prefix_len) == 0)
            {
                *out_hist_idx = idx;
                int hlen = (int)strlen(h);
                if (hlen >= max_len)
                    hlen = max_len - 1;
                memcpy(buf, h, (usize)hlen);
                buf[hlen] = '\0';
                *out_len = hlen;
                *out_cursor = hlen;
                shell__redraw_line(buf, *out_len, *out_cursor, cwd_buf);
                return;
            }
        }
    }
    else
    {
        for (int idx = *out_hist_idx + 1; idx < shell_history_cnt__; idx++)
        {
            const char *h = hist__fetch(idx);
            if (h && strncmp(h, draft_buf, (usize)prefix_len) == 0)
            {
                *out_hist_idx = idx;
                int hlen = (int)strlen(h);
                if (hlen >= max_len)
                    hlen = max_len - 1;
                memcpy(buf, h, (usize)hlen);
                buf[hlen] = '\0';
                *out_len = hlen;
                *out_cursor = hlen;
                shell__redraw_line(buf, *out_len, *out_cursor, cwd_buf);
                return;
            }
        }
        *out_hist_idx = shell_history_cnt__;
        int dlen = (draft_buf && draft_len) ? *draft_len : 0;
        if (dlen >= max_len)
            dlen = max_len - 1;
        if (dlen > 0)
            memcpy(buf, draft_buf, (usize)dlen);
        buf[dlen] = '\0';
        *out_len = dlen;
        *out_cursor = dlen;
        shell__redraw_line(buf, *out_len, *out_cursor, cwd_buf);
    }
}
static void editor__save_kill(const char *s, int n)
{
    if (!s || n <= 0)
        return;
    if (n >= (int)sizeof(kill_buf__))
        n = (int)sizeof(kill_buf__) - 1;
    memcpy(kill_buf__, s, (usize)n);
    kill_buf__[n] = '\0';
}
static void editor__del_word_left(char *buf, int *out_len, int *out_cursor, const char *cwd_buf)
{
    if (*out_cursor <= 0)
        return;
    int start_cur = *out_cursor;
    while (*out_cursor > 0 && buf[*out_cursor - 1] == ' ')
        (*out_cursor)--;
    while (*out_cursor > 0 && buf[*out_cursor - 1] != ' ')
        (*out_cursor)--;
    int del_cnt = start_cur - *out_cursor;
    editor__save_kill(buf + *out_cursor, del_cnt);
    for (int i = *out_cursor; i < *out_len - del_cnt; i++)
        buf[i] = buf[i + del_cnt];
    *out_len -= del_cnt;
    buf[*out_len] = '\0';
    shell__redraw_line(buf, *out_len, *out_cursor, cwd_buf);
}
static void editor__del_word_right(char *buf, int *out_len, int cursor, const char *cwd_buf)
{
    int end_cur = cursor;
    while (end_cur < *out_len && buf[end_cur] == ' ')
        end_cur++;
    while (end_cur < *out_len && buf[end_cur] != ' ')
        end_cur++;
    int del_cnt = end_cur - cursor;
    editor__save_kill(buf + cursor, del_cnt);
    for (int i = cursor; i < *out_len - del_cnt; i++)
        buf[i] = buf[i + del_cnt];
    *out_len -= del_cnt;
    buf[*out_len] = '\0';
    shell__redraw_line(buf, *out_len, cursor, cwd_buf);
}
static void editor__word_case(char *buf, int len, int *out_cursor, int mode, const char *cwd_buf)
{
    int c = *out_cursor;
    while (c < len && buf[c] == ' ')
        c++;
    bool first = true;
    while (c < len && buf[c] != ' ')
    {
        char ch = buf[c];
        if (mode == 0 && ch >= 'a' && ch <= 'z')
            buf[c] = (char)(ch - 32);
        else if (mode == 1 && ch >= 'A' && ch <= 'Z')
            buf[c] = (char)(ch + 32);
        else if (mode == 2)
        {
            if (first && ch >= 'a' && ch <= 'z')
                buf[c] = (char)(ch - 32);
            else if (!first && ch >= 'A' && ch <= 'Z')
                buf[c] = (char)(ch + 32);
        }
        first = false;
        c++;
    }
    *out_cursor = c;
    shell__redraw_line(buf, len, *out_cursor, cwd_buf);
}
static void editor__transpose_words(char *buf, int len, int *out_cursor, const char *cwd_buf)
{
    int pos = *out_cursor;
    while (pos > 0 && buf[pos - 1] == ' ')
        pos--;
    if (pos == 0)
        return;
    int w2_end = pos;
    while (w2_end < len && buf[w2_end] != ' ')
        w2_end++;
    int w2_start = pos;
    while (w2_start > 0 && buf[w2_start - 1] != ' ')
        w2_start--;
    int sep_end = w2_start;
    while (sep_end > 0 && buf[sep_end - 1] == ' ')
        sep_end--;
    if (sep_end == 0)
        return;
    int w1_start = sep_end;
    while (w1_start > 0 && buf[w1_start - 1] != ' ')
        w1_start--;
    int w1_len = sep_end - w1_start;
    int sep_len = w2_start - sep_end;
    int w2_len = w2_end - w2_start;
    char tmp[2048];
    int total = w2_len + sep_len + w1_len;
    if (w1_start + total >= (int)sizeof(tmp))
        return;
    memcpy(tmp, buf + w2_start, (usize)w2_len);
    memcpy(tmp + w2_len, buf + sep_end, (usize)sep_len);
    memcpy(tmp + w2_len + sep_len, buf + w1_start, (usize)w1_len);
    memcpy(buf + w1_start, tmp, (usize)total);
    *out_cursor = w2_end;
    shell__redraw_line(buf, len, *out_cursor, cwd_buf);
}
static int editor__isearch_find(const char *query, int start_idx, bool reverse)
{
    int lowest = (shell_history_cnt__ > HISTORY_MAX) ? (shell_history_cnt__ - HISTORY_MAX) : 0;
    if (reverse)
    {
        for (int i = start_idx; i >= lowest; i--)
        {
            const char *h = hist__fetch(i);
            if (h && (!query[0] || strstr(h, query) != NULL))
                return i;
        }
    }
    else
    {
        for (int i = start_idx; i < shell_history_cnt__; i++)
        {
            const char *h = hist__fetch(i);
            if (h && (!query[0] || strstr(h, query) != NULL))
                return i;
        }
    }
    return -1;
}
static bool editor__isearch(char *buf, int *out_len, int *out_cursor, int max_len, bool reverse, const char *cwd_buf)
{
    char saved_buf[2048];
    int slen = (*out_len < (int)sizeof(saved_buf)) ? *out_len : (int)sizeof(saved_buf) - 1;
    memcpy(saved_buf, buf, (usize)slen);
    saved_buf[slen] = '\0';
    int saved_cur = *out_cursor;
    char query[256] = {0};
    int qlen = 0;
    int match_idx = shell_history_cnt__ - 1;
    for (;;)
    {
        const char *matched = (match_idx >= 0 && match_idx < shell_history_cnt__) ? hist__fetch(match_idx) : "";
        char ui[2560];
        snprintf(ui, sizeof(ui), "\r\033[K(%s)`%s': %s", reverse ? "reverse-i-search" : "i-search", query, matched);
        write(1, ui, strlen(ui));
        int key = editor__read_raw_byte();
        if (key < 0)
            return false;
        if (key == 7 || key == 3)
        {
            memcpy(buf, saved_buf, (usize)slen);
            buf[slen] = '\0';
            *out_len = slen;
            *out_cursor = saved_cur;
            shell__redraw_line(buf, *out_len, *out_cursor, cwd_buf);
            return false;
        }
        if (key == 18 || key == 19)
        {
            reverse = (key == 18);
            int next_idx = editor__isearch_find(query, reverse ? (match_idx - 1) : (match_idx + 1), reverse);
            if (next_idx >= 0)
                match_idx = next_idx;
            continue;
        }
        if (key == '\r' || key == '\n' || key == 27)
        {
            if (matched[0])
            {
                int ml = (int)strlen(matched);
                if (ml >= max_len)
                    ml = max_len - 1;
                memcpy(buf, matched, (usize)ml);
                buf[ml] = '\0';
                *out_len = ml;
                *out_cursor = ml;
            }
            shell__redraw_line(buf, *out_len, *out_cursor, cwd_buf);
            return (key == '\r' || key == '\n');
        }
        if (key == '\b' || key == 127)
        {
            if (qlen > 0)
            {
                query[--qlen] = '\0';
                int found = editor__isearch_find(query, shell_history_cnt__ - 1, reverse);
                if (found >= 0)
                    match_idx = found;
            }
            continue;
        }
        if (key >= 32 && key <= 126 && qlen < (int)sizeof(query) - 1)
        {
            query[qlen++] = (char)key;
            query[qlen] = '\0';
            int found = editor__isearch_find(query, (match_idx >= 0) ? match_idx : (shell_history_cnt__ - 1), reverse);
            if (found >= 0)
                match_idx = found;
        }
    }
}
void shell__readline(char *out_buf, int max_len, const char *cwd_buf)
{
    int len = 0;
    int cursor = 0;
    int cur_hist_idx = shell_history_cnt__;
    char draft_buf[2048];
    int draft_len = 0;
    draft_buf[0] = '\0';
    int prefix_search_len = -1;
    int alt_dot_hist_idx = shell_history_cnt__;
    int alt_dot_last_len = 0;
    bool is_pasting = false;
    prev_cursor_row__ = 0;
    ac__reset();
    struct termios orig_term;
    struct termios raw;
    bool has_tty = isatty(0) && tcgetattr(0, &orig_term) == 0;
    if (has_tty)
    {
        raw = orig_term;
        raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ECHOE | ECHOK | ISIG);
        raw.c_iflag &= ~(tcflag_t)(ICRNL | IXON);
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        tcflow(0, TCOON);
        tcsetattr(0, TCSANOW, &raw);
    }
    for (;;)
    {
        if (has_tty)
        {
            struct termios cur_t;
            if (tcgetattr(0, &cur_t) == 0 &&
                ((cur_t.c_lflag & (ICANON | ECHO | ISIG)) != 0 ||
                 (cur_t.c_iflag & (ICRNL | IXON)) != 0 ||
                 cur_t.c_cc[VMIN] != 1))
            {
                tcflow(0, TCOON);
                tcsetattr(0, TCSANOW, &raw);
            }
        }
        int key = editor__read_raw_byte();
        if (key < 0)
        {
            if (has_tty)
                tcsetattr(0, TCSANOW, &orig_term);
            prev_cursor_row__ = 0;
            exit(0);
        }
        char c = (char)key;
        if (c == '\033')
        {
            ac__reset();
            int nkey = editor__read_raw_byte();
            if (nkey < 0)
            {
                if (has_tty)
                    tcsetattr(0, TCSANOW, &orig_term);
                prev_cursor_row__ = 0;
                exit(0);
            }
            char next = (char)nkey;
            if (next != '.' && next != '_')
            {
                alt_dot_hist_idx = shell_history_cnt__;
                alt_dot_last_len = 0;
            }
            if (next != '[')
                prefix_search_len = -1;
            if (next == 'b' || next == 'B')
            {
                while (cursor > 0 && out_buf[cursor - 1] == ' ')
                    cursor--;
                while (cursor > 0 && out_buf[cursor - 1] != ' ')
                    cursor--;
                shell__redraw_line(out_buf, len, cursor, cwd_buf);
            }
            else if (next == 'f' || next == 'F')
            {
                while (cursor < len && out_buf[cursor] != ' ')
                    cursor++;
                while (cursor < len && out_buf[cursor] == ' ')
                    cursor++;
                shell__redraw_line(out_buf, len, cursor, cwd_buf);
            }
            else if (next == 'd' || next == 'D')
            {
                editor__del_word_right(out_buf, &len, cursor, cwd_buf);
            }
            else if (next == 'u' || next == 'U')
            {
                editor__word_case(out_buf, len, &cursor, 0, cwd_buf);
            }
            else if (next == 'l' || next == 'L')
            {
                editor__word_case(out_buf, len, &cursor, 1, cwd_buf);
            }
            else if (next == 'c' || next == 'C')
            {
                editor__word_case(out_buf, len, &cursor, 2, cwd_buf);
            }
            else if (next == 't' || next == 'T')
            {
                editor__transpose_words(out_buf, len, &cursor, cwd_buf);
            }
            else if (next == '.' || next == '_')
            {
                int lowest = (shell_history_cnt__ > HISTORY_MAX) ? (shell_history_cnt__ - HISTORY_MAX) : 0;
                if (alt_dot_hist_idx > lowest)
                {
                    alt_dot_hist_idx--;
                    char arg[512];
                    if (hist__extract_arg(hist__fetch(alt_dot_hist_idx), -1, arg, (int)sizeof(arg)))
                    {
                        if (alt_dot_last_len > 0 && cursor >= alt_dot_last_len)
                        {
                            int rm_start = cursor - alt_dot_last_len;
                            for (int i = rm_start; i < len - alt_dot_last_len; i++)
                                out_buf[i] = out_buf[i + alt_dot_last_len];
                            len -= alt_dot_last_len;
                            cursor = rm_start;
                        }
                        int alen = (int)strlen(arg);
                        if (len + alen >= max_len)
                            alen = max_len - 1 - len;
                        if (alen > 0)
                        {
                            for (int i = len - 1; i >= cursor; i--)
                                out_buf[i + alen] = out_buf[i];
                            memcpy(out_buf + cursor, arg, (usize)alen);
                            len += alen;
                            cursor += alen;
                            alt_dot_last_len = alen;
                        }
                        else
                        {
                            alt_dot_last_len = 0;
                        }
                        out_buf[len] = '\0';
                        shell__redraw_line(out_buf, len, cursor, cwd_buf);
                    }
                }
            }
            else if (next == '#')
            {
                if (len + 2 < max_len)
                {
                    for (int i = len - 1; i >= 0; i--)
                        out_buf[i + 2] = out_buf[i];
                    out_buf[0] = '#';
                    out_buf[1] = ' ';
                    len += 2;
                    cursor = len;
                    out_buf[len] = '\0';
                    shell__redraw_line(out_buf, len, cursor, cwd_buf);
                }
                putchar('\n');
                fflush(stdout);
                out_buf[len] = '\0';
                if (has_tty)
                    tcsetattr(0, TCSANOW, &orig_term);
                prev_cursor_row__ = 0;
                return;
            }
            else if (next == '\b' || next == 127)
            {
                editor__del_word_left(out_buf, &len, &cursor, cwd_buf);
            }
            else if (next == 'O')
            {
                int skey = editor__read_raw_byte();
                char ss3 = (skey < 0) ? '\0' : (char)skey;
                if (ss3 == 'H')
                {
                    cursor = 0;
                    shell__redraw_line(out_buf, len, cursor, cwd_buf);
                }
                else if (ss3 == 'F')
                {
                    cursor = len;
                    shell__redraw_line(out_buf, len, cursor, cwd_buf);
                }
                else if (ss3 == 'A')
                {
                    editor__hist_step(out_buf, max_len, &len, &cursor, &cur_hist_idx, true, draft_buf, (int)sizeof(draft_buf), &draft_len, cwd_buf);
                }
                else if (ss3 == 'B')
                {
                    editor__hist_step(out_buf, max_len, &len, &cursor, &cur_hist_idx, false, draft_buf, (int)sizeof(draft_buf), &draft_len, cwd_buf);
                }
                else if (ss3 == 'D' && cursor > 0)
                {
                    cursor--;
                    shell__redraw_line(out_buf, len, cursor, cwd_buf);
                }
                else if (ss3 == 'C' && cursor < len)
                {
                    cursor++;
                    shell__redraw_line(out_buf, len, cursor, cwd_buf);
                }
            }
            else if (next == 'P' || next == ']' || next == '_' || next == '^' || next == 'X')
            {
                editor__drain_st_seq();
            }
            else if (next == '(' || next == ')' || next == '*' || next == '+')
            {
                (void)editor__read_raw_byte_timeout(40);
            }
            else if (next == '\\')
            {
            }
            else if (next == '[')
            {
                char params[32];
                int plen = 0;
                char term = 0;
                while (plen < 31)
                {
                    int bkey = editor__read_raw_byte_timeout(50);
                    if (bkey < 0)
                        break;
                    char ch = (char)bkey;
                    if (ch >= 0x40 && ch <= 0x7E)
                    {
                        term = ch;
                        break;
                    }
                    params[plen++] = ch;
                }
                params[plen] = '\0';
                bool is_pg = (term == '~' && (strcmp(params, "5") == 0 || strcmp(params, "6") == 0));
                if (!is_pg)
                    prefix_search_len = -1;
                bool has_mod = strstr(params, ";5") != NULL || strcmp(params, "5") == 0 || strstr(params, ";3") != NULL || strcmp(params, "3") == 0;
                if (term == 'A')
                {
                    editor__hist_step(out_buf, max_len, &len, &cursor, &cur_hist_idx, true, draft_buf, (int)sizeof(draft_buf), &draft_len, cwd_buf);
                }
                else if (term == 'B')
                {
                    editor__hist_step(out_buf, max_len, &len, &cursor, &cur_hist_idx, false, draft_buf, (int)sizeof(draft_buf), &draft_len, cwd_buf);
                }
                else if (term == 'D')
                {
                    if (has_mod)
                    {
                        while (cursor > 0 && out_buf[cursor - 1] == ' ')
                            cursor--;
                        while (cursor > 0 && out_buf[cursor - 1] != ' ')
                            cursor--;
                        shell__redraw_line(out_buf, len, cursor, cwd_buf);
                    }
                    else if (cursor > 0)
                    {
                        cursor--;
                        shell__redraw_line(out_buf, len, cursor, cwd_buf);
                    }
                }
                else if (term == 'C')
                {
                    if (has_mod)
                    {
                        while (cursor < len && out_buf[cursor] != ' ')
                            cursor++;
                        while (cursor < len && out_buf[cursor] == ' ')
                            cursor++;
                        shell__redraw_line(out_buf, len, cursor, cwd_buf);
                    }
                    else if (cursor < len)
                    {
                        cursor++;
                        shell__redraw_line(out_buf, len, cursor, cwd_buf);
                    }
                }
                else if (term == 'H' && cursor > 0)
                {
                    cursor = 0;
                    shell__redraw_line(out_buf, len, cursor, cwd_buf);
                }
                else if (term == 'F' && cursor < len)
                {
                    cursor = len;
                    shell__redraw_line(out_buf, len, cursor, cwd_buf);
                }
                else if (term == '~')
                {
                    if (strcmp(params, "5") == 0 || strcmp(params, "6") == 0)
                    {
                        if (prefix_search_len < 0)
                            prefix_search_len = len;
                        editor__hist_prefix_step(out_buf, max_len, &len, &cursor, &cur_hist_idx, prefix_search_len, params[0] == '5', draft_buf, (int)sizeof(draft_buf), &draft_len, cwd_buf);
                    }
                    else if (strcmp(params, "3") == 0 && cursor < len)
                    {
                        for (int i = cursor; i < len - 1; i++)
                            out_buf[i] = out_buf[i + 1];
                        len--;
                        out_buf[len] = '\0';
                        shell__redraw_line(out_buf, len, cursor, cwd_buf);
                    }
                    else if (strstr(params, "3;5") != NULL)
                    {
                        editor__del_word_right(out_buf, &len, cursor, cwd_buf);
                    }
                    else if (strcmp(params, "1") == 0 || strcmp(params, "7") == 0)
                    {
                        cursor = 0;
                        shell__redraw_line(out_buf, len, cursor, cwd_buf);
                    }
                    else if (strcmp(params, "4") == 0 || strcmp(params, "8") == 0)
                    {
                        cursor = len;
                        shell__redraw_line(out_buf, len, cursor, cwd_buf);
                    }
                    else if (strcmp(params, "200") == 0)
                    {
                        is_pasting = true;
                    }
                    else if (strcmp(params, "201") == 0)
                    {
                        is_pasting = false;
                    }
                }
                else if (term == 'Z')
                {
                    ac__handle(out_buf, &len, &cursor, max_len, true, cwd_buf);
                }
            }
            continue;
        }
        alt_dot_hist_idx = shell_history_cnt__;
        alt_dot_last_len = 0;
        prefix_search_len = -1;
        if (c == '\t')
        {
            if (is_pasting)
            {
                if (len < max_len - 1)
                {
                    if (cursor == len)
                    {
                        out_buf[len++] = ' ';
                        cursor++;
                        out_buf[len] = '\0';
                        write(1, " ", 1);
                    }
                    else
                    {
                        for (int i = len; i > cursor; i--)
                            out_buf[i] = out_buf[i - 1];
                        out_buf[cursor] = ' ';
                        len++;
                        cursor++;
                        out_buf[len] = '\0';
                        shell__redraw_line(out_buf, len, cursor, cwd_buf);
                    }
                }
                continue;
            }
            ac__handle(out_buf, &len, &cursor, max_len, false, cwd_buf);
            continue;
        }
        ac__reset();
        if (c == '\n' || c == '\r')
        {
            int cols = fetch_term_cols();
            int end_pos = fetch_prompt_len(cwd_buf) + len;
            int end_row = (end_pos > 0) ? ((end_pos - 1) / cols) : 0;
            if (end_row > prev_cursor_row__)
            {
                char down[24];
                int dn = snprintf(down, sizeof(down), "\033[%dB", end_row - prev_cursor_row__);
                if (dn > 0)
                    write(1, down, (usize)dn);
            }
            putchar('\n');
            fflush(stdout);
            out_buf[len] = '\0';
            if (has_tty)
                tcsetattr(0, TCSANOW, &orig_term);
            prev_cursor_row__ = 0;
            return;
        }
        else if (c == '\b' || c == 127)
        {
            if (cursor > 0)
            {
                int cols = fetch_term_cols();
                int pos = fetch_prompt_len(cwd_buf) + cursor;
                bool is_fast_bs = cursor == len && (pos % cols) > 1;
                for (int i = cursor; i < len; i++)
                    out_buf[i - 1] = out_buf[i];
                len--;
                cursor--;
                out_buf[len] = '\0';
                if (is_fast_bs)
                {
                    write(1, "\b \b", 3);
                    int new_pos = fetch_prompt_len(cwd_buf) + cursor;
                    prev_cursor_row__ = (new_pos > 0) ? ((new_pos - 1) / cols) : 0;
                }
                else
                {
                    shell__redraw_line(out_buf, len, cursor, cwd_buf);
                }
            }
        }
        else if (c == 3)
        {
            printf("^C\n");
            fflush(stdout);
            out_buf[0] = '\0';
            if (has_tty)
                tcsetattr(0, TCSANOW, &orig_term);
            prev_cursor_row__ = 0;
            return;
        }
        else if (c == 1 && cursor > 0)
        {
            cursor = 0;
            shell__redraw_line(out_buf, len, cursor, cwd_buf);
        }
        else if (c == 5 && cursor < len)
        {
            cursor = len;
            shell__redraw_line(out_buf, len, cursor, cwd_buf);
        }
        else if (c == 4)
        {
            if (len == 0)
            {
                putchar('\n');
                fflush(stdout);
                if (has_tty)
                    tcsetattr(0, TCSANOW, &orig_term);
                prev_cursor_row__ = 0;
                has_shell_exit__ = true;
                shell_exit_code__ = 0;
                out_buf[0] = '\0';
                return;
            }
            if (cursor < len)
            {
                for (int i = cursor; i < len - 1; i++)
                    out_buf[i] = out_buf[i + 1];
                len--;
                out_buf[len] = '\0';
                shell__redraw_line(out_buf, len, cursor, cwd_buf);
            }
        }
        else if (c == 11)
        {
            if (len > cursor)
                editor__save_kill(out_buf + cursor, len - cursor);
            len = cursor;
            out_buf[len] = '\0';
            shell__redraw_line(out_buf, len, cursor, cwd_buf);
        }
        else if (c == 12)
        {
            shell__probe_winsize();
            printf("\033[H\033[2J\033[3J");
            fflush(stdout);
            prev_cursor_row__ = 0;
            shell__redraw_line(out_buf, len, cursor, cwd_buf);
        }
        else if (c == 18 || c == 19)
        {
            if (editor__isearch(out_buf, &len, &cursor, max_len, c == 18, cwd_buf))
            {
                putchar('\n');
                fflush(stdout);
                out_buf[len] = '\0';
                if (has_tty)
                    tcsetattr(0, TCSANOW, &orig_term);
                prev_cursor_row__ = 0;
                return;
            }
        }
        else if (c == 20 && cursor > 0 && len >= 2)
        {
            int idx = (cursor == len) ? (cursor - 1) : cursor;
            if (idx > 0 && idx < len)
            {
                char t = out_buf[idx - 1];
                out_buf[idx - 1] = out_buf[idx];
                out_buf[idx] = t;
                if (cursor < len)
                    cursor++;
                shell__redraw_line(out_buf, len, cursor, cwd_buf);
            }
        }
        else if (c == 21 && cursor > 0)
        {
            editor__save_kill(out_buf, cursor);
            for (int i = 0; i < len - cursor; i++)
                out_buf[i] = out_buf[cursor + i];
            len -= cursor;
            cursor = 0;
            out_buf[len] = '\0';
            shell__redraw_line(out_buf, len, cursor, cwd_buf);
        }
        else if (c == 23 || c == 31)
        {
            editor__del_word_left(out_buf, &len, &cursor, cwd_buf);
        }
        else if (c == 25 && kill_buf__[0] != '\0')
        {
            int klen = (int)strlen(kill_buf__);
            if (len + klen >= max_len)
                klen = max_len - 1 - len;
            if (klen > 0)
            {
                for (int i = len - 1; i >= cursor; i--)
                    out_buf[i + klen] = out_buf[i];
                memcpy(out_buf + cursor, kill_buf__, (usize)klen);
                len += klen;
                cursor += klen;
                out_buf[len] = '\0';
                shell__redraw_line(out_buf, len, cursor, cwd_buf);
            }
        }
        else if (c >= 32 && c <= 126 && len < max_len - 1)
        {
            if (cursor == len)
            {
                int batch_start = len;
                out_buf[len++] = c;
                cursor++;
                while (len < max_len - 1 && raw_ungetc__ < 0)
                {
                    if (probe_pb_head__ < probe_pb_tail__)
                    {
                        u8 nc = (u8)probe_pushback__[probe_pb_head__];
                        if (nc < 32 || nc > 126)
                            break;
                        probe_pb_head__++;
                        out_buf[len++] = (char)nc;
                        cursor++;
                        continue;
                    }
                    struct pollfd bpfd = {0, POLLIN, 0};
                    if (poll(&bpfd, 1, 0) <= 0 || !(bpfd.revents & POLLIN))
                        break;
                    u8 nc = 0;
                    if (read(0, &nc, 1) <= 0)
                        break;
                    if (nc < 32 || nc > 126)
                    {
                        raw_ungetc__ = (int)nc;
                        break;
                    }
                    out_buf[len++] = (char)nc;
                    cursor++;
                }
                out_buf[len] = '\0';
                write(1, out_buf + batch_start, (usize)(len - batch_start));
                int rows = 24;
                int cols = 80;
                fetch_term_winsize(&rows, &cols);
                int end_pos = fetch_prompt_len(cwd_buf) + len;
                int end_row = (end_pos > 0) ? ((end_pos - 1) / cols) : 0;
                prev_cursor_row__ = (end_row >= rows) ? (rows - 1) : end_row;
            }
            else
            {
                for (int i = len; i > cursor; i--)
                    out_buf[i] = out_buf[i - 1];
                out_buf[cursor] = c;
                len++;
                cursor++;
                out_buf[len] = '\0';
                shell__redraw_line(out_buf, len, cursor, cwd_buf);
            }
        }
    }
}

// end