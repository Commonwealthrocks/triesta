// netdev.c
// last updated: 15/12/2026
#include "netdev.h"
#include "core/lock.h"
#include "core/serial.h"
#include "dlib/string.h"
#include "posix/errno.h"
#define NETDEV_MAX 4
static struct net_dev net_devs__[NETDEV_MAX];
static int active_idx__ = -1;
static smp_spinlock_t netdev_lock__ = SMP_SPINLOCK_INIT;
void netdev__init(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&netdev_lock__, &flags);
    memset(net_devs__, 0, sizeof(net_devs__));
    active_idx__ = -1;
    spin_unlock_irqrestore(&netdev_lock__, flags);
}
int netdev__register(const char *name, const char *desc, const u8 mac[6], net_send_fn send_fn, net_poll_fn poll_fn, net_link_fn link_fn, void *ctx)
{
    if (!name || !mac || !send_fn || !poll_fn)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&netdev_lock__, &flags);
    int slot = -1;
    for (int i = 0; i < NETDEV_MAX; i++)
    {
        if (!net_devs__[i].is_used_)
        {
            slot = i;
            break;
        }
    }
    if (slot < 0)
    {
        spin_unlock_irqrestore(&netdev_lock__, flags);
        return -err_nospc;
    }
    struct net_dev *nd = &net_devs__[slot];
    memset(nd, 0, sizeof(*nd));
    nd->is_used_ = true;
    strncpy(nd->name_, name, sizeof(nd->name_) - 1);
    if (desc)
        strncpy(nd->desc_, desc, sizeof(nd->desc_) - 1);
    memcpy(nd->mac_, mac, 6);
    nd->send_fn_ = send_fn;
    nd->poll_fn_ = poll_fn;
    nd->link_fn_ = link_fn;
    nd->ctx_ = ctx;
    if (active_idx__ < 0)
        active_idx__ = slot;
    spin_unlock_irqrestore(&netdev_lock__, flags);
    serial__puts("netdev: registered ");
    serial__puts(nd->name_);
    if (nd->desc_[0])
    {
        serial__puts(" (");
        serial__puts(nd->desc_);
        serial__puts(")");
    }
    serial__puts("\n");
    return slot;
}
const struct net_dev *netdev__fetch_active(void)
{
    if (active_idx__ < 0 || active_idx__ >= NETDEV_MAX || !net_devs__[active_idx__].is_used_)
        return 0;
    return &net_devs__[active_idx__];
}
int netdev__fetch_mac(u8 *out_mac)
{
    const struct net_dev *nd = netdev__fetch_active();
    if (!nd || !out_mac)
        return 0;
    memcpy(out_mac, nd->mac_, 6);
    return 1;
}
int netdev__send_pkt(const void *data, u16 len)
{
    const struct net_dev *nd = netdev__fetch_active();
    if (!nd || !nd->send_fn_)
        return -err_nodev;
    return nd->send_fn_(nd->ctx_, data, len);
}
int netdev__poll_pkt(void *out_buf, usize out_cap)
{
    if (!out_buf || out_cap == 0)
        return 0;
    const struct net_dev *nd = netdev__fetch_active();
    if (!nd || !nd->poll_fn_)
        return 0;
    return nd->poll_fn_(nd->ctx_, out_buf, out_cap);
}
bool netdev__is_link_up(void)
{
    const struct net_dev *nd = netdev__fetch_active();
    if (!nd)
        return false;
    if (nd->link_fn_)
        return nd->link_fn_(nd->ctx_);
    return true;
}

// end