// usb_hub.c
// last updated: 15/12/2026
#include "drivers/usb/usb_internal.h"
#include "arch/tsc.h"
#include "core/serial.h"
#include "dlib/string.h"
#define HUB_FEAT_PORT_RESET 4U
#define HUB_FEAT_PORT_POWER 8U
#define HUB_FEAT_C_PORT_CONN 16U
#define HUB_FEAT_C_PORT_ENABLE 17U
#define HUB_FEAT_C_PORT_RESET 20U
#define HUB_PORT_STAT_CONN (1U << 0)
#define HUB_PORT_STAT_ENABLE (1U << 1)
#define HUB_PORT_STAT_RESET (1U << 4)
#define HUB_PORT_STAT_LS (1U << 9)
#define HUB_PORT_STAT_HS (1U << 10)
static bool hub__port_status(struct xhci_usb_dev *hub, u8 port, u16 *out_stat, u16 *out_chg)
{
    u8 *buf = hub->ctrl_dma_;
    memset(buf, 0, 4);
    if (!xhci__ctrl_xfer(hub, 0xA3U, 0U, 0U, (u16)port, 4U, buf, true))
        return false;
    if (out_stat)
        *out_stat = (u16)buf[0] | ((u16)buf[1] << 8);
    if (out_chg)
        *out_chg = (u16)buf[2] | ((u16)buf[3] << 8);
    return true;
}
static bool hub__set_port_feat(struct xhci_usb_dev *hub, u8 port, u16 feat)
{
    return xhci__ctrl_xfer(hub, 0x23U, 3U, feat, (u16)port, 0U, 0, false);
}
static bool hub__clr_port_feat(struct xhci_usb_dev *hub, u8 port, u16 feat)
{
    return xhci__ctrl_xfer(hub, 0x23U, 1U, feat, (u16)port, 0U, 0, false);
}
static bool hub__update_slot_ctx(struct xhci_usb_dev *d)
{
    struct xhci_ctrl *c = d->ctrl_;
    memset(d->in_ctx_, 0, 4096U);
    memcpy(d->in_ctx_ + c->csz_, d->out_ctx_, (usize)c->csz_);
    volatile u32 *icc = xhci__ctx_ptr(d->in_ctx_, 0, c->csz_);
    volatile u32 *slot_ctx = xhci__ctx_ptr(d->in_ctx_, 1, c->csz_);
    icc[0] = 0;
    icc[1] = 1U;
    slot_ctx[0] |= (1U << 26);
    slot_ctx[1] = (slot_ctx[1] & 0x00FFFFFFU) | ((u32)d->hub_ports_ << 24);
    if (d->speed_ == USB_SPEED_HS)
        slot_ctx[2] = (slot_ctx[2] & ~(3U << 16)) | (((u32)d->hub_ttt_ & 3U) << 16);
    u64 trb = xhci__ring_push(&c->cmd_ring_, (u64)d->in_ctx_, 0, (XHCI_TRB_CFG_EP << 10) | ((u32)d->slot_id_ << 24));
    xhci__ring_db(c, 0, 0);
    return xhci__wait_evt(c, XHCI_TRB_CMD_EVT, d->slot_id_, 0, trb, 500000ULL, 0, 0);
}
static bool hub__reset_and_probe_port(struct xhci_usb_dev *hub, u8 port)
{
    u16 st = 0, chg = 0;
    if (!hub__port_status(hub, port, &st, &chg))
        return false;
    if (!(st & HUB_PORT_STAT_CONN))
        return false;
    hub__clr_port_feat(hub, port, HUB_FEAT_C_PORT_CONN);
    if (!hub__set_port_feat(hub, port, HUB_FEAT_PORT_RESET))
        return false;
    u64 start = tsc__fetch_us();
    bool is_done = false;
    while ((tsc__fetch_us() - start) < 200000ULL)
    {
        tsc__delay_ms(5ULL);
        if (!hub__port_status(hub, port, &st, &chg))
            return false;
        if ((st & HUB_PORT_STAT_ENABLE) && !(st & HUB_PORT_STAT_RESET))
        {
            is_done = true;
            break;
        }
    }
    hub__clr_port_feat(hub, port, HUB_FEAT_C_PORT_RESET);
    hub__clr_port_feat(hub, port, HUB_FEAT_C_PORT_ENABLE);
    if (!is_done)
        return false;
    tsc__delay_ms(10ULL);
    u8 child_spd = USB_SPEED_FS;
    if (hub->speed_ >= USB_SPEED_SS)
        child_spd = hub->speed_;
    else if (st & HUB_PORT_STAT_LS)
        child_spd = USB_SPEED_LS;
    else if (st & HUB_PORT_STAT_HS)
        child_spd = USB_SPEED_HS;
    u32 route = hub->route_str_ | (((u32)(port & 0xFU)) << (hub->depth_ * 4U));
    u8 tt_slot = (hub->speed_ == USB_SPEED_HS) ? hub->slot_id_ : hub->tt_slot_;
    u8 tt_port = (hub->speed_ == USB_SPEED_HS) ? port : hub->tt_port_;
    return usb__attach_device(hub->ctrl_, hub->root_port_, port, child_spd, hub->slot_id_, tt_slot, tt_port, route, (u8)(hub->depth_ + 1U));
}
// locked: caller holds d->ctrl_->lock_ ->
bool usb_hub__attach(struct xhci_usb_dev *d)
{
    if (!d || d->depth_ >= XHCI_MAX_HUB_DEPTH)
        return false;
    if (d->speed_ >= USB_SPEED_SS)
        xhci__ctrl_xfer(d, 0x20U, 12U, (u16)d->depth_, 0U, 0U, 0, false);
    u8 exp_type = (d->speed_ >= USB_SPEED_SS) ? 0x2AU : 0x29U;
    u16 desc_val = (u16)((u16)exp_type << 8);
    u8 *buf = d->ctrl_dma_;
    memset(buf, 0, 16);
    if (!xhci__ctrl_xfer(d, 0xA0U, 6U, desc_val, 0U, 9U, buf, true))
        return false;
    if (buf[0] < 7U || buf[1] != exp_type)
        return false;
    u8 nports = buf[2];
    if (nports == 0)
        return false;
    if (nports > 15U)
        nports = 15U;
    u16 chars = (u16)buf[3] | ((u16)buf[4] << 8);
    u16 pwr_ms = (u16)buf[5] * 2U;
    if (pwr_ms < 20U)
        pwr_ms = 20U;
    d->is_hub_ = true;
    d->hub_ports_ = nports;
    d->hub_ttt_ = (u8)((chars >> 5) & 3U);
    d->hub_pwr_ms_ = pwr_ms;
    d->hub_port_mask_ = 0U;
    if (!hub__update_slot_ctx(d))
    {
        d->is_hub_ = false;
        return false;
    }
    serial__puts("usb: hub attached (slot #");
    serial__put_dec(d->slot_id_);
    serial__puts(", ports=");
    serial__put_dec(nports);
    serial__puts(")\n");
    for (u8 p = 1; p <= nports; p++)
        hub__set_port_feat(d, p, HUB_FEAT_PORT_POWER);
    tsc__delay_ms(pwr_ms);
    for (u8 p = 1; p <= nports; p++)
    {
        u16 st = 0, chg = 0;
        if (hub__port_status(d, p, &st, &chg) && (st & HUB_PORT_STAT_CONN))
        {
            d->hub_port_mask_ |= (1U << (p - 1U));
            hub__reset_and_probe_port(d, p);
        }
    }
    return true;
}
void usb_hub__poll_ports(struct xhci_ctrl *c)
{
    if (!c)
        return;
    u64 now = tsc__fetch_us();
    if ((now - c->last_hub_poll_us_) < 500000ULL)
        return;
    c->last_hub_poll_us_ = now;
    irq_flags_t flags;
    spin_lock_irqsave(&c->lock_, &flags);
    for (int i = 0; i < XHCI_MAX_DEVS; i++)
    {
        struct xhci_usb_dev *hub = &c->devs_[i];
        if (!hub->is_used_ || !hub->is_hub_)
            continue;
        for (u8 p = 1; p <= hub->hub_ports_; p++)
        {
            u16 st = 0, chg = 0;
            if (!hub__port_status(hub, p, &st, &chg))
                continue;
            u32 bit = 1U << (p - 1U);
            bool was_conn = (hub->hub_port_mask_ & bit) != 0;
            bool is_conn = (st & HUB_PORT_STAT_CONN) != 0;
            if (is_conn && !was_conn)
            {
                hub->hub_port_mask_ |= bit;
                hub__reset_and_probe_port(hub, p);
            }
            else if (!is_conn && was_conn)
            {
                hub->hub_port_mask_ &= ~bit;
                hub__clr_port_feat(hub, p, HUB_FEAT_C_PORT_CONN);
                usb__detach_port(c, hub->root_port_, hub->slot_id_, p);
            }
        }
    }
    spin_unlock_irqrestore(&c->lock_, flags);
    xhci__flush_deferred_unreg(c);
}

// end