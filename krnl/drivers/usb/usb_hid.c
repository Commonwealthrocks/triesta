// usb_hid.c
// last updated: 21/12/2026
#include "drivers/usb/usb_internal.h"
#include "arch/tsc.h"
#include "core/serial.h"
#include "drivers/keyboard.h"
#include "dlib/string.h"
#define HID_KEY_CAPSLOCK 0x39U
#define HID_KEY_SCROLLLOCK 0x47U
#define HID_KEY_NUMLOCK 0x53U
#define HID_REPEAT_DELAY_US 450000ULL
#define HID_REPEAT_RATE_US 40000ULL
static bool is_hid_repeatable(u8 code)
{
    if (code < 4U)
        return false;
    if (code == HID_KEY_CAPSLOCK || code == HID_KEY_NUMLOCK || code == HID_KEY_SCROLLLOCK)
        return false;
    return true;
}
void usb_hid__rearm(struct xhci_usb_dev *d)
{
    if (!d || !d->is_kbd_ || !d->kbd_buf_ || !d->kbd_ring_.trbs_)
        return;
    memset(d->kbd_buf_, 0, 8U);
    xhci__ring_push(&d->kbd_ring_, (u64)d->kbd_buf_, 8U, (XHCI_TRB_NORMAL << 10) | (1U << 5));
    xhci__ring_db(d->ctrl_, d->slot_id_, d->kbd_dci_);
}
static void usb_hid__process_report(struct xhci_usb_dev *d, const u8 report[8])
{
    if (!d || !report)
        return;
    for (int i = 2; i < 8; i++)
    {
        if (report[i] == 0x01U)
            return;
    }
    u8 mod = report[0];
    u8 newly_pressed = 0;
    for (int i = 2; i < 8; i++)
    {
        u8 code = report[i];
        if (code < 4U)
            continue;
        bool was_down = false;
        for (int p = 0; p < 6; p++)
        {
            if (d->kbd_prev_keys_[p] == code)
            {
                was_down = true;
                break;
            }
        }
        if (was_down)
            continue;
        if (code == HID_KEY_CAPSLOCK)
        {
            d->is_caps_ = !d->is_caps_;
            d->kbd_leds_ ^= 0x02U;
            d->has_led_dirty_ = true;
            continue;
        }
        if (code == HID_KEY_NUMLOCK)
        {
            d->is_numlock_ = !d->is_numlock_;
            d->kbd_leds_ ^= 0x01U;
            d->has_led_dirty_ = true;
            continue;
        }
        if (code == HID_KEY_SCROLLLOCK)
        {
            d->is_scroll_ = !d->is_scroll_;
            d->kbd_leds_ ^= 0x04U;
            d->has_led_dirty_ = true;
            continue;
        }
        kbd__hid_emit_key(code, mod, d->is_caps_, d->is_numlock_);
        if (is_hid_repeatable(code))
            newly_pressed = code;
    }
    for (int i = 0; i < 6; i++)
        d->kbd_prev_keys_[i] = report[2 + i];
    if (newly_pressed != 0)
    {
        d->kbd_rep_key_ = newly_pressed;
        d->kbd_rep_mod_ = mod;
        d->kbd_rep_next_us_ = tsc__fetch_us() + HID_REPEAT_DELAY_US;
    }
    else if (d->kbd_rep_key_ != 0)
    {
        bool is_still_down = false;
        for (int i = 2; i < 8; i++)
        {
            if (report[i] == d->kbd_rep_key_)
            {
                is_still_down = true;
                break;
            }
        }
        if (!is_still_down)
            d->kbd_rep_key_ = 0;
        else
            d->kbd_rep_mod_ = mod;
    }
}
void usb_hid__on_xfer(struct xhci_usb_dev *d, u8 cc, u32 residual)
{
    if (!d || !d->is_kbd_)
        return;
    if (cc == XHCI_CC_SUCCESS || cc == XHCI_CC_SHORT_PKT)
    {
        d->kbd_err_cnt_ = 0;
        if (residual == 0)
            usb_hid__process_report(d, d->kbd_buf_);
        usb_hid__rearm(d);
        return;
    }
    if (cc == XHCI_CC_STALL)
    {
        d->kbd_needs_reset_ = true;
        return;
    }
    if (d->kbd_err_cnt_ < 3U)
    {
        d->kbd_err_cnt_++;
        usb_hid__rearm(d);
    }
}
void usb_hid__poll_housekeeping(struct xhci_ctrl *c)
{
    if (!c)
        return;
    u64 now = tsc__fetch_us();
    for (int i = 0; i < XHCI_MAX_DEVS; i++)
    {
        u8 emit_key = 0;
        u8 emit_mod = 0;
        bool is_caps = false;
        bool is_num = false;
        irq_flags_t flags;
        spin_lock_irqsave(&c->lock_, &flags);
        struct xhci_usb_dev *d = &c->devs_[i];
        if (!d->is_used_ || !d->is_kbd_)
        {
            spin_unlock_irqrestore(&c->lock_, flags);
            continue;
        }
        if (d->kbd_needs_reset_)
        {
            d->kbd_needs_reset_ = false;
            if (xhci__reset_ep(c, d->slot_id_, d->kbd_dci_, &d->kbd_ring_))
                usb_hid__rearm(d);
        }
        if (d->kbd_rep_key_ != 0 && now >= d->kbd_rep_next_us_)
        {
            emit_key = d->kbd_rep_key_;
            emit_mod = d->kbd_rep_mod_;
            is_caps = d->is_caps_;
            is_num = d->is_numlock_;
            d->kbd_rep_next_us_ = now + HID_REPEAT_RATE_US;
        }
        if (d->has_led_dirty_)
        {
            d->has_led_dirty_ = false;
            u8 *led_dma = d->ctrl_dma_ + 512U;
            led_dma[0] = d->kbd_leds_;
            xhci__ctrl_xfer(d, 0x21U, 0x09U, 0x0200U, (u16)d->kbd_if_, 1U, led_dma, false);
        }
        spin_unlock_irqrestore(&c->lock_, flags);
        if (emit_key != 0)
            kbd__hid_emit_key(emit_key, emit_mod, is_caps, is_num);
    }
}
// locked: caller holds d->ctrl_->lock_ ->
bool usb_hid__attach(struct xhci_usb_dev *d, u8 if_num, u8 dci, u16 mps, u8 interval)
{
    struct xhci_ctrl *c = d->ctrl_;
    if (dci < 2U || dci > 31U || mps < 8U || mps > 1024U)
        return false;
    if (!xhci__ring_init(c, &d->kbd_ring_))
        return false;
    u8 *kbd_buf = (u8 *)xhci__alloc_dma(c, 1);
    if (!kbd_buf)
    {
        xhci__free_dma(d->kbd_ring_.trbs_, 1);
        d->kbd_ring_.trbs_ = 0;
        return false;
    }
    memset(d->in_ctx_, 0, 4096U);
    memcpy(d->in_ctx_ + c->csz_, d->out_ctx_, (usize)c->csz_);
    volatile u32 *icc = xhci__ctx_ptr(d->in_ctx_, 0, c->csz_);
    volatile u32 *slot_ctx = xhci__ctx_ptr(d->in_ctx_, 1, c->csz_);
    u8 cur_entries = (u8)((slot_ctx[0] >> 27) & 0x1FU);
    u8 max_dci = (dci > cur_entries) ? dci : cur_entries;
    icc[0] = 0;
    icc[1] = (1U << 0) | (1U << dci);
    slot_ctx[0] = (slot_ctx[0] & ~(0x1FU << 27)) | ((u32)max_dci << 27);
    u32 iv_exp = (d->speed_ >= USB_SPEED_HS) ? (u32)(interval > 0 ? interval - 1U : 3U) : 6U;
    if (iv_exp > 10U)
        iv_exp = 10U;
    xhci__setup_ep_ctx(xhci__ctx_ptr(d->in_ctx_, dci + 1, c->csz_), 7U, mps, iv_exp, (u64)d->kbd_ring_.trbs_, 8U);
    u64 trb = xhci__ring_push(&c->cmd_ring_, (u64)d->in_ctx_, 0, (XHCI_TRB_CFG_EP << 10) | ((u32)d->slot_id_ << 24));
    xhci__ring_db(c, 0, 0);
    if (!xhci__wait_evt(c, XHCI_TRB_CMD_EVT, d->slot_id_, 0, trb, 500000ULL, 0, 0))
    {
        xhci__free_dma(kbd_buf, 1);
        xhci__free_dma(d->kbd_ring_.trbs_, 1);
        d->kbd_ring_.trbs_ = 0;
        return false;
    }
    if (!xhci__ctrl_xfer(d, 0x21U, 0x0BU, 0U, (u16)if_num, 0U, 0, false))
    {
        xhci__free_dma(kbd_buf, 1);
        xhci__free_dma(d->kbd_ring_.trbs_, 1);
        d->kbd_ring_.trbs_ = 0;
        return false;
    }
    xhci__ctrl_xfer(d, 0x21U, 0x0AU, 0U, (u16)if_num, 0U, 0, false);
    d->is_kbd_ = true;
    d->kbd_if_ = if_num;
    d->kbd_dci_ = dci;
    d->kbd_mps_ = mps;
    d->kbd_buf_ = kbd_buf;
    d->is_numlock_ = true;
    d->kbd_leds_ = 0x01U;
    d->has_led_dirty_ = true;
    usb_hid__rearm(d);
    serial__puts("usb: hid keyboard enabled (slot #");
    serial__put_dec(d->slot_id_);
    serial__puts(", depth=");
    serial__put_dec(d->depth_);
    serial__puts(")\n");
    return true;
}

// end