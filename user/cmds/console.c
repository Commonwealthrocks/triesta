// console.c
// last updated: 25/12/2026
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#define TIOCGCONSOLE 0x5480UL
#define TIOCSCONSOLE 0x5481UL
struct console_ctl_req
{
    char key_[32];
    char val_[96];
};
static void print_usage(void)
{
    static const char *const usage[] = {"console [options]"};
    static const struct cmd_opt_doc opts[] = {
        {"--font <name|path>", "select vga, mdos, or PSF1/PSF2 font in /System/Fonts/"},
        {"--scale <auto|1|2|3>", "set integer HiDPI font scaling"},
        {"--pad-x <0..2>", "set extra horizontal cell padding in base pixels"},
        {"--theme <name>", "select palette: default, linux, solarized, amber, green"},
        {"--cursor <style>", "select cursor style: underline, block, bar"},
        {"--padding <0..32>", "set outer framebuffer margin in pixels"},
        {"--scrollback <128..2048>", "set scrollback lines per VT"},
        {"--vt <1..4>", "switch active virtual console"},
        {"--reload [path]", "reload configuration from console.ini"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"console", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static int open_console_fd(void)
{
    int fd = open("/dev/tty", O_RDWR);
    if (fd >= 0)
        return fd;
    return open("/dev/console", O_RDWR);
}
static int apply_opt(int fd, const char *key, const char *val)
{
    struct console_ctl_req req;
    memset(&req, 0, sizeof(req));
    snprintf(req.key_, sizeof(req.key_), "%s", key);
    snprintf(req.val_, sizeof(req.val_), "%s", val ? val : "");
    if (ioctl(fd, TIOCSCONSOLE, &req) < 0)
    {
        cmd__err_errno_line("console", errno, "cannot set %s='%s'", key, req.val_);
        return 1;
    }
    return 0;
}
static int show_info(void)
{
    FILE *f = fopen("/proc/console", "r");
    if (!f)
        f = fopen("/System/Process/console", "r");
    if (f)
    {
        char buf[512];
        usize n = fread(buf, 1, sizeof(buf) - 1, f);
        buf[n] = '\0';
        fclose(f);
        fputs(buf, stdout);
        return 0;
    }
    int fd = open_console_fd();
    if (fd < 0)
    {
        cmd__err_errno_line("console", errno, "cannot open console");
        return 1;
    }
    char info[512];
    memset(info, 0, sizeof(info));
    int rc = ioctl(fd, TIOCGCONSOLE, info);
    close(fd);
    if (rc < 0)
    {
        cmd__err_errno_line("console", errno, "TIOCGCONSOLE");
        return 1;
    }
    fputs(info, stdout);
    return 0;
}
int main(int argc, char **argv)
{
    if (argc <= 1)
        return show_info();
    for (int i = 1; i < argc; i++)
    {
        if (is_help_flag(argv[i]))
        {
            print_usage();
            return 0;
        }
    }
    int fd = open_console_fd();
    if (fd < 0)
    {
        cmd__err_errno_line("console", errno, "cannot open console");
        return 1;
    }
    int rc = 0;
    for (int i = 1; i < argc; i++)
    {
        const char *arg = argv[i];
        const char *key = NULL;
        const char *val = NULL;
        if (strcmp(arg, "--reload") == 0)
        {
            key = "reload";
            if (i + 1 < argc && argv[i + 1][0] != '-')
                val = argv[++i];
            else
                val = "/System/Configuration/console.ini";
        }
        else if (strcmp(arg, "--font") == 0 && i + 1 < argc)
        {
            key = "font";
            val = argv[++i];
        }
        else if (strncmp(arg, "--font=", 7) == 0)
        {
            key = "font";
            val = arg + 7;
        }
        else if (strcmp(arg, "--scale") == 0 && i + 1 < argc)
        {
            key = "scale";
            val = argv[++i];
        }
        else if (strncmp(arg, "--scale=", 8) == 0)
        {
            key = "scale";
            val = arg + 8;
        }
        else if (strcmp(arg, "--pad-x") == 0 && i + 1 < argc)
        {
            key = "pad_x";
            val = argv[++i];
        }
        else if (strncmp(arg, "--pad-x=", 8) == 0)
        {
            key = "pad_x";
            val = arg + 8;
        }
        else if (strcmp(arg, "--theme") == 0 && i + 1 < argc)
        {
            key = "theme";
            val = argv[++i];
        }
        else if (strncmp(arg, "--theme=", 8) == 0)
        {
            key = "theme";
            val = arg + 8;
        }
        else if (strcmp(arg, "--cursor") == 0 && i + 1 < argc)
        {
            key = "cursor";
            val = argv[++i];
        }
        else if (strncmp(arg, "--cursor=", 9) == 0)
        {
            key = "cursor";
            val = arg + 9;
        }
        else if (strcmp(arg, "--padding") == 0 && i + 1 < argc)
        {
            key = "padding";
            val = argv[++i];
        }
        else if (strncmp(arg, "--padding=", 10) == 0)
        {
            key = "padding";
            val = arg + 10;
        }
        else if (strcmp(arg, "--scrollback") == 0 && i + 1 < argc)
        {
            key = "scrollback";
            val = argv[++i];
        }
        else if (strncmp(arg, "--scrollback=", 13) == 0)
        {
            key = "scrollback";
            val = arg + 13;
        }
        else if (strcmp(arg, "--vt") == 0 && i + 1 < argc)
        {
            key = "vt";
            val = argv[++i];
        }
        else if (strncmp(arg, "--vt=", 5) == 0)
        {
            key = "vt";
            val = arg + 5;
        }
        else
        {
            cmd__err_line("console", "invalid or incomplete option '%s'", arg);
            rc = 1;
            break;
        }
        if (apply_opt(fd, key, val) != 0)
        {
            rc = 1;
            break;
        }
    }
    close(fd);
    return rc;
}

// end