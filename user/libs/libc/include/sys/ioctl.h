// ioctl.h
// last updated: 01/12/2026
#pragma once
#define TIOCGWINSZ 0x5413
#define TIOCSWINSZ 0x5414
#define TCGETS 0x5401
#define TCSETS 0x5402
#define TIOCSCTTY 0x540E
#define TIOCGPGRP 0x540F
#define TIOCSPGRP 0x5410
#define FIONREAD 0x541B
#define FIONBIO 0x5421
#define TIOCNOTTY 0x5422
#define TIOCGPTN 0x80045430U
#define TIOCSPTLCK 0x40045431U
#define FBIOGET_VSCREENINFO 0x4600U
#define FBIOGET_FSCREENINFO 0x4602U
struct winsize
{
    unsigned short ws_row;
    unsigned short ws_col;
    unsigned short ws_xpixel;
    unsigned short ws_ypixel;
};
struct fb_var_screeninfo
{
    unsigned int xres;
    unsigned int yres;
    unsigned int xres_virtual;
    unsigned int yres_virtual;
    unsigned int xoffset;
    unsigned int yoffset;
    unsigned int bits_per_pixel;
    unsigned int grayscale;
    unsigned int reserved[4];
};
struct fb_fix_screeninfo
{
    char id[16];
    unsigned long smem_start;
    unsigned int smem_len;
    unsigned int type;
    unsigned int visual;
    unsigned int line_length;
    unsigned int reserved[4];
};
#ifdef __cplusplus
extern "C"
{
#endif
    int ioctl(int fd, unsigned long request, ...);
#ifdef __cplusplus
}
#endif

// end