// console.c
// last updated: 26/12/2026
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
#include <dirent.h>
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
        {"--font <name|path>", "select auto, vga, mdos, or PSF1/PSF2 font in /System/Fonts/"},
        {"--list-fonts", "list built-in and installed PSF1/PSF2 console fonts"},
        {"--scale <auto|1|2|3>", "set integer HiDPI font scaling"},
        {"--pad-x <auto|0|1|2>", "set extra horizontal cell padding in base pixels"},
        {"--theme <name>", "select palette: default, linux, solarized, amber, green"},
        {"--cursor <style>", "select cursor style: underline, block, bar"},
        {"--padding <0..32>", "set outer framebuffer margin in pixels"},
        {"--scrollback <128..2048>", "set scrollback lines per VT"},
        {"--vt <1..4>", "switch active virtual console"},
        {"--reload [path]", "reload configuration from console.ini"},
        {"--save [path]", "save current console settings to console.ini"},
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
static int read_console_info(char *out_buf, usize cap)
{
    FILE *f = fopen("/proc/console", "r");
    if (!f)
        f = fopen("/System/Process/console", "r");
    if (f)
    {
        usize n = fread(out_buf, 1, cap - 1, f);
        out_buf[n] = '\0';
        fclose(f);
        return 0;
    }
    int fd = open_console_fd();
    if (fd < 0)
        return -1;
    memset(out_buf, 0, cap);
    int rc = ioctl(fd, TIOCGCONSOLE, out_buf);
    close(fd);
    return (rc < 0) ? -1 : 0;
}
static int show_info(void)
{
    char info[512];
    if (read_console_info(info, sizeof(info)) < 0)
    {
        cmd__err_errno_line("console", errno, "cannot read console state");
        return 1;
    }
    fputs(info, stdout);
    return 0;
}
static u32 read_le32_u8(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static bool probe_psf_dims(const char *path, u32 *out_w, u32 *out_h, u32 *out_cnt, const char **out_ver)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return false;
    u8 hdr[32];
    ssize_t n = read(fd, hdr, sizeof(hdr));
    close(fd);
    if (n >= 32 && hdr[0] == 0x72U && hdr[1] == 0xB5U && hdr[2] == 0x4AU && hdr[3] == 0x86U)
    {
        *out_cnt = read_le32_u8(hdr + 16);
        *out_h = read_le32_u8(hdr + 24);
        *out_w = read_le32_u8(hdr + 28);
        *out_ver = "PSF2";
        return true;
    }
    if (n >= 4 && hdr[0] == 0x36U && hdr[1] == 0x04U)
    {
        *out_cnt = (hdr[2] & 0x01U) ? 512U : 256U;
        *out_w = 8U;
        *out_h = (u32)hdr[3];
        *out_ver = "PSF1";
        return true;
    }
    return false;
}
static int list_fonts(void)
{
    printf("Built-in fonts:\n");
    printf("  auto                (resolution-aware native PSF2 selection)\n");
    printf("  vga                 8x16  (built-in VGA + box-drawing)\n");
    printf("  mdos                9x16  (built-in classic bitmap)\n");
    DIR *d = opendir("/System/Fonts");
    if (!d)
        return 0;
    printf("Installed fonts (/System/Fonts):\n");
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL)
    {
        if (ent->d_name[0] == '.')
            continue;
        char path[256];
        snprintf(path, sizeof(path), "/System/Fonts/%s", ent->d_name);
        u32 w = 0, h = 0, cnt = 0;
        const char *ver = "";
        if (probe_psf_dims(path, &w, &h, &cnt, &ver))
            printf("  %-19s %ux%u (%s, %u glyphs)\n", ent->d_name, w, h, ver, cnt);
    }
    closedir(d);
    return 0;
}
static bool extract_field(const char *info, const char *prefix, char *out, usize cap)
{
    const char *p = strstr(info, prefix);
    if (!p)
        return false;
    p += strlen(prefix);
    while (*p == ' ' || *p == '\t')
        p++;
    usize i = 0;
    while (p[i] && p[i] != '\n' && p[i] != '\r' && i + 1 < cap)
    {
        out[i] = p[i];
        i++;
    }
    out[i] = '\0';
    return i > 0;
}
static int save_config(const char *path)
{
    char info[512];
    if (read_console_info(info, sizeof(info)) < 0)
    {
        cmd__err_errno_line("console", errno, "cannot read console state");
        return 1;
    }
    char font_line[128] = "auto";
    char scale_line[64] = "auto";
    char grid_line[64] = "";
    char theme_line[32] = "default";
    char cursor_line[32] = "underline";
    char sb_line[32] = "512";
    extract_field(info, "Font:", font_line, sizeof(font_line));
    extract_field(info, "Scale:", scale_line, sizeof(scale_line));
    extract_field(info, "Grid:", grid_line, sizeof(grid_line));
    extract_field(info, "Theme:", theme_line, sizeof(theme_line));
    extract_field(info, "Cursor:", cursor_line, sizeof(cursor_line));
    extract_field(info, "Scrollback:", sb_line, sizeof(sb_line));
    char font_val[96] = "auto";
    if (strstr(font_line, "[auto]"))
    {
        strcpy(font_val, "auto");
    }
    else
    {
        usize i = 0;
        while (font_line[i] && font_line[i] != ' ' && i + 1 < sizeof(font_val))
        {
            font_val[i] = font_line[i];
            i++;
        }
        font_val[i] = '\0';
    }
    char pad_x_val[16] = "auto";
    const char *pxp = strstr(font_line, "pad_x=");
    if (pxp)
    {
        pxp += 6;
        if (strstr(pxp, "auto"))
            strcpy(pad_x_val, "auto");
        else if (*pxp >= '0' && *pxp <= '2')
        {
            pad_x_val[0] = *pxp;
            pad_x_val[1] = '\0';
        }
    }
    char scale_val[16] = "auto";
    if (!strstr(scale_line, "(auto)") && scale_line[0] >= '1' && scale_line[0] <= '3')
    {
        scale_val[0] = scale_line[0];
        scale_val[1] = '\0';
    }
    int padding_val = 4;
    const char *pdp = strstr(grid_line, "padding=");
    if (pdp)
        padding_val = atoi(pdp + 8);
    int sb_val = atoi(sb_line);
    if (sb_val < 128 || sb_val > 2048)
        sb_val = 512;
    FILE *f = fopen(path, "w");
    if (!f)
    {
        cmd__err_errno_line("console", errno, "cannot write '%s'", path);
        return 1;
    }
    fprintf(f, "[Font]\nname=%s\nscale=%s\npad_x=%s\n[Display]\ntheme=%s\ncursor=%s\nscrollback=%d\npadding=%d\n",
            font_val, scale_val, pad_x_val, theme_line, cursor_line, sb_val, padding_val);
    fclose(f);
    printf("Saved console configuration to %s\n", path);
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
    if (argc == 2 && strcmp(argv[1], "--list-fonts") == 0)
        return list_fonts();
    int fd = open_console_fd();
    if (fd < 0)
    {
        cmd__err_errno_line("console", errno, "cannot open console");
        return 1;
    }
    int rc = 0;
    bool should_save = false;
    const char *save_path = "/System/Configuration/console.ini";
    for (int i = 1; i < argc; i++)
    {
        const char *arg = argv[i];
        const char *key = NULL;
        const char *val = NULL;
        if (strcmp(arg, "--list-fonts") == 0)
        {
            list_fonts();
            continue;
        }
        if (strcmp(arg, "--save") == 0)
        {
            should_save = true;
            if (i + 1 < argc && argv[i + 1][0] != '-')
                save_path = argv[++i];
            continue;
        }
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
    if (rc == 0 && should_save)
        rc = save_config(save_path);
    return rc;
}

// end