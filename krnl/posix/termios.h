// termios.h
// last updated: 07/12/2026
#pragma once
#include "types.h"
typedef u8 cc_t;
typedef u32 speed_t;
typedef u32 tcflag_t;
#define NCCS 32
struct termios
{
    tcflag_t c_iflag;
    tcflag_t c_oflag;
    tcflag_t c_cflag;
    tcflag_t c_lflag;
    cc_t c_cc[NCCS];
};
struct winsize
{
    u16 ws_row;
    u16 ws_col;
    u16 ws_xpixel;
    u16 ws_ypixel;
};
#define CS8 0000060
#define CREAD 0000200
#define VINTR 0
#define VQUIT 1
#define VERASE 2
#define VKILL 3
#define VEOF 4
#define VTIME 5
#define VMIN 6
#define VSWTC 7
#define VSTART 8
#define VSTOP 9
#define VSUSP 10
#define VEOL 11
#define VREPRINT 12
#define VDISCARD 13
#define VWERASE 14
#define VLNEXT 15
#define VEOL2 16
#define IGNBRK 0000001
#define BRKINT 0000002
#define IGNPAR 0000004
#define PARMRK 0000010
#define INPCK 0000020
#define ISTRIP 0000040
#define INLCR 0000100
#define IGNCR 0000200
#define ICRNL 0000400
#define IXON 0002000
#define IXOFF 0010000
#define OPOST 0000001
#define ONLCR 0000004
#define OCRNL 0000010
#define ONOCR 0000020
#define ONLRET 0000040
#define ISIG 0000001
#define ICANON 0000002
#define ECHO 0000010
#define ECHOE 0000020
#define ECHOK 0000040
#define ECHONL 0000100
#define NOFLSH 0000200
#define TOSTOP 0000400
#define IEXTEN 0100000
#define TCGETS 0x5401
#define TCSETS 0x5402
#define TCSETSW 0x5403
#define TCSETSF 0x5404
#define TCXONC 0x540A
#define TCFLSH 0x540B
#define TIOCSCTTY 0x540E
#define TIOCGPGRP 0x540F
#define TIOCSPGRP 0x5410
#define TIOCGWINSZ 0x5413
#define TIOCSWINSZ 0x5414
#define FIONREAD 0x541B
#define FIONBIO 0x5421
#define TIOCNOTTY 0x5422
#define TIOCGPTN 0x80045430U
#define TIOCSPTLCK 0x40045431U
#define FBIOGET_VSCREENINFO 0x4600U
#define FBIOGET_FSCREENINFO 0x4602U
#define BLKRRPART 0x125FU
#define BLKFLSBUF 0x1261U
#define BLKSSZGET 0x1268U
#define BLKGETSIZE64 0x80081272U
#define LOOP_SET_FD 0x4C00U
#define LOOP_CLR_FD 0x4C01U
#define LOOP_SET_FILE 0x4C10U
#define LOOP_GET_INFO 0x4C11U
struct loop_info_data
{
    u32 minor_;
    u32 is_active_;
    u32 is_ro_;
    u32 pad_;
    u64 size_;
    char backing_[256];
};
struct fb_var_screeninfo
{
    u32 xres_;
    u32 yres_;
    u32 xres_virtual_;
    u32 yres_virtual_;
    u32 xoffset_;
    u32 yoffset_;
    u32 bits_per_pixel_;
    u32 grayscale_;
    u32 reserved_[4];
};
struct fb_fix_screeninfo
{
    char id_[16];
    u64 smem_start_;
    u32 smem_len_;
    u32 type_;
    u32 visual_;
    u32 line_length_;
    u32 reserved_[4];
};
#define TCIFLUSH 0
#define TCOFLUSH 1
#define TCIOFLUSH 2

// end