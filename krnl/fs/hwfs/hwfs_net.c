// hwfs_net.c
// last updated: 01/12/2026
#include "hwfs_internal.h"
#include "posix/errno.h"
#include "dlib/string.h"
#include "drivers/netdev.h"
#include "net/net.h"
static const char *const net_leaves__[] = {
    "driver", "mac", "link", "ip", "subnet", "gateway", "dns", "dhcp"};
static const char *fetch_iface_name(const struct net_dev *nd)
{
    if (!nd || !nd->name_[0])
        return "eth0";
    return nd->name_;
}
static bool is_iface_match(const char *name)
{
    const struct net_dev *nd = netdev__fetch_active();
    if (!nd)
        return false;
    return (hw__strcasecmp(name, fetch_iface_name(nd)) == 0 || hw__strcasecmp(name, "eth0") == 0);
}
static bool split_net_sub(const char *sub, char *out_if, int cap, const char **out_leaf)
{
    if (!sub || !sub[0])
        return false;
    int i = 0;
    while (sub[i] && sub[i] != '/' && i + 1 < cap)
    {
        out_if[i] = sub[i];
        i++;
    }
    out_if[i] = '\0';
    const char *rest = sub + i;
    while (*rest == '/')
        rest++;
    *out_leaf = rest;
    return true;
}
static bool is_net_leaf(const char *leaf, bool *out_rw)
{
    for (u32 i = 0; i < sizeof(net_leaves__) / sizeof(net_leaves__[0]); i++)
    {
        if (hw__strcasecmp(leaf, net_leaves__[i]) == 0)
        {
            if (out_rw)
                *out_rw = (i >= 3U);
            return true;
        }
    }
    return false;
}
int hwfs__net_read(const char *sub, struct hw_buf *out)
{
    char ifname[32];
    const char *leaf = "";
    if (!split_net_sub(sub, ifname, sizeof(ifname), &leaf) || !leaf[0])
        return -err_noent;
    if (!is_iface_match(ifname))
        return -err_noent;
    const struct net_dev *nd = netdev__fetch_active();
    if (hw__strcasecmp(leaf, "driver") == 0)
    {
        hw__buf_app(out, (nd && nd->desc_[0]) ? nd->desc_ : "none");
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(leaf, "mac") == 0)
    {
        u8 mac[6] = {0};
        netdev__fetch_mac(mac);
        for (int i = 0; i < 6; i++)
        {
            hw__buf_u64(out, mac[i], 16, 2, false);
            if (i < 5)
                hw__buf_app(out, ":");
        }
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(leaf, "link") == 0)
    {
        hw__buf_app(out, netdev__is_link_up() ? "up\n" : "down\n");
        return 0;
    }
    if (hw__strcasecmp(leaf, "ip") == 0)
    {
        hw__buf_ip(out, net__fetch_ip());
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(leaf, "subnet") == 0)
    {
        hw__buf_ip(out, net__fetch_subnet());
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(leaf, "gateway") == 0)
    {
        hw__buf_ip(out, net__fetch_gw());
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(leaf, "dns") == 0)
    {
        hw__buf_ip(out, net__fetch_dns());
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(leaf, "dhcp") == 0)
    {
        hw__buf_app(out, "0\n");
        return 0;
    }
    return -err_noent;
}
int hwfs__net_write(const char *sub, const u8 *buf, u32 sz)
{
    char ifname[32];
    const char *leaf = "";
    if (!split_net_sub(sub, ifname, sizeof(ifname), &leaf) || !is_iface_match(ifname))
        return -err_noent;
    char tmp[64];
    u32 n = (sz < sizeof(tmp) - 1) ? sz : (u32)(sizeof(tmp) - 1);
    memcpy(tmp, buf, n);
    tmp[n] = '\0';
    if (hw__strcasecmp(leaf, "dhcp") == 0)
    {
        if (tmp[0] == '1')
            net__dhcp_acquire();
        return (int)sz;
    }
    u32 ip = 0;
    if (hw__parse_ip(tmp, &ip) != 0)
        return -err_inval;
    if (hw__strcasecmp(leaf, "ip") == 0)
        net__set_ip(ip);
    else if (hw__strcasecmp(leaf, "subnet") == 0)
        net__set_subnet(ip);
    else if (hw__strcasecmp(leaf, "gateway") == 0)
        net__set_gw(ip);
    else if (hw__strcasecmp(leaf, "dns") == 0)
        net__set_dns(ip);
    else
        return -err_acces;
    return (int)sz;
}
int hwfs__net_stat(const char *sub, struct stat *st, hw_write_fn *out_wr)
{
    const struct net_dev *nd = netdev__fetch_active();
    if (!sub || sub[0] == '\0')
    {
        st->is_dir_ = 1;
        st->mode_ = 0040555U;
        return 0;
    }
    if (!nd)
        return -err_noent;
    char ifname[32];
    const char *leaf = "";
    if (!split_net_sub(sub, ifname, sizeof(ifname), &leaf) || !is_iface_match(ifname))
        return -err_noent;
    if (!leaf[0])
    {
        st->is_dir_ = 1;
        st->mode_ = 0040555U;
        return 0;
    }
    bool rw = false;
    if (!is_net_leaf(leaf, &rw))
        return -err_noent;
    st->is_dir_ = 0;
    st->mode_ = rw ? 0100644U : 0100444U;
    if (rw && out_wr)
        *out_wr = hwfs__net_write;
    return 0;
}
int hwfs__net_readdir(const char *sub, struct vfs_dirent *entries, int max_entries)
{
    const struct net_dev *nd = netdev__fetch_active();
    if (!sub || sub[0] == '\0')
    {
        int cnt = hw__add_dir_hdr(entries, max_entries);
        if (nd)
            hw__add_ent(entries, max_entries, &cnt, fetch_iface_name(nd), true);
        return cnt;
    }
    if (!nd)
        return -err_noent;
    char ifname[32];
    const char *leaf = "";
    split_net_sub(sub, ifname, sizeof(ifname), &leaf);
    if (!is_iface_match(ifname))
        return -err_noent;
    if (leaf[0] != '\0')
        return is_net_leaf(leaf, 0) ? -err_notdir : -err_noent;
    int cnt = hw__add_dir_hdr(entries, max_entries);
    for (u32 i = 0; i < sizeof(net_leaves__) / sizeof(net_leaves__[0]); i++)
        hw__add_ent(entries, max_entries, &cnt, net_leaves__[i], false);
    return cnt;
}

// end