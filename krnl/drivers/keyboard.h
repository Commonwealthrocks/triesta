// keyboard.h
// last updated: 15/12/2026
#pragma once
#include "types.h"
struct kbd_info
{
    bool serial_active_;
    bool shift_;
    bool ctrl_;
    bool alt_;
    bool caps_;
    u32 buf_used_;
    u32 buf_cap_;
};
void kbd__init(void);
void kbd__irq(void);
void kbd__handle_hid_boot(const u8 report[8]);
void kbd__hid_emit_key(u8 code, u8 mod, bool is_caps, bool is_numlock);
char kbd__fetch_char(void);
char kbd__fetch_char_block(void);
int kbd__fetch_char_block_ex(char *out_c);
void kbd__flush_rx(void);
int kbd__avail_bytes(void);
bool has_kbd_char(void);
void console__poll_serial(void);
void kbd__inject(const char *str);
bool is_serial_console(void);
bool is_kbd_console(void);
void kbd__fetch_info(struct kbd_info *out);

// end