// tt.h
// last updated: 07/12/2026
#pragma once
#include "types.h"
int font__init(u8 *ttf_buf);
int font__draw_char(int x, int y, char c, int sz, u32 color);
void font__draw_cell(int x, int y, char c, u32 fg, u32 bg);
void font__draw_string(int x, int y, const char *str, int sz, u32 color);

// end