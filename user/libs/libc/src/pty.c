// pty.c
// last updated: 01/12/2026
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <termios.h>
#include <triesta_types.h>
#include <unistd.h>
extern i64 syscall2(i64 num, i64 arg1, i64 arg2);
extern i64 syscall3(i64 num, i64 arg1, i64 arg2, i64 arg3);
int openpty(int *amaster, int *aslave, char *name, const struct termios *termp, const struct winsize *winp)
{
    (void)name;
    int res = (int)syscall2(SYS_OPENPTY, (i64)amaster, (i64)aslave);
    if (res != 0)
        return -1;
    if (termp && amaster && *amaster >= 0)
        tcsetattr(*amaster, TCSANOW, termp);
    if (winp && amaster && *amaster >= 0)
        ioctl(*amaster, TIOCSWINSZ, (void *)winp);
    return 0;
}
int tcgetattr(int fd, struct termios *termios_p)
{
    if (!termios_p)
        return -1;
    return ioctl(fd, TCGETS, termios_p);
}
int tcsetattr(int fd, int optional_actions, const struct termios *termios_p)
{
    if (!termios_p)
        return -1;
    unsigned long req = TCSETS;
    if (optional_actions == TCSADRAIN)
        req = TCSETSW;
    else if (optional_actions == TCSAFLUSH)
        req = TCSETSF;
    return ioctl(fd, req, (void *)termios_p);
}
speed_t cfgetispeed(const struct termios *termios_p)
{
    if (!termios_p)
        return B0;
    speed_t b = (speed_t)(termios_p->c_cflag & CBAUD);
    return b ? b : B38400;
}
speed_t cfgetospeed(const struct termios *termios_p)
{
    if (!termios_p)
        return B0;
    speed_t b = (speed_t)(termios_p->c_cflag & CBAUD);
    return b ? b : B38400;
}
int cfsetispeed(struct termios *termios_p, speed_t speed)
{
    if (!termios_p)
        return -1;
    termios_p->c_cflag = (termios_p->c_cflag & ~CBAUD) | (speed & CBAUD);
    return 0;
}
int cfsetospeed(struct termios *termios_p, speed_t speed)
{
    if (!termios_p)
        return -1;
    termios_p->c_cflag = (termios_p->c_cflag & ~CBAUD) | (speed & CBAUD);
    return 0;
}
void cfmakeraw(struct termios *termios_p)
{
    if (!termios_p)
        return;
    termios_p->c_iflag &= ~(tcflag_t)(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
    termios_p->c_oflag &= ~(tcflag_t)OPOST;
    termios_p->c_lflag &= ~(tcflag_t)(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    termios_p->c_cflag &= ~(tcflag_t)(CSIZE | PARENB);
    termios_p->c_cflag |= CS8;
    termios_p->c_cc[VMIN] = 1;
    termios_p->c_cc[VTIME] = 0;
}
int tcsendbreak(int fd, int duration)
{
    (void)fd;
    (void)duration;
    return 0;
}
int tcdrain(int fd)
{
    (void)fd;
    return 0;
}
int tcflush(int fd, int queue_selector)
{
    return ioctl(fd, TCFLSH, (void *)(u64)queue_selector);
}
int tcflow(int fd, int action)
{
    (void)fd;
    (void)action;
    return 0;
}
int login_tty(int fd)
{
    setsid();
    ioctl(fd, 0x540E, (void *)0);
    dup2(fd, 0);
    dup2(fd, 1);
    dup2(fd, 2);
    if (fd > 2)
        close(fd);
    return 0;
}
int posix_openpt(int flags)
{
    return open("/dev/ptmx", flags);
}
int grantpt(int fd)
{
    unsigned int ptn = 0;
    if (ioctl(fd, TIOCGPTN, &ptn) != 0)
        return -1;
    return 0;
}
int unlockpt(int fd)
{
    int lock = 0;
    return ioctl(fd, TIOCSPTLCK, &lock);
}
char *ptsname(int fd)
{
    static char pts_buf[32];
    unsigned int ptn = 0;
    if (ioctl(fd, TIOCGPTN, &ptn) == 0)
    {
        snprintf(pts_buf, sizeof(pts_buf), "/dev/pts/%u", ptn);
        return pts_buf;
    }
    if (!isatty(fd))
    {
        errno = ENOTTY;
        return 0;
    }
    return ttyname(fd);
}

// end