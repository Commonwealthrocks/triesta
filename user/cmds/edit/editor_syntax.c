// editor_syntax.c
// last updated: 17/11/2026
#include "editor_internal.h"
static const char *c_keywords__[] = {
    "if", "else", "while", "for", "do", "switch", "case", "default",
    "break", "continue", "return", "goto", "sizeof", "typedef",
    "struct", "union", "enum", "extern", "static", "inline",
    "const", "volatile", "NULL", "TRUE", "FALSE", "true", "false", NULL
};
static const char *c_types__[] = {
    "void", "char", "short", "int", "long", "float", "double",
    "signed", "unsigned", "bool", "u8", "u16", "u32", "u64",
    "i8", "i16", "i32", "i64", "usize", "isize", "size_t", "ssize_t",
    "uint8_t", "uint16_t", "uint32_t", "uint64_t", "int8_t", "int16_t",
    "int32_t", "int64_t", "uintptr_t", "FILE", "WINDOW", "chtype", NULL
};
static const char *sh_keywords__[] = {
    "if", "then", "else", "elif", "fi", "for", "in", "do", "done",
    "while", "case", "esac", "echo", "export", "exit", "return", "cd", NULL
};
static const char *fetch_path_ext(const char *path)
{
    if (!path)
        return NULL;
    const char *dot = NULL;
    for (const char *p = path; *p; p++)
    {
        if (*p == '/' || *p == '\\') { dot = NULL; } else if (*p == '.') { dot = p; } } return dot; } static int grp_keyword_len(const char *text, int avail, const char *const *words) { for (int k = 0; words[k]; k++) { int klen = (int)strlen(words[k]); if (klen <= avail && strncmp(text, words[k], (usize)klen) == 0 && is_ed_sep((u8)text[klen])) { return klen; } } return 0; } void ed__detect_syntax(void) { const char *ext = fetch_path_ext(ed__.filename_); ed__.syntax_mode_ = _syntax_none; if (!ext) { return; } if (strcmp(ext, ".c") == 0 || strcmp(ext, ".h") == 0 || strcmp(ext, ".cpp") == 0 || strcmp(ext, ".hpp") == 0) { ed__.syntax_mode_ = _syntax_c; } else if (strcmp(ext, ".sh") == 0 || strcmp(ext, ".ini") == 0 || strcmp(ext, ".conf") == 0 || strcmp(ext, ".bat") == 0 || strcmp(ext, ".cfg") == 0) { ed__.syntax_mode_ = _syntax_conf; } } const char *ed__syntax_label(void) { if (ed__.syntax_mode_ == _syntax_c) { return "C/C++"; } if (ed__.syntax_mode_ == _syntax_conf) { return "Config/Script"; } return "Plain Text"; } static void update_syntax_conf(editor_row *row) { int i = 0; while (i < row->rsize_ && is_ed_space((u8)row->render_[i])) { i++; } if (i < row->rsize_ && (row->render_[i] == '#' || row->render_[i] == ';')) { memset(row->hl_ + i, _hl_comment, (usize)(row->rsize_ - i)); return; } if (i < row->rsize_ && row->render_[i] == '[') { int end = i + 1; while (end < row->rsize_ && row->render_[end] != ']') { end++; } if (end < row->rsize_) { memset(row->hl_ + i, _hl_preproc, (usize)(end - i + 1)); } } int in_str = 0; bool prev_sep = true; for (int j = 0; j < row->rsize_; j++) { u8 c = (u8)row->render_[j]; if (in_str) { row->hl_[j] = _hl_string; if (c == '\\' && j + 1 < row->rsize_) { row->hl_[++j] = _hl_string; continue; } if (c == in_str) { in_str = 0; } prev_sep = true; continue; } if (c == '"' || c == '\'') { in_str = c; row->hl_[j] = _hl_string; continue; } if (c == '#') { memset(row->hl_ + j, _hl_comment, (usize)(row->rsize_ - j)); break; } if (prev_sep) { int klen = grp_keyword_len(&row->render_[j], row->rsize_ - j, sh_keywords__); if (klen > 0) { memset(row->hl_ + j, _hl_keyword, (usize)klen); j += klen - 1; prev_sep = false; continue; } } prev_sep = is_ed_sep(c); } } void ed__update_syntax(editor_row *row) { free(row->hl_); row->hl_ = (u8 *)malloc((usize)row->rsize_ + 1); if (!row->hl_) { return; } memset(row->hl_, _hl_normal, (usize)row->rsize_); if (ed__.syntax_mode_ == _syntax_none || row->rsize_ == 0) { return; } if (ed__.syntax_mode_ == _syntax_conf) { update_syntax_conf(row); return; } bool prev_sep = true; int in_string = 0; bool in_comment = row->idx_ > 0 && ed__.rows_[row->idx_ - 1].is_mlcomment_; if (!in_comment) { int p = 0; while (p < row->rsize_ && is_ed_space((u8)row->render_[p])) { p++; } if (p < row->rsize_ && row->render_[p] == '#') { memset(row->hl_ + p, _hl_preproc, (usize)(row->rsize_ - p)); row->is_mlcomment_ = false; return; } } int i = 0; while (i < row->rsize_) { u8 c = (u8)row->render_[i]; u8 prev_hl = (i > 0) ? row->hl_[i - 1] : _hl_normal; if (!in_string && !in_comment && c == '/' && i + 1 < row->rsize_ && row->render_[i + 1] == '/') { memset(row->hl_ + i, _hl_comment, (usize)(row->rsize_ - i)); break; } if (in_comment) { row->hl_[i] = _hl_mlcomment; if (c == '*' && i + 1 < row->rsize_ && row->render_[i + 1] == '/') { row->hl_[i + 1] = _hl_mlcomment; i += 2; in_comment = false; prev_sep = true; continue; } i++; continue; } if (!in_string && c == '/' && i + 1 < row->rsize_ && row->render_[i + 1] == '*') { row->hl_[i] = _hl_mlcomment; row->hl_[i + 1] = _hl_mlcomment; i += 2; in_comment = true; continue; } if (in_string) { row->hl_[i] = _hl_string; if (c == '\\' && i + 1 < row->rsize_) { row->hl_[i + 1] = _hl_string; i += 2; continue; } if (c == in_string) { in_string = 0; } i++; prev_sep = true; continue; } if (c == '"' || c == '\'')
        {
            in_string = c;
            row->hl_[i] = _hl_string;
            i++;
            continue;
        }
        if ((is_ed_digit(c) && (prev_sep || prev_hl == _hl_number)) || ((c == '.' || c == 'x' || c == 'X' || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) && prev_hl == _hl_number))
        {
            row->hl_[i] = _hl_number;
            i++;
            prev_sep = false;
            continue;
        }
        if (prev_sep)
        {
            int klen = grp_keyword_len(&row->render_[i], row->rsize_ - i, c_keywords__);
            if (klen > 0)
            {
                memset(row->hl_ + i, _hl_keyword, (usize)klen);
                i += klen;
                prev_sep = false;
                continue;
            }
            klen = grp_keyword_len(&row->render_[i], row->rsize_ - i, c_types__);
            if (klen > 0)
            {
                memset(row->hl_ + i, _hl_type, (usize)klen);
                i += klen;
                prev_sep = false;
                continue;
            }
        }
        prev_sep = is_ed_sep(c);
        i++;
    }
    bool changed = row->is_mlcomment_ != in_comment;
    row->is_mlcomment_ = in_comment;
    if (changed && row->idx_ + 1 < ed__.numrows_ && row->idx_ < 2000)
        ed__update_syntax(&ed__.rows_[row->idx_ + 1]);
}
chtype ed__hl_to_attr(u8 hl)
{
    switch (hl)
    {
        case _hl_comment:
        case _hl_mlcomment:
            return COLOR_PAIR(_pair_comment) | A_DIM;
        case _hl_keyword:
            return COLOR_PAIR(_pair_keyword) | A_BOLD;
        case _hl_type:
            return COLOR_PAIR(_pair_type) | A_BOLD;
        case _hl_string:
            return COLOR_PAIR(_pair_string);
        case _hl_number:
            return COLOR_PAIR(_pair_lit_number);
        case _hl_preproc:
            return COLOR_PAIR(_pair_preproc);
        case _hl_match:
            return COLOR_PAIR(_pair_match) | A_REVERSE | A_BOLD;
        default:
            return COLOR_PAIR(_pair_default);
    }
}

// end