// tt.h
// last updated: 26/12/2026
#pragma once
#include "types.h"
#define FONT_ATTR_BOLD 0x01U
#define FONT_ATTR_UNDERLINE 0x02U
#define FONT_ATTR_DIM 0x04U
#define FONT_ATTR_EXTEND9 0x08U
int font__init(u8 *ttf_buf);
bool font__load_psf_mem(const u8 *data, usize len, const char *name);
bool font__load_file(const char *name_or_path);
void font__set_scale(int scale);
void font__set_pad_x(int pad_x);
int font__scale(void);
int font__scale_mode(void);
int font__pad_x(void);
int font__pad_x_mode(void);
bool font__is_auto(void);
int font__base_w(void);
int font__base_h(void);
int font__cell_w(void);
int font__cell_h(void);
const char *font__active_name(void);
int font__draw_char(int x, int y, char c, int sz, u32 color);
void font__draw_cell(int x, int y, char c, u32 fg, u32 bg);
void font__draw_cell_cp(int x, int y, u32 cp, u32 fg, u32 bg, u8 attr);
void font__draw_string(int x, int y, const char *str, int sz, u32 color);

// end
