// line_editor.c
// last updated: 19/11/2026
#include "shell.h"
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
static int prev_cursor_row__ = 0;
static char probe_pushback__[512];
static int probe_pb_head__ = 0;
static int probe_pb_tail__ = 0;
void shell__restore_termios(void)
{
    if (isatty(1))
        write(1, "\033[?2004l", 8);
    if (!isatty(0))
        return;
    struct termios t;
    if (tcgetattr(0, &t) != 0)
        return;
    t.c_iflag = ICRNL | IXON;
    t.c_oflag = OPOST | ONLCR;
    t.c_cflag = CS8 | CREAD;
    t.c_lflag = ICANON | ECHO | ECHOE | ECHOK | ISIG | IEXTEN;
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    tcsetattr(0, TCSANOW, &t);
}
static void fetch_term_winsize(int *out_rows, int *out_cols)
{
    struct winsize ws = {0, 0, 0, 0};
    if ((ioctl(1, TIOCGWINSZ, &ws) == 0 ||
         ioctl(0, TIOCGWINSZ, &ws) == 0) &&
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
    struct termios orig_term;
    if (tcgetattr(0, &orig_term) != 0)
        return;
    struct termios raw = orig_term;
    raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ECHOE | ECHOK | ISIG);
    raw.c_iflag &= ~(tcflag_t)(ICRNL);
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
        int wait_ms = (rlen == 0) ? 120 : (has_cpr_end ? 20 : 35);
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
        struct winsize ws = {0, 0, 0, 0};
        ws.ws_row = (u16)best_rows;
        ws.ws_col = (u16)best_cols;
        ws.ws_xpixel = (u16)(best_cols * 9);
        ws.ws_ypixel = (u16)(best_rows * 16);
        ioctl(0, TIOCSWINSZ, &ws);
        ioctl(1, TIOCSWINSZ, &ws);
    }
    for (int k = 0;
         k < rlen && probe_pb_tail__ < (int)sizeof(probe_pushback__); k++)
    {
        if (!is_cpr_byte[k])
            probe_pushback__[probe_pb_tail__++] = resp[k];
    }
}
static int editor__read_raw_byte(void)
{
    if (probe_pb_head__ < probe_pb_tail__)
        return (u8)probe_pushback__[probe_pb_head__++];
    probe_pb_head__ = 0;
    probe_pb_tail__ = 0;
    u8 ch = 0;
    int r = read(0, &ch, 1);
    if (r <= 0)
        return -1;
    return (int)ch;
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
        n += snprintf(out + n, out_cap - (usize)n, "\033[%dA", up);
    }
    n += snprintf(out + n, out_cap - (usize)n, "\r\033[J\033[32m%s>\033[0m ", cwd);
    int avail = (int)out_cap - n - 48;
    int draw_len = len < avail ? len : avail;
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
            n += snprintf(out + n, out_cap - (usize)n, "\033[%dA", end_row - cur_row);
        if (cur_col == 0)
            out[n++] = '\r';
        else
            n += snprintf(out + n, out_cap - (usize)n, "\033[%dG", cur_col + 1);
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
static void editor__hist_step(char *buf, int max_len, int *out_len, int *out_cursor, int *out_hist_idx, bool is_up, const char *cwd_buf)
{
    if (is_up)
    {
        if (*out_hist_idx <= 0 ||
            (shell_history_cnt__ - *out_hist_idx >= HISTORY_MAX))
            return;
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
        buf[0] = '\0';
        *out_len = 0;
        *out_cursor = 0;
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
    for (int i = cursor; i < *out_len - del_cnt; i++)
        buf[i] = buf[i + del_cnt];
    *out_len -= del_cnt;
    buf[*out_len] = '\0';
    shell__redraw_line(buf, *out_len, cursor, cwd_buf);
}
void shell__readline(char *out_buf, int max_len, const char *cwd_buf)
{
    int len = 0;
    int cursor = 0;
    int cur_hist_idx = shell_history_cnt__;
    bool is_pasting = false;
    prev_cursor_row__ = 0;
    ac__reset();
    struct termios orig_term;
    bool has_tty = isatty(0) && tcgetattr(0, &orig_term) == 0;
    if (has_tty)
    {
        struct termios raw = orig_term;
        raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ECHOE | ECHOK | ISIG);
        raw.c_iflag &= ~(tcflag_t)(ICRNL);
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        tcsetattr(0, TCSANOW, &raw);
    }
    for (;;)
    {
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
                    editor__hist_step(out_buf, max_len, &len, &cursor, &cur_hist_idx, true, cwd_buf);
                }
                else if (ss3 == 'B')
                {
                    editor__hist_step(out_buf, max_len, &len, &cursor, &cur_hist_idx, false, cwd_buf);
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
            else if (next == '[')
            {
                char params[32];
                int plen = 0;
                char term = 0;
                while (plen < 31)
                {
                    int bkey = editor__read_raw_byte();
                    if (bkey < 0)
                        break;
                    char ch = (char)bkey;
                    if ((ch >= 'A' && ch <= 'Z') ||
                        (ch >= 'a' && ch <= 'z') || ch == '~')
                    {
                        term = ch;
                        break;
                    }
                    params[plen++] = ch;
                }
                params[plen] = '\0';
                bool has_mod = strstr(params, ";5") != NULL || strcmp(params, "5") == 0 || strstr(params, ";3") != NULL || strcmp(params, "3") == 0;
                if (term == 'A')
                {
                    editor__hist_step(out_buf, max_len, &len, &cursor, &cur_hist_idx, true, cwd_buf);
                }
                else if (term == 'B')
                {
                    editor__hist_step(out_buf, max_len, &len, &cursor, &cur_hist_idx, false, cwd_buf);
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
                    if (strcmp(params, "3") == 0 && cursor < len)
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
            if (len > 0)
                hist__add(out_buf);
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
                exit(0);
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
        else if (c == 21 && cursor > 0)
        {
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
        else if (c >= 32 && c <= 126 && len < max_len - 1)
        {
            if (cursor == len)
            {
                out_buf[len++] = c;
                cursor++;
                out_buf[len] = '\0';
                write(1, &c, 1);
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