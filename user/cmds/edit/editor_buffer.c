// editor_buffer.c
// last updated: 17/11/2026
#include "editor_internal.h"
static char *str_dup_len(const char *s, int len)
{
    char *p = (char *)malloc((usize)len + 1);
    if (!p)
        return NULL;
    if (len > 0 && s)
        memcpy(p, s, (usize)len);
    p[len] = '\0';
    return p;
}
int ed__cx_to_rx(const editor_row *row, int cx)
{
    int rx = 0;
    for (int j = 0; j < cx && j < row->size_; j++)
    {
        if (row->chars_[j] == '\t')
            rx += (TAB_STOP - 1) - (rx % TAB_STOP);
        rx++;
    }
    return rx;
}
int ed__rx_to_cx(const editor_row *row, int rx)
{
    int cur_rx = 0;
    int cx;
    for (cx = 0; cx < row->size_; cx++)
    {
        if (row->chars_[cx] == '\t')
            cur_rx += (TAB_STOP - 1) - (cur_rx % TAB_STOP);
        cur_rx++;
        if (cur_rx > rx)
            return cx;
    }
    return cx;
}
void ed__update_row(editor_row *row)
{
    if (!row)
        return;
    if (ed__.batch_depth_ > 0)
    {
        row->is_dirty_render_ = true;
        return;
    }
    row->is_dirty_render_ = false;
    int tabs = 0;
    for (int j = 0; j < row->size_; j++)
    {
        if (row->chars_ && row->chars_[j] == '\t')
            tabs++;
    }
    free(row->render_);
    row->render_ = (char *)malloc((usize)row->size_ + (usize)tabs * (TAB_STOP - 1) + 1);
    if (!row->render_)
    {
        row->rsize_ = 0;
        return;
    }
    int idx = 0;
    for (int j = 0; j < row->size_; j++)
    {
        u8 c = (u8)row->chars_[j];
        if (c == '\t')
        {
            row->render_[idx++] = ' ';
            while (idx % TAB_STOP != 0)
                row->render_[idx++] = ' ';
        }
        else if (c < 32 || c == 127)
            row->render_[idx++] = '?';
        else
            row->render_[idx++] = (char)c;
    }
    row->render_[idx] = '\0';
    row->rsize_ = idx;
    ed__update_syntax(row);
}
void ed__begin_batch(void)
{
    ed__.batch_depth_++;
}
void ed__end_batch(void)
{
    if (ed__.batch_depth_ <= 0)
    {
        ed__.batch_depth_ = 0;
        return;
    }
    ed__.batch_depth_--;
    if (ed__.batch_depth_ > 0)
        return;
    for (int r = 0; r < ed__.numrows_; r++)
    {
        if (ed__.rows_[r].is_dirty_render_)
            ed__update_row(&ed__.rows_[r]);
    }
}
static void ensure_rows_cap(int needed)
{
    if (needed <= ed__.rows_cap_ || needed > 1000000)
        return;
    int new_cap = ed__.rows_cap_ ? ed__.rows_cap_ * 2 : 128;
    while (new_cap < needed)
    {
        if (new_cap > 500000)
        {
            new_cap = needed;
            break;
        }
        new_cap *= 2;
    }
    editor_row *nr = (editor_row *)realloc(ed__.rows_, sizeof(editor_row) * (usize)new_cap);
    if (!nr)
        return;
    ed__.rows_ = nr;
    ed__.rows_cap_ = new_cap;
}
void ed__insert_row(int at, const char *s, int len)
{
    if (at < 0 || at > ed__.numrows_ || len < 0 || len > 16 * 1024 * 1024)
        return;
    ensure_rows_cap(ed__.numrows_ + 1);
    if (ed__.numrows_ + 1 > ed__.rows_cap_)
        return;
    if (at < ed__.numrows_)
    {
        memmove(&ed__.rows_[at + 1], &ed__.rows_[at], sizeof(editor_row) * (usize)(ed__.numrows_ - at));
        for (int j = at + 1; j <= ed__.numrows_; j++)
            ed__.rows_[j].idx_++;
    }
    int cap = (len + 16 < 32) ? 32 : (len + 16);
    ed__.rows_[at].idx_ = at;
    ed__.rows_[at].chars_ = (char *)malloc((usize)cap);
    if (ed__.rows_[at].chars_)
    {
        if (len > 0 && s)
            memcpy(ed__.rows_[at].chars_, s, (usize)len);
        ed__.rows_[at].chars_[len] = '\0';
        ed__.rows_[at].size_ = len;
        ed__.rows_[at].cap_ = cap;
    }
    else
    {
        ed__.rows_[at].size_ = 0;
        ed__.rows_[at].cap_ = 0;
    }
    ed__.rows_[at].rsize_ = 0;
    ed__.rows_[at].render_ = NULL;
    ed__.rows_[at].hl_ = NULL;
    ed__.rows_[at].is_mlcomment_ = false;
    ed__.rows_[at].is_dirty_render_ = false;
    ed__.numrows_++;
    ed__update_row(&ed__.rows_[at]);
    ed__.dirty_++;
}
static void mfree_row(editor_row *row)
{
    free(row->render_);
    free(row->chars_);
    free(row->hl_);
}
void ed__del_row(int at)
{
    if (at < 0 || at >= ed__.numrows_)
        return;
    mfree_row(&ed__.rows_[at]);
    if (at + 1 < ed__.numrows_)
    {
        memmove(&ed__.rows_[at], &ed__.rows_[at + 1], sizeof(editor_row) * (usize)(ed__.numrows_ - at - 1));
        for (int j = at; j < ed__.numrows_ - 1; j++)
            ed__.rows_[j].idx_--;
    }
    ed__.numrows_--;
    ed__.dirty_++;
}
static void row_ensure_cap(editor_row *row, int needed)
{
    if (needed < 0 || needed > 16 * 1024 * 1024 || needed + 1 <= row->cap_)
        return;
    int new_cap = row->cap_ ? row->cap_ : 32;
    while (new_cap < needed + 1)
    {
        if (new_cap > 8 * 1024 * 1024)
        {
            new_cap = needed + 1;
            break;
        }
        new_cap *= 2;
    }
    char *nc = (char *)realloc(row->chars_, (usize)new_cap);
    if (!nc)
        return;
    row->chars_ = nc;
    row->cap_ = new_cap;
}
static void row_insert_char(editor_row *row, int at, int c)
{
    if (at < 0 || at > row->size_)
        at = row->size_;
    row_ensure_cap(row, row->size_ + 1);
    if (row->size_ + 2 > row->cap_)
        return;
    memmove(&row->chars_[at + 1], &row->chars_[at], (usize)(row->size_ - at + 1));
    row->size_++;
    row->chars_[at] = (char)c;
    ed__update_row(row);
    ed__.dirty_++;
}
static void row_append_str(editor_row *row, const char *s, int len)
{
    if (len <= 0)
        return;
    row_ensure_cap(row, row->size_ + len);
    if (row->size_ + len + 1 > row->cap_)
        return;
    memcpy(&row->chars_[row->size_], s, (usize)len);
    row->size_ += len;
    row->chars_[row->size_] = '\0';
    ed__update_row(row);
    ed__.dirty_++;
}
void ed__row_del_char(editor_row *row, int at)
{
    if (at < 0 || at >= row->size_)
        return;
    memmove(&row->chars_[at], &row->chars_[at + 1], (usize)(row->size_ - at));
    row->size_--;
    ed__update_row(row);
    ed__.dirty_++;
}
void ed__insert_char(int c)
{
    if (c != '\t' && (c < 32 || c > 126))
        return;
    if (ed__.cy_ == ed__.numrows_)
        ed__insert_row(ed__.numrows_, "", 0);
    row_insert_char(&ed__.rows_[ed__.cy_], ed__.cx_, c);
    ed__.cx_++;
}
void ed__insert_newline(void)
{
    if (ed__.numrows_ == 0)
        ed__insert_row(0, "", 0);
    if (ed__.cx_ == 0)
        ed__insert_row(ed__.cy_, "", 0);
    else
    {
        editor_row *row = &ed__.rows_[ed__.cy_];
        int tail_len = row->size_ - ed__.cx_;
        char *tail_copy = str_dup_len(&row->chars_[ed__.cx_], tail_len);
        ed__insert_row(ed__.cy_ + 1, tail_copy ? tail_copy : "", tail_copy ? tail_len : 0);
        free(tail_copy);
        row = &ed__.rows_[ed__.cy_];
        row->size_ = ed__.cx_;
        row->chars_[row->size_] = '\0';
        ed__update_row(row);
    }
    ed__.cy_++;
    ed__.cx_ = 0;
}
void ed__del_char(void)
{
    if (ed__.numrows_ == 0 || ed__.cy_ == ed__.numrows_)
        return;
    if (ed__.cx_ == 0 && ed__.cy_ == 0)
        return;
    editor_row *row = &ed__.rows_[ed__.cy_];
    if (ed__.cx_ > 0)
    {
        ed__row_del_char(row, ed__.cx_ - 1);
        ed__.cx_--;
    }
    else
    {
        ed__.cx_ = ed__.rows_[ed__.cy_ - 1].size_;
        row_append_str(&ed__.rows_[ed__.cy_ - 1], row->chars_, row->size_);
        ed__del_row(ed__.cy_);
        ed__.cy_--;
    }
}
void ed__cut_line(void)
{
    if (ed__.numrows_ == 0 || ed__.cy_ >= ed__.numrows_)
        return;
    free(ed__.cut_buf_);
    ed__.cut_len_ = ed__.rows_[ed__.cy_].size_;
    ed__.cut_buf_ = str_dup_len(ed__.rows_[ed__.cy_].chars_, ed__.cut_len_);
    if (ed__.numrows_ == 1)
    {
        ed__.rows_[0].size_ = 0;
        ed__.rows_[0].chars_[0] = '\0';
        ed__update_row(&ed__.rows_[0]);
        ed__.cx_ = 0;
        ed__.dirty_++;
    }
    else
    {
        ed__del_row(ed__.cy_);
        if (ed__.cy_ >= ed__.numrows_)
            ed__.cy_ = ed__.numrows_ - 1;
        if (ed__.cx_ > ed__.rows_[ed__.cy_].size_)
            ed__.cx_ = ed__.rows_[ed__.cy_].size_;
    }
    ed__set_status("Cut line (%d chars)", ed__.cut_len_);
}
void ed__paste_line(void)
{
    if (!ed__.cut_buf_)
    {
        ed__set_status("Clipboard is empty");
        return;
    }
    ed__insert_row(ed__.cy_, ed__.cut_buf_, ed__.cut_len_);
    ed__.cy_++;
    if (ed__.cy_ >= ed__.numrows_)
        ed__.cy_ = ed__.numrows_ - 1;
    ed__.cx_ = 0;
    ed__set_status("Pasted line");
}
void ed__open(const char *filename)
{
    strncpy(ed__.filename_, filename, sizeof(ed__.filename_) - 1);
    ed__.filename_[sizeof(ed__.filename_) - 1] = '\0';
    ed__detect_syntax();
    int fd = open(filename, O_RDONLY);
    if (fd < 0)
    {
        ed__insert_row(0, "", 0);
        ed__.dirty_ = 0;
        ed__set_status("New file: %s", filename);
        return;
    }
    char chunk[8192];
    char *line_buf = NULL;
    int line_len = 0;
    int line_cap = 0;
    int n;
    while ((n = read(fd, chunk, sizeof(chunk))) > 0)
    {
        for (int i = 0; i < n; i++)
        {
            u8 c = (u8)chunk[i];
            if (c == '\r')
                continue;
            if (c == '\n')
            {
                ed__insert_row(ed__.numrows_, line_buf ? line_buf : "", line_len);
                line_len = 0;
            }
            else
            {
                if (c == '\0')
                    c = ' ';
                if (line_len + 2 > line_cap)
                {
                    line_cap = line_cap ? line_cap * 2 : 256;
                    char *nb = (char *)realloc(line_buf, (usize)line_cap);
                    if (!nb)
                        break;
                    line_buf = nb;
                }
                line_buf[line_len++] = (char)c;
            }
        }
    }
    if (line_len > 0 || ed__.numrows_ == 0)
        ed__insert_row(ed__.numrows_, line_buf ? line_buf : "", line_len);
    free(line_buf);
    close(fd);
    ed__.dirty_ = 0;
    ed__set_status("Opened %s (%d lines)", ed__.filename_, ed__.numrows_);
}
static char *rows_to_str(int *out_len)
{
    int totlen = 0;
    for (int j = 0; j < ed__.numrows_; j++)
        totlen += ed__.rows_[j].size_ + 1;
    *out_len = totlen;
    char *buf = (char *)malloc((usize)totlen + 1);
    if (!buf)
        return NULL;
    char *p = buf;
    for (int j = 0; j < ed__.numrows_; j++)
    {
        if (ed__.rows_[j].size_ > 0)
        {
            memcpy(p, ed__.rows_[j].chars_, (usize)ed__.rows_[j].size_);
            p += ed__.rows_[j].size_;
        }
        *p++ = '\n';
    }
    *p = '\0';
    return buf;
}
void ed__save(void)
{
    if (ed__.filename_[0] == '\0')
    {
        char *name = ed__prompt("Save as: ", NULL);
        if (!name)
        {
            ed__set_status("Save cancelled");
            return;
        }
        strncpy(ed__.filename_, name, sizeof(ed__.filename_) - 1);
        ed__.filename_[sizeof(ed__.filename_) - 1] = '\0';
        free(name);
        ed__detect_syntax();
        for (int i = 0; i < ed__.numrows_; i++)
            ed__update_syntax(&ed__.rows_[i]);
    }
    int len = 0;
    char *buf = rows_to_str(&len);
    if (!buf)
    {
        ed__set_status("Save error: out of memory");
        return;
    }
    int fd = open(ed__.filename_, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
    {
        free(buf);
        ed__set_status("Error: cannot write '%s'", ed__.filename_);
        return;
    }
    int written = 0;
    while (written < len)
    {
        int w = write(fd, buf + written, len - written);
        if (w <= 0)
            break;
        written += w;
    }
    close(fd);
    free(buf);
    if (written == len)
    {
        ed__.dirty_ = 0;
        ed__set_status("Saved %d lines (%d bytes) to %s", ed__.numrows_, len, ed__.filename_);
    }
    else
        ed__set_status("Error: partial write (%d/%d bytes)", written, len);
}

// end