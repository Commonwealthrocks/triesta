// ioctl.h
// last updated: 17/11/2026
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
struct winsize
{
    unsigned short ws_row;
    unsigned short ws_col;
    unsigned short ws_xpixel;
    unsigned short ws_ypixel;
};
#ifdef __cplusplus
extern "C"
{
#endif
    int ioctl(int fd, unsigned long request, void *arg);
#ifdef __cplusplus
}
#endif

// end