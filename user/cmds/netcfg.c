// netcfg.c
// last updated: 01/12/2026
#include <fcntl.h>
#include <ini.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "cmd_common.h"
#define NET_CFG_INI "/System/Configuration/network.ini"
static int write_sysfs_val(const char *path, const char *val)
{
    int fd = open(path, O_WRONLY);
    if (fd < 0)
        return -1;
    isize w = write(fd, val, strlen(val));
    close(fd);
    return (w > 0) ? 0 : -1;
}
static int read_sysfs_val(const char *path, char *out, usize cap)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    isize r = read(fd, out, cap - 1);
    close(fd);
    if (r <= 0)
        return -1;
    out[r] = '\0';
    while (r > 0 && (out[r - 1] == '\n' || out[r - 1] == '\r'))
        out[--r] = '\0';
    return 0;
}
static void apply_static_cfg(const char *iface, const char *ip, const char *mask, const char *gw, const char *dns)
{
    char p[96];
    if (ip[0])
    {
        snprintf(p, sizeof(p), "/System/Hardware/net/%s/ip", iface);
        write_sysfs_val(p, ip);
    }
    if (mask[0])
    {
        snprintf(p, sizeof(p), "/System/Hardware/net/%s/subnet", iface);
        write_sysfs_val(p, mask);
    }
    if (gw[0])
    {
        snprintf(p, sizeof(p), "/System/Hardware/net/%s/gateway", iface);
        write_sysfs_val(p, gw);
    }
    if (dns[0])
    {
        snprintf(p, sizeof(p), "/System/Hardware/net/%s/dns", iface);
        write_sysfs_val(p, dns);
    }
}
static void print_iface_status(const char *iface)
{
    static const char *const keys[] = {"driver", "mac", "link", "ip", "subnet", "gateway", "dns"};
    printf("[%s]\n", iface);
    for (usize i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
    {
        char p[96];
        char v[96];
        snprintf(p, sizeof(p), "/System/Hardware/net/%s/%s", iface, keys[i]);
        if (read_sysfs_val(p, v, sizeof(v)) == 0)
            printf("  %-8s %s\n", keys[i], v);
    }
}
int main(int argc, char **argv)
{
    if (argc >= 2 && is_help_flag(argv[1]))
    {
        static const char *const usage[] = {"netcfg", "netcfg status", "netcfg apply"};
        static const struct cmd_opt_doc opts[] = {
            {"status", "display active network hardware state"},
            {"apply", "apply /System/Configuration/network.ini"},
            {"-h, --help, /?", "display this help and exit"}};
        static const struct cmd_help_spec spec = {"netcfg", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
        cmd__print_help(&spec);
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "status") == 0)
    {
        print_iface_status("eth0");
        return 0;
    }
    char mode[32] = "dhcp";
    char ip[32] = "";
    char mask[32] = "";
    char gw[32] = "";
    char dns[32] = "";
    char fb_ip[32] = "10.0.2.15";
    char fb_mask[32] = "255.255.255.0";
    char fb_gw[32] = "10.0.2.2";
    char fb_dns[32] = "10.0.2.3";
    ini_get_string(NET_CFG_INI, "eth0", "mode", mode, sizeof(mode), "dhcp");
    ini_get_string(NET_CFG_INI, "eth0", "ip", ip, sizeof(ip), "");
    ini_get_string(NET_CFG_INI, "eth0", "subnet", mask, sizeof(mask), "255.255.255.0");
    ini_get_string(NET_CFG_INI, "eth0", "gateway", gw, sizeof(gw), "");
    ini_get_string(NET_CFG_INI, "eth0", "dns", dns, sizeof(dns), "");
    ini_get_string(NET_CFG_INI, "eth0", "fallback_ip", fb_ip, sizeof(fb_ip), "10.0.2.15");
    ini_get_string(NET_CFG_INI, "eth0", "fallback_subnet", fb_mask, sizeof(fb_mask), "255.255.255.0");
    ini_get_string(NET_CFG_INI, "eth0", "fallback_gateway", fb_gw, sizeof(fb_gw), "10.0.2.2");
    ini_get_string(NET_CFG_INI, "eth0", "fallback_dns", fb_dns, sizeof(fb_dns), "10.0.2.3");
    if (strcmp(mode, "static") == 0)
    {
        apply_static_cfg("eth0", ip, mask, gw, dns);
        return 0;
    }
    write_sysfs_val("/System/Hardware/net/eth0/dhcp", "1");
    char cur_ip[32] = "0.0.0.0";
    if (read_sysfs_val("/System/Hardware/net/eth0/ip", cur_ip, sizeof(cur_ip)) != 0 ||
        strcmp(cur_ip, "0.0.0.0") == 0)
    {
        apply_static_cfg("eth0", fb_ip, fb_mask, fb_gw, fb_dns);
    }
    return 0;
}

// end