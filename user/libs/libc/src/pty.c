// pty.c
// last updated: 26/12/2026
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <triesta_types.h>
#include <unistd.h>
int tcgetattr(int fd, struct termios *termios_p)
{
    if (!termios_p)
    {
        errno = EINVAL;
        return -1;
    }
    return ioctl(fd, TCGETS, termios_p);
}
int tcsetattr(int fd, int optional_actions, const struct termios *termios_p)
{
    if (!termios_p)
    {
        errno = EINVAL;
        return -1;
    }
    unsigned long req = TCSETS;
    if (optional_actions == TCSANOW)
        req = TCSETS;
    else if (optional_actions == TCSADRAIN)
        req = TCSETSW;
    else if (optional_actions == TCSAFLUSH)
        req = TCSETSF;
    else
    {
        errno = EINVAL;
        return -1;
    }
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
    {
        errno = EINVAL;
        return -1;
    }
    termios_p->c_cflag = (termios_p->c_cflag & ~CBAUD) | (speed & CBAUD);
    return 0;
}
int cfsetospeed(struct termios *termios_p, speed_t speed)
{
    if (!termios_p)
    {
        errno = EINVAL;
        return -1;
    }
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
    return ioctl(fd, 0x540A, (void *)(u64)action);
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
int ptsname_r(int fd, char *buf, size_t buflen)
{
    if (!buf)
    {
        errno = EINVAL;
        return EINVAL;
    }
    unsigned int ptn = 0;
    if (ioctl(fd, TIOCGPTN, &ptn) == 0)
    {
        int w = snprintf(buf, buflen, "/dev/pts/%u", ptn);
        if (w < 0 || (size_t)w >= buflen)
        {
            errno = ERANGE;
            return ERANGE;
        }
        return 0;
    }
    if (!isatty(fd))
    {
        errno = ENOTTY;
        return ENOTTY;
    }
    return ttyname_r(fd, buf, buflen);
}
char *ptsname(int fd)
{
    static char pts_buf[32];
    if (ptsname_r(fd, pts_buf, sizeof(pts_buf)) != 0)
        return 0;
    return pts_buf;
}
int openpty(int *amaster, int *aslave, char *name, const struct termios *termp, const struct winsize *winp)
{
    if (!amaster || !aslave)
    {
        errno = EINVAL;
        return -1;
    }
    int master = posix_openpt(O_RDWR | O_NOCTTY);
    if (master < 0)
        return -1;
    int slave = -1;
    const char *sname = 0;
    if (grantpt(master) != 0 || unlockpt(master) != 0)
        goto fail;
    sname = ptsname(master);
    if (!sname)
        goto fail;
    slave = open(sname, O_RDWR | O_NOCTTY);
    if (slave < 0)
        goto fail;
    if (name)
        strcpy(name, sname);
    if (termp)
        tcsetattr(slave, TCSANOW, termp);
    if (winp)
        ioctl(slave, TIOCSWINSZ, (void *)winp);
    *amaster = master;
    *aslave = slave;
    return 0;
fail:
    {
        int saved = errno;
        close(master);
        errno = saved;
        return -1;
    }
}
pid_t forkpty(int *amaster, char *name, const struct termios *termp, const struct winsize *winp)
{
    int master = -1;
    int slave = -1;
    if (openpty(&master, &slave, name, termp, winp) != 0)
        return -1;
    pid_t pid = fork();
    if (pid < 0)
    {
        int saved = errno;
        close(master);
        close(slave);
        errno = saved;
        return -1;
    }
    if (pid == 0)
    {
        close(master);
        if (login_tty(slave) != 0)
            _exit(1);
        return 0;
    }
    close(slave);
    if (amaster)
        *amaster = master;
    else
        close(master);
    return pid;
}
char *ctermid(char *s)
{
    static char ctermid_buf__[L_ctermid];
    char *dst = s ? s : ctermid_buf__;
    memcpy(dst, "/dev/tty", 9);
    return dst;
}

// end