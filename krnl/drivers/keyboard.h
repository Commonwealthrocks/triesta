// keyboard.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
void kbd__init(void);
void kbd__irq(void);
char kbd__fetch_char(void);
char kbd__fetch_char_block(void);
bool has_kbd_char(void);
void console__poll_serial(void);
void kbd__inject(const char *str);
bool is_serial_console(void);

// end