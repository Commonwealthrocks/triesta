// hwfs_pci.c
// last updated: 01/12/2026
// i'm so depressed i can't even blink!
// __hws -> N/A (01/12/2026)
#include "hwfs_internal.h"
#include "posix/errno.h"
#include "drivers/pci.h"
static void fmt_pci_addr(const struct pci_dev_info *d, char *out, int cap)
{
    if (cap < 8)
        return;
    static const char hex[] = "0123456789abcdef";
    out[0] = hex[(d->bus_ >> 4) & 0xFU];
    out[1] = hex[d->bus_ & 0xFU];
    out[2] = ':';
    out[3] = hex[(d->slot_ >> 4) & 0xFU];
    out[4] = hex[d->slot_ & 0xFU];
    out[5] = '.';
    out[6] = (char)('0' + (d->func_ & 7U));
    out[7] = '\0';
}
static int find_pci_slot(const char *addr, struct pci_dev_info *out_dev)
{
    struct pci_dev_info devs[32];
    int n = pci__fetch_devs(devs, 32);
    for (int i = 0; i < n; i++)
    {
        char name[16];
        fmt_pci_addr(&devs[i], name, sizeof(name));
        if (hw__strcasecmp(name, addr) == 0)
        {
            *out_dev = devs[i];
            return 0;
        }
    }
    return -err_noent;
}
static bool split_pci_sub(const char *sub, char *out_addr, int cap, const char **out_leaf)
{
    if (!sub || !sub[0])
        return false;
    int i = 0;
    while (sub[i] && sub[i] != '/' && i + 1 < cap)
    {
        out_addr[i] = sub[i];
        i++;
    }
    out_addr[i] = '\0';
    const char *rest = sub + i;
    while (*rest == '/')
        rest++;
    *out_leaf = rest;
    return true;
}
static bool is_pci_leaf(const char *leaf)
{
    return (hw__strcasecmp(leaf, "vendor") == 0 || hw__strcasecmp(leaf, "device") == 0 || hw__strcasecmp(leaf, "class") == 0 || hw__strcasecmp(leaf, "driver") == 0);
}
int hwfs__pci_read(const char *sub, struct hw_buf *out)
{
    char addr[16];
    const char *leaf = "";
    if (!split_pci_sub(sub, addr, sizeof(addr), &leaf) || !leaf[0])
        return -err_noent;
    struct pci_dev_info d;
    if (find_pci_slot(addr, &d) != 0)
        return -err_noent;
    if (hw__strcasecmp(leaf, "vendor") == 0)
    {
        hw__buf_app(out, "0x");
        hw__buf_u64(out, d.vendor_, 16, 4, false);
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(leaf, "device") == 0)
    {
        hw__buf_app(out, "0x");
        hw__buf_u64(out, d.device_, 16, 4, false);
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(leaf, "class") == 0)
    {
        hw__buf_app(out, "0x");
        hw__buf_u64(out, d.base_class_, 16, 2, false);
        hw__buf_u64(out, d.sub_class_, 16, 2, false);
        hw__buf_u64(out, d.prog_if_, 16, 2, false);
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(leaf, "driver") == 0)
    {
        hw__buf_app(out, (d.driver_ && d.driver_[0]) ? d.driver_ : "none");
        hw__buf_app(out, "\n");
        return 0;
    }
    return -err_noent;
}
int hwfs__pci_stat(const char *sub, struct stat *st)
{
    if (!sub || sub[0] == '\0')
    {
        st->is_dir_ = 1;
        st->mode_ = 0040555U;
        return 0;
    }
    char addr[16];
    const char *leaf = "";
    if (!split_pci_sub(sub, addr, sizeof(addr), &leaf))
        return -err_noent;
    struct pci_dev_info d;
    if (find_pci_slot(addr, &d) != 0)
        return -err_noent;
    if (!leaf[0])
    {
        st->is_dir_ = 1;
        st->mode_ = 0040555U;
        return 0;
    }
    if (!is_pci_leaf(leaf))
        return -err_noent;
    st->is_dir_ = 0;
    st->mode_ = 0100444U;
    return 0;
}
int hwfs__pci_readdir(const char *sub, struct vfs_dirent *entries, int max_entries)
{
    if (!sub || sub[0] == '\0')
    {
        int cnt = hw__add_dir_hdr(entries, max_entries);
        struct pci_dev_info devs[32];
        int n = pci__fetch_devs(devs, 32);
        for (int i = 0; i < n; i++)
        {
            char name[16];
            fmt_pci_addr(&devs[i], name, sizeof(name));
            hw__add_ent(entries, max_entries, &cnt, name, true);
        }
        return cnt;
    }
    char addr[16];
    const char *leaf = "";
    split_pci_sub(sub, addr, sizeof(addr), &leaf);
    struct pci_dev_info d;
    if (find_pci_slot(addr, &d) != 0)
        return -err_noent;
    if (leaf[0] != '\0')
        return is_pci_leaf(leaf) ? -err_notdir : -err_noent;
    int cnt = hw__add_dir_hdr(entries, max_entries);
    hw__add_ent(entries, max_entries, &cnt, "vendor", false);
    hw__add_ent(entries, max_entries, &cnt, "device", false);
    hw__add_ent(entries, max_entries, &cnt, "class", false);
    hw__add_ent(entries, max_entries, &cnt, "driver", false);
    return cnt;
}

// end