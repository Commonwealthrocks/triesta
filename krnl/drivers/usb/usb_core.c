// usb_core.c
// last updated: 15/12/2026
#include "drivers/usb/usb_internal.h"
#include "core/serial.h"
#include "dlib/string.h"
static u16 usb__default_ep0_mps(u8 speed)
{
    if (speed == USB_SPEED_LS)
        return 8U;
    if (speed == USB_SPEED_HS)
        return 64U;
    if (speed >= USB_SPEED_SS)
        return 512U;
    return 8U;
}
static u16 usb__valid_ep0_mps(u8 speed, u8 raw_b0)
{
    if (speed == USB_SPEED_LS)
        return 8U;
    if (speed == USB_SPEED_HS)
        return 64U;
    if (speed >= USB_SPEED_SS)
        return (raw_b0 == 9U) ? 512U : 512U;
    if (raw_b0 == 8U || raw_b0 == 16U || raw_b0 == 32U || raw_b0 == 64U)
        return (u16)raw_b0;
    return 8U;
}
static bool usb__eval_ep0_mps(struct xhci_usb_dev *d, u16 new_mps)
{
    struct xhci_ctrl *c = d->ctrl_;
    memset(d->in_ctx_, 0, 4096U);
    memcpy(d->in_ctx_ + c->csz_, d->out_ctx_, (usize)c->csz_ * 2U);
    volatile u32 *icc = xhci__ctx_ptr(d->in_ctx_, 0, c->csz_);
    volatile u32 *ep0 = xhci__ctx_ptr(d->in_ctx_, 2, c->csz_);
    icc[0] = 0;
    icc[1] = (1U << 1);
    ep0[1] = (ep0[1] & 0x0000FFFFU) | ((u32)new_mps << 16);
    u64 trb = xhci__ring_push(&c->cmd_ring_, (u64)d->in_ctx_, 0, (XHCI_TRB_EVAL_CTX << 10) | ((u32)d->slot_id_ << 24));
    xhci__ring_db(c, 0, 0);
    return xhci__wait_evt(c, XHCI_TRB_CMD_EVT, d->slot_id_, 0, trb, 500000ULL, 0, 0);
}
static void usb__cleanup_dev(struct xhci_usb_dev *d)
{
    if (!d || !d->is_used_)
        return;
    if (d->is_msc_)
        usb_msc__detach(d);
    xhci__disable_slot(d->ctrl_, d->slot_id_);
    d->is_used_ = false;
    d->is_kbd_ = false;
    d->is_msc_ = false;
    d->is_hub_ = false;
    xhci__free_dma(d->kbd_buf_, 1);
    xhci__free_dma(d->kbd_ring_.trbs_, 1);
    xhci__free_dma(d->bulk_in_ring_.trbs_, 1);
    xhci__free_dma(d->bulk_out_ring_.trbs_, 1);
    xhci__free_dma(d->msc_dma_, 9);
    xhci__free_dma(d->ep0_ring_.trbs_, 1);
    xhci__free_dma(d->out_ctx_, 1);
    xhci__free_dma(d->in_ctx_, 1);
    xhci__free_dma(d->ctrl_dma_, 1);
    d->kbd_buf_ = 0;
    d->kbd_ring_.trbs_ = 0;
    d->bulk_in_ring_.trbs_ = 0;
    d->bulk_out_ring_.trbs_ = 0;
    d->msc_dma_ = 0;
    d->ep0_ring_.trbs_ = 0;
    d->out_ctx_ = 0;
    d->in_ctx_ = 0;
    d->ctrl_dma_ = 0;
}
// locked: caller holds c->lock_ ->
void usb__detach_port(struct xhci_ctrl *c, u8 root_port, u8 parent_hub_slot, u8 port)
{
    if (!c)
        return;
    for (int i = 0; i < XHCI_MAX_DEVS; i++)
    {
        struct xhci_usb_dev *d = &c->devs_[i];
        if (!d->is_used_)
            continue;
        bool is_match = (parent_hub_slot == 0) ? (d->root_port_ == root_port) : (d->parent_hub_slot_ == parent_hub_slot && d->port_ == port);
        if (is_match)
        {
            u8 dead_slot = d->slot_id_;
            serial__puts("usb: detached device (slot #");
            serial__put_dec(dead_slot);
            serial__puts(")\n");
            usb__cleanup_dev(d);
            if (dead_slot != 0)
            {
                for (int k = 0; k < XHCI_MAX_DEVS; k++)
                {
                    if (c->devs_[k].is_used_ && c->devs_[k].parent_hub_slot_ == dead_slot)
                        usb__detach_port(c, root_port, dead_slot, c->devs_[k].port_);
                }
            }
        }
    }
}
// locked: caller holds c->lock_ ->
bool usb__attach_device(struct xhci_ctrl *c, u8 root_port, u8 port, u8 speed, u8 parent_hub_slot, u8 tt_slot, u8 tt_port, u32 route_str, u8 depth)
{
    if (!c || depth > XHCI_MAX_HUB_DEPTH)
        return false;
    u8 slot_id = xhci__enable_slot(c);
    if (!slot_id || slot_id > c->max_slots_)
        return false;
    u8 *out_ctx = (u8 *)xhci__alloc_dma(c, 1);
    u8 *in_ctx = (u8 *)xhci__alloc_dma(c, 1);
    u8 *dma = (u8 *)xhci__alloc_dma(c, 1);
    if (!out_ctx || !in_ctx || !dma)
    {
        xhci__free_dma(out_ctx, 1);
        xhci__free_dma(in_ctx, 1);
        xhci__free_dma(dma, 1);
        xhci__disable_slot(c, slot_id);
        return false;
    }
    struct xhci_usb_dev *d = 0;
    for (int i = 0; i < XHCI_MAX_DEVS; i++)
    {
        if (!c->devs_[i].is_used_)
        {
            d = &c->devs_[i];
            break;
        }
    }
    if (!d)
    {
        xhci__free_dma(out_ctx, 1);
        xhci__free_dma(in_ctx, 1);
        xhci__free_dma(dma, 1);
        xhci__disable_slot(c, slot_id);
        return false;
    }
    memset(d, 0, sizeof(*d));
    d->is_used_ = true;
    d->ctrl_ = c;
    d->slot_id_ = slot_id;
    d->port_ = port;
    d->root_port_ = root_port;
    d->parent_hub_slot_ = parent_hub_slot;
    d->tt_slot_ = tt_slot;
    d->tt_port_ = tt_port;
    d->depth_ = depth;
    d->route_str_ = route_str & 0xFFFFFU;
    d->speed_ = speed;
    d->blk_drive_ = -1;
    d->out_ctx_ = out_ctx;
    d->in_ctx_ = in_ctx;
    d->ctrl_dma_ = dma;
    if (!xhci__ring_init(c, &d->ep0_ring_))
    {
        usb__cleanup_dev(d);
        return false;
    }
    c->dcbaa_[slot_id] = (u64)out_ctx;
    volatile u32 *icc = xhci__ctx_ptr(in_ctx, 0, c->csz_);
    volatile u32 *slot_ctx = xhci__ctx_ptr(in_ctx, 1, c->csz_);
    volatile u32 *ep0_ctx = xhci__ctx_ptr(in_ctx, 2, c->csz_);
    icc[0] = 0;
    icc[1] = 0x3U;
    slot_ctx[0] = (1U << 27) | ((u32)speed << 20) | (route_str & 0xFFFFFU);
    slot_ctx[1] = ((u32)root_port << 16);
    if (tt_slot != 0 && (speed == USB_SPEED_LS || speed == USB_SPEED_FS))
    {
        // set parent hub slot / port for hs split transactions
        slot_ctx[2] = ((u32)tt_port << 8) | (u32)tt_slot;
    }
    u16 mps0 = usb__default_ep0_mps(speed);
    xhci__setup_ep_ctx(ep0_ctx, 4U, mps0, 0U, (u64)d->ep0_ring_.trbs_, 8U);
    u64 addr_trb = xhci__ring_push(&c->cmd_ring_, (u64)in_ctx, 0, (XHCI_TRB_ADDR_DEV << 10) | ((u32)slot_id << 24));
    xhci__ring_db(c, 0, 0);
    if (!xhci__wait_evt(c, XHCI_TRB_CMD_EVT, slot_id, 0, addr_trb, 1000000ULL, 0, 0))
    {
        usb__cleanup_dev(d);
        return false;
    }
    u16 first_len = (speed == USB_SPEED_FS) ? 8U : 18U;
    memset(dma, 0, 18U);
    if (!xhci__ctrl_xfer(d, 0x80U, 6U, 0x0100U, 0U, first_len, dma, true))
    {
        usb__cleanup_dev(d);
        return false;
    }
    u16 dev_mps0 = usb__valid_ep0_mps(speed, dma[7]);
    if (dev_mps0 != mps0)
        usb__eval_ep0_mps(d, dev_mps0);
    if (first_len < 18U)
    {
        memset(dma, 0, 18U);
        if (!xhci__ctrl_xfer(d, 0x80U, 6U, 0x0100U, 0U, 18U, dma, true))
        {
            usb__cleanup_dev(d);
            return false;
        }
    }
    d->dev_class_ = dma[4];
    d->vendor_id_ = (u16)dma[8] | ((u16)dma[9] << 8);
    d->product_id_ = (u16)dma[10] | ((u16)dma[11] << 8);
    memset(dma, 0, 9U);
    if (!xhci__ctrl_xfer(d, 0x80U, 6U, 0x0200U, 0U, 9U, dma, true))
    {
        usb__cleanup_dev(d);
        return false;
    }
    u16 total_len = (u16)dma[2] | ((u16)dma[3] << 8);
    if (total_len < 9U)
    {
        usb__cleanup_dev(d);
        return false;
    }
    if (total_len > 2048U)
        total_len = 2048U;
    memset(dma, 0, total_len);
    if (!xhci__ctrl_xfer(d, 0x80U, 6U, 0x0200U, 0U, total_len, dma, true))
    {
        usb__cleanup_dev(d);
        return false;
    }
    u8 cfg_val = dma[5];
    if (!xhci__ctrl_xfer(d, 0x00U, 9U, cfg_val, 0U, 0U, 0, false))
    {
        usb__cleanup_dev(d);
        return false;
    }
    if (d->dev_class_ == 9U)
    {
        if (usb_hub__attach(d))
            return true;
        usb__cleanup_dev(d);
        return false;
    }
    u8 cur_cls = 0, cur_sub = 0, cur_pro = 0, cur_if = 0;
    u8 kbd_if = 0, kbd_dci = 0, kbd_iv = 10U;
    u16 kbd_mps = 8U;
    u8 msc_if = 0, bin_ep = 0, bout_ep = 0, bin_dci = 0, bout_dci = 0;
    u16 bin_mps = 64U, bout_mps = 64U;
    for (u16 pos = 0; pos + 2U <= total_len;)
    {
        u8 dlen = dma[pos];
        u8 dtype = dma[pos + 1];
        if (dlen < 2U || pos + dlen > total_len)
            break;
        if (dtype == 4U && dlen >= 9U)
        {
            cur_if = dma[pos + 2];
            cur_cls = dma[pos + 5];
            cur_sub = dma[pos + 6];
            cur_pro = dma[pos + 7];
            if (cur_cls == 3U && cur_sub == 1U && cur_pro == 1U && !kbd_dci)
                kbd_if = cur_if;
            if (cur_cls == 8U && cur_sub == 6U && cur_pro == 0x50U && !bin_dci)
                msc_if = cur_if;
        }
        else if (dtype == 5U && dlen >= 7U)
        {
            u8 addr = dma[pos + 2];
            u8 ep_num = addr & 0x0FU;
            u8 attr = dma[pos + 3] & 0x3U;
            u16 mps = (u16)dma[pos + 4] | ((u16)(dma[pos + 5] & 0x07U) << 8);
            u8 iv = dma[pos + 6];
            if (ep_num == 0 || mps == 0 || mps > 1024U)
            {
                pos = (u16)(pos + dlen);
                continue;
            }
            u8 dci = (u8)(ep_num * 2U + ((addr & 0x80U) ? 1U : 0U));
            if (cur_cls == 3U && cur_sub == 1U && cur_pro == 1U && attr == 3U && (addr & 0x80U) && !kbd_dci && mps >= 8U)
            {
                kbd_dci = dci;
                kbd_mps = mps;
                kbd_iv = iv ? iv : 10U;
            }
            else if (cur_cls == 8U && cur_sub == 6U && cur_pro == 0x50U && attr == 2U)
            {
                if ((addr & 0x80U) && !bin_dci && dci != kbd_dci && dci != bout_dci)
                {
                    bin_ep = addr;
                    bin_dci = dci;
                    bin_mps = mps;
                }
                else if (!(addr & 0x80U) && !bout_dci && dci != kbd_dci && dci != bin_dci)
                {
                    bout_ep = addr;
                    bout_dci = dci;
                    bout_mps = mps;
                }
            }
        }
        pos = (u16)(pos + dlen);
    }
    bool is_bound = false;
    if (kbd_dci >= 2U && usb_hid__attach(d, kbd_if, kbd_dci, kbd_mps, kbd_iv))
        is_bound = true;
    if (bin_dci >= 2U && bout_dci >= 2U && bin_dci != bout_dci &&
        usb_msc__attach(d, msc_if, bin_ep, bin_dci, bin_mps, bout_ep, bout_dci, bout_mps))
        is_bound = true;
    if (!is_bound)
        usb__cleanup_dev(d);
    return is_bound;
}

// end