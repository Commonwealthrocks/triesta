// xhci.c
// last updated: 21/12/2026
#include "drivers/usb/usb_internal.h"
#include "arch/tsc.h"
#include "core/serial.h"
#include "drivers/blkdev.h"
#include "drivers/pci.h"
#include "dlib/string.h"
#include "mm/pmm.h"
#include "mm/vmm.h"
static struct xhci_ctrl xhci_ctrls__[XHCI_MAX_CTRLS];
static int xhci_ctrl_cnt__ = 0;
void *xhci__alloc_dma(struct xhci_ctrl *c, int pages)
{
    if (pages <= 0)
        return 0;
    if (c && !c->has_ac64_)
        return pmm__malloc_dma32_flags(pages, PMM_NO_RECLAIM);
    return pmm__malloc_pages_flags(pages, PMM_NO_RECLAIM);
}
void xhci__free_dma(void *ptr, int pages)
{
    if (!ptr || pages <= 0)
        return;
    pmm__mfree_pages(ptr, pages);
}
void xhci__flush_deferred_unreg(struct xhci_ctrl *c)
{
    if (!c)
        return;
    int list[XHCI_MAX_DEVS];
    int cnt = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&c->lock_, &flags);
    cnt = c->deferred_unreg_cnt_;
    for (int i = 0; i < cnt && i < XHCI_MAX_DEVS; i++)
        list[i] = c->deferred_unreg_[i];
    c->deferred_unreg_cnt_ = 0;
    spin_unlock_irqrestore(&c->lock_, flags);
    for (int i = 0; i < cnt && i < XHCI_MAX_DEVS; i++)
    {
        if (list[i] >= 0)
            blk__unregister(list[i]);
    }
}
bool xhci__ring_init(struct xhci_ctrl *c, struct xhci_ring *r)
{
    struct xhci_trb *mem = (struct xhci_trb *)xhci__alloc_dma(c, 1);
    if (!mem)
        return false;
    mem[XHCI_RING_TRBS - 1U].param_ = (u64)mem;
    mem[XHCI_RING_TRBS - 1U].ctrl_ = (XHCI_TRB_LINK << 10) | (1U << 1) | 1U;
    r->trbs_ = mem;
    r->enq_ = 0;
    r->pcs_ = 1;
    return true;
}
u64 xhci__ring_push(struct xhci_ring *r, u64 param, u32 status, u32 ctrl)
{
    u32 idx = r->enq_;
    u64 phys = (u64)&r->trbs_[idx];
    r->trbs_[idx].param_ = param;
    r->trbs_[idx].status_ = status;
    __asm__ __volatile__("mfence" ::: "memory");
    r->trbs_[idx].ctrl_ = (ctrl & ~1U) | (u32)r->pcs_;
    idx++;
    if (idx >= XHCI_RING_TRBS - 1U)
    {
        r->trbs_[XHCI_RING_TRBS - 1U].ctrl_ = (XHCI_TRB_LINK << 10) | (1U << 1) | (u32)r->pcs_;
        r->enq_ = 0;
        r->pcs_ ^= 1U;
    }
    else
    {
        r->enq_ = idx;
    }
    return phys;
}
void xhci__ring_db(struct xhci_ctrl *c, u8 slot_id, u32 target)
{
    if (!c || !c->db_ || slot_id > c->max_slots_)
        return;
    __asm__ __volatile__("mfence" ::: "memory");
    c->db_[slot_id] = target;
}
static inline u32 xhci__portsc_rw_preserve(u32 sc)
{
    // preserve pp, pls, pic, wake; never write 1 to rw1cs bits
    return sc & ((1U << 9) | (0xFU << 5) | (3U << 14) | (7U << 25));
}
static void xhci__handle_evt(struct xhci_ctrl *c, const struct xhci_trb *ev)
{
    u32 type = (ev->ctrl_ >> 10) & 0x3FU;
    if (type == XHCI_TRB_PORT_EVT)
    {
        u8 port = (u8)((ev->param_ >> 24) & 0xFFU);
        if (port >= 1U && port <= c->max_ports_)
        {
            u32 idx = (u32)(port - 1U);
            __atomic_fetch_or(&c->hotplug_mask_[idx >> 6], 1ULL << (idx & 63U), __ATOMIC_RELEASE);
        }
        return;
    }
    if (type != XHCI_TRB_XFER_EVT)
        return;
    u8 slot = (u8)((ev->ctrl_ >> 24) & 0xFFU);
    u8 ep_id = (u8)((ev->ctrl_ >> 16) & 0x1FU);
    u8 cc = (u8)((ev->status_ >> 24) & 0xFFU);
    u32 residual = ev->status_ & 0xFFFFFFU;
    for (int i = 0; i < XHCI_MAX_DEVS; i++)
    {
        struct xhci_usb_dev *d = &c->devs_[i];
        if (d->is_used_ && d->is_kbd_ && d->slot_id_ == slot && d->kbd_dci_ == ep_id)
        {
            usb_hid__on_xfer(d, cc, residual);
            return;
        }
    }
}
static bool xhci__pop_evt(struct xhci_ctrl *c, struct xhci_trb *out_ev)
{
    struct xhci_trb *ev = &c->evt_ring_[c->evt_deq_];
    if ((ev->ctrl_ & 1U) != (u32)c->evt_ccs_)
        return false;
    __asm__ __volatile__("lfence" ::: "memory");
    *out_ev = *ev;
    c->evt_deq_++;
    if (c->evt_deq_ >= XHCI_RING_TRBS)
    {
        c->evt_deq_ = 0;
        c->evt_ccs_ ^= 1U;
    }
    u64 erdp = (u64)&c->evt_ring_[c->evt_deq_];
    xhci__w64(c->rt_, 0x38U, erdp | (1ULL << 3));
    return true;
}
// locked: caller holds c->lock_ ->
bool xhci__wait_evt(struct xhci_ctrl *c, u32 want_type, u8 want_slot, u8 want_ep, u64 want_trb, u64 timeout_us, struct xhci_trb *out_ev, u8 *out_cc)
{
    u64 start = tsc__fetch_us();
    while ((tsc__fetch_us() - start) < timeout_us)
    {
        struct xhci_trb ev;
        if (xhci__pop_evt(c, &ev))
        {
            u32 type = (ev.ctrl_ >> 10) & 0x3FU;
            u8 slot = (u8)((ev.ctrl_ >> 24) & 0xFFU);
            u8 ep_id = (u8)((ev.ctrl_ >> 16) & 0x1FU);
            bool is_trb_ok = (want_trb == 0) || (ev.param_ == want_trb);
            if (type == want_type && is_trb_ok &&
                (want_slot == 0 || slot == want_slot) &&
                (want_ep == 0 || ep_id == want_ep))
            {
                if (out_ev)
                    *out_ev = ev;
                u8 cc = (u8)((ev.status_ >> 24) & 0xFFU);
                if (out_cc)
                    *out_cc = cc;
                return (cc == XHCI_CC_SUCCESS || cc == XHCI_CC_SHORT_PKT);
            }
            xhci__handle_evt(c, &ev);
            continue;
        }
        __asm__ __volatile__("pause");
    }
    if (out_cc)
        *out_cc = 0;
    return false;
}
u8 xhci__enable_slot(struct xhci_ctrl *c)
{
    u64 trb = xhci__ring_push(&c->cmd_ring_, 0, 0, XHCI_TRB_ENABLE_SLOT << 10);
    xhci__ring_db(c, 0, 0);
    struct xhci_trb ev;
    if (!xhci__wait_evt(c, XHCI_TRB_CMD_EVT, 0, 0, trb, 500000ULL, &ev, 0))
        return 0;
    return (u8)((ev.ctrl_ >> 24) & 0xFFU);
}
void xhci__disable_slot(struct xhci_ctrl *c, u8 slot_id)
{
    if (!c || slot_id == 0 || slot_id > c->max_slots_)
        return;
    u64 trb = xhci__ring_push(&c->cmd_ring_, 0, 0, (XHCI_TRB_DISABLE_SLOT << 10) | ((u32)slot_id << 24));
    xhci__ring_db(c, 0, 0);
    xhci__wait_evt(c, XHCI_TRB_CMD_EVT, slot_id, 0, trb, 200000ULL, 0, 0);
    c->dcbaa_[slot_id] = 0;
}
bool xhci__reset_ep(struct xhci_ctrl *c, u8 slot_id, u8 dci, struct xhci_ring *r)
{
    if (!c || !r || !r->trbs_ || slot_id == 0 || slot_id > c->max_slots_ || dci == 0)
        return false;
    u64 trb1 = xhci__ring_push(&c->cmd_ring_, 0, 0, (XHCI_TRB_RESET_EP << 10) | ((u32)dci << 16) | ((u32)slot_id << 24));
    xhci__ring_db(c, 0, 0);
    if (!xhci__wait_evt(c, XHCI_TRB_CMD_EVT, slot_id, 0, trb1, 500000ULL, 0, 0))
        return false;
    u64 deq = (u64)&r->trbs_[r->enq_] | (u64)r->pcs_;
    u64 trb2 = xhci__ring_push(&c->cmd_ring_, deq, 0, (XHCI_TRB_SET_TR_DEQ << 10) | ((u32)dci << 16) | ((u32)slot_id << 24));
    xhci__ring_db(c, 0, 0);
    return xhci__wait_evt(c, XHCI_TRB_CMD_EVT, slot_id, 0, trb2, 500000ULL, 0, 0);
}
bool xhci__stop_ep(struct xhci_ctrl *c, u8 slot_id, u8 dci, struct xhci_ring *r)
{
    if (!c || !r || !r->trbs_ || slot_id == 0 || slot_id > c->max_slots_ || dci == 0)
        return false;
    u64 trb1 = xhci__ring_push(&c->cmd_ring_, 0, 0, (XHCI_TRB_STOP_EP << 10) | ((u32)dci << 16) | ((u32)slot_id << 24));
    xhci__ring_db(c, 0, 0);
    xhci__wait_evt(c, XHCI_TRB_CMD_EVT, slot_id, 0, trb1, 500000ULL, 0, 0);
    u64 deq = (u64)&r->trbs_[r->enq_] | (u64)r->pcs_;
    u64 trb2 = xhci__ring_push(&c->cmd_ring_, deq, 0, (XHCI_TRB_SET_TR_DEQ << 10) | ((u32)dci << 16) | ((u32)slot_id << 24));
    xhci__ring_db(c, 0, 0);
    return xhci__wait_evt(c, XHCI_TRB_CMD_EVT, slot_id, 0, trb2, 500000ULL, 0, 0);
}
void xhci__setup_ep_ctx(volatile u32 *ep, u8 ep_type, u16 mps, u32 interval, u64 ring_phys, u16 avg_trb)
{
    ep[0] = (interval << 16);
    ep[1] = ((u32)mps << 16) | ((u32)ep_type << 3) | (3U << 1);
    ep[2] = (u32)(ring_phys & 0xFFFFFFF0U) | 1U;
    ep[3] = (u32)(ring_phys >> 32);
    ep[4] = (ep_type == 7U ? ((u32)mps << 16) : 0U) | (u32)avg_trb;
}
bool xhci__ctrl_xfer(struct xhci_usb_dev *d, u8 req_type, u8 req, u16 val, u16 idx, u16 len, void *data, bool dir_in)
{
    u64 setup = ((u64)req_type) | ((u64)req << 8) | ((u64)val << 16) | ((u64)idx << 32) | ((u64)len << 48);
    u32 trt = (len == 0) ? 0U : (dir_in ? 3U : 2U);
    xhci__ring_push(&d->ep0_ring_, setup, 8U, (XHCI_TRB_SETUP << 10) | (1U << 6) | (trt << 16));
    if (len > 0 && data)
    {
        u32 d_dir = dir_in ? (1U << 16) : 0U;
        xhci__ring_push(&d->ep0_ring_, (u64)data, (u32)len, (XHCI_TRB_DATA << 10) | d_dir);
    }
    u32 st_dir = (len > 0 && dir_in) ? 0U : (1U << 16);
    u64 st_trb = xhci__ring_push(&d->ep0_ring_, 0, 0, (XHCI_TRB_STATUS << 10) | st_dir | (1U << 5));
    xhci__ring_db(d->ctrl_, d->slot_id_, 1U);
    u8 cc = 0;
    if (xhci__wait_evt(d->ctrl_, XHCI_TRB_XFER_EVT, d->slot_id_, 1U, st_trb, 1000000ULL, 0, &cc))
        return true;
    if (cc == XHCI_CC_STALL)
        xhci__reset_ep(d->ctrl_, d->slot_id_, 1U, &d->ep0_ring_);
    else if (cc == 0)
        xhci__stop_ep(d->ctrl_, d->slot_id_, 1U, &d->ep0_ring_);
    return false;
}
bool xhci__bulk_xfer(struct xhci_usb_dev *d, bool is_in, void *buf, u32 len, u8 *out_cc, u32 *out_actual)
{
    struct xhci_ring *r = is_in ? &d->bulk_in_ring_ : &d->bulk_out_ring_;
    u8 dci = is_in ? d->bulk_in_dci_ : d->bulk_out_dci_;
    u32 rem = len;
    u64 p = (u64)buf;
    u64 trb_addrs[16];
    u32 trb_lens[16];
    int trb_cnt = 0;
    u64 last_trb = 0;
    while (rem > 0)
    {
        u32 bdy_cap = 0x10000U - (u32)(p & 0xFFFFU);
        u32 chunk = rem;
        if (chunk > 32768U)
            chunk = 32768U;
        if (chunk > bdy_cap)
            chunk = bdy_cap;
        bool is_last = (rem == chunk);
        u32 flags = is_last ? (1U << 5) : ((1U << 4) | (1U << 2));
        last_trb = xhci__ring_push(r, p, chunk, (XHCI_TRB_NORMAL << 10) | flags);
        if (trb_cnt < 16)
        {
            trb_addrs[trb_cnt] = last_trb;
            trb_lens[trb_cnt] = chunk;
            trb_cnt++;
        }
        p += chunk;
        rem -= chunk;
    }
    if (len == 0)
    {
        last_trb = xhci__ring_push(r, 0, 0, (XHCI_TRB_NORMAL << 10) | (1U << 5));
        trb_addrs[0] = last_trb;
        trb_lens[0] = 0;
        trb_cnt = 1;
    }
    xhci__ring_db(d->ctrl_, d->slot_id_, dci);
    struct xhci_trb ev;
    memset(&ev, 0, sizeof(ev));
    u8 cc = 0;
    u64 match_trb = (trb_cnt <= 1) ? last_trb : 0ULL;
    bool ok = xhci__wait_evt(d->ctrl_, XHCI_TRB_XFER_EVT, d->slot_id_, dci, match_trb, 2000000ULL, &ev, &cc);
    if (out_cc)
        *out_cc = cc;
    if (!ok && cc == 0)
        xhci__stop_ep(d->ctrl_, d->slot_id_, dci, r);
    u32 actual = 0;
    if (ok)
    {
        u32 residual = ev.status_ & 0xFFFFFFU;
        if (trb_cnt <= 1 || ev.param_ == last_trb)
        {
            actual = (residual <= len) ? (len - residual) : 0U;
        }
        else
        {
            u32 done = 0;
            for (int k = 0; k < trb_cnt; k++)
            {
                if (trb_addrs[k] == ev.param_)
                {
                    if (residual <= trb_lens[k])
                        done += (trb_lens[k] - residual);
                    break;
                }
                done += trb_lens[k];
            }
            actual = done;
            // drain trailing IOC event on last_trb if controller emits one
            struct xhci_trb ev2;
            xhci__wait_evt(d->ctrl_, XHCI_TRB_XFER_EVT, d->slot_id_, dci, last_trb, 50000ULL, &ev2, 0);
        }
    }
    if (out_actual)
        *out_actual = actual;
    return ok;
}
bool xhci__reset_root_port(struct xhci_ctrl *c, u8 port, u8 *out_speed)
{
    if (!c || port == 0 || port > c->max_ports_)
        return false;
    u32 port_off = 0x400U + (u32)(port - 1U) * 0x10U;
    u32 sc = xhci__r32(c->op_, port_off);
    if (sc == 0xFFFFFFFFU || !(sc & 1U))
        return false;
    if (!(sc & (1U << 9)))
    {
        xhci__w32(c->op_, port_off, xhci__portsc_rw_preserve(sc) | (1U << 9));
        tsc__delay_ms(20ULL);
        sc = xhci__r32(c->op_, port_off);
        if (sc == 0xFFFFFFFFU || !(sc & 1U))
            return false;
    }
    if (!(sc & 2U))
    {
        u8 cur_spd = (u8)((sc >> 10) & 0xFU);
        u32 reset_bit = (cur_spd >= 4U) ? (1U << 31) : (1U << 4);
        u32 wr = xhci__portsc_rw_preserve(sc) | reset_bit;
        xhci__w32(c->op_, port_off, wr);
        u64 start = tsc__fetch_us();
        while ((tsc__fetch_us() - start) < 250000ULL)
        {
            sc = xhci__r32(c->op_, port_off);
            if (sc == 0xFFFFFFFFU)
                return false;
            if ((sc & 2U) && !(sc & (1U << 4)))
                break;
            tsc__delay_us(200ULL);
        }
        if (!(sc & 2U) && reset_bit == (1U << 31))
        {
            xhci__w32(c->op_, port_off, xhci__portsc_rw_preserve(sc) | (1U << 4));
            start = tsc__fetch_us();
            while ((tsc__fetch_us() - start) < 250000ULL)
            {
                sc = xhci__r32(c->op_, port_off);
                if (sc == 0xFFFFFFFFU)
                    return false;
                if ((sc & 2U) && !(sc & (1U << 4)))
                    break;
                tsc__delay_us(200ULL);
            }
        }
        if (!(sc & 1U) || !(sc & 2U))
            return false;
        u32 clr = xhci__portsc_rw_preserve(sc) | (1U << 21) | (1U << 19) | (1U << 17);
        xhci__w32(c->op_, port_off, clr);
        tsc__delay_ms(10ULL);
        sc = xhci__r32(c->op_, port_off);
        if (sc == 0xFFFFFFFFU || !(sc & 1U))
            return false;
    }
    if (out_speed)
        *out_speed = (u8)((sc >> 10) & 0xFU);
    return (sc & 2U) != 0;
}
static void xhci__irq_fn(void *ctx)
{
    struct xhci_ctrl *c = (struct xhci_ctrl *)ctx;
    if (!c || !c->op_ || !c->rt_)
        return;
    irq_flags_t flags = irq_save();
    if (!smp__trylock(&c->lock_))
    {
        irq_restore(flags);
        return;
    }
    u32 sts = xhci__r32(c->op_, 0x04U);
    u32 iman = xhci__r32(c->rt_, 0x20U);
    if ((sts & (1U << 3)) || (iman & 1U))
    {
        if (sts & (1U << 3))
            xhci__w32(c->op_, 0x04U, 1U << 3);
        xhci__w32(c->rt_, 0x20U, iman | 1U);
        struct xhci_trb ev;
        int limit = 32;
        while (limit-- > 0 && xhci__pop_evt(c, &ev))
            xhci__handle_evt(c, &ev);
    }
    smp__unlock(&c->lock_);
    irq_restore(flags);
}
static void xhci__bios_handoff(volatile u8 *mmio, u64 bar_sz, u32 hcc1)
{
    u32 xecp = ((hcc1 >> 16) & 0xFFFFU) * 4U;
    for (int hop = 0; xecp != 0 && hop < 256; hop++)
    {
        if ((u64)xecp + 8ULL > bar_sz)
            break;
        u32 cap = xhci__r32(mmio, xecp);
        if ((cap & 0xFFU) == 1U)
        {
            xhci__w32(mmio, xecp, cap | (1U << 24));
            if (cap & (1U << 16))
            {
                u64 start = tsc__fetch_us();
                while ((tsc__fetch_us() - start) < 1000000ULL)
                {
                    if (!(xhci__r32(mmio, xecp) & (1U << 16)))
                        break;
                    tsc__delay_us(500ULL);
                }
                u32 cur = xhci__r32(mmio, xecp);
                if (cur & (1U << 16))
                    xhci__w32(mmio, xecp, (cur & ~(1U << 16)) | (1U << 24));
            }
            u32 ctl = xhci__r32(mmio, xecp + 4U);
            ctl = (ctl & 0x000E0000U) | 0xE0000000U;
            xhci__w32(mmio, xecp + 4U, ctl);
        }
        u32 nxt = ((cap >> 8) & 0xFFU) * 4U;
        if (!nxt)
            break;
        xecp += nxt;
    }
}
void xhci__init_dev(u8 bus, u8 slot, u8 func)
{
    if (xhci_ctrl_cnt__ >= XHCI_MAX_CTRLS)
        return;
    u64 bar0 = 0;
    u64 bar_sz = 0;
    bool is_io = false;
    if (!pci__fetch_bar_size(bus, slot, func, 0, &bar0, &bar_sz, &is_io) || is_io || !bar0 || bar_sz < 0x1000ULL)
        return;
    if (bar_sz > 0x400000ULL)
        bar_sz = 0x400000ULL;
    pci__enable_bus_master(bus, slot, func);
    volatile u8 *mmio = (volatile u8 *)vmm__map_mmio(bar0, bar_sz);
    if (!mmio)
        return;
    struct xhci_ctrl *c = &xhci_ctrls__[xhci_ctrl_cnt__];
    memset(c, 0, sizeof(*c));
    c->lock_ = SMP_SPINLOCK_INIT;
    c->cap_ = mmio;
    c->bar_sz_ = bar_sz;
    u8 caplen = mmio[0];
    u32 hcs1 = xhci__r32(mmio, 0x04U);
    u32 hcs2 = xhci__r32(mmio, 0x08U);
    u32 hcc1 = xhci__r32(mmio, 0x10U);
    u32 dboff = xhci__r32(mmio, 0x14U) & ~0x3U;
    u32 rtsoff = xhci__r32(mmio, 0x18U) & ~0x1FU;
    c->max_slots_ = (u8)(hcs1 & 0xFFU);
    if (c->max_slots_ > XHCI_MAX_DEVS)
        c->max_slots_ = XHCI_MAX_DEVS;
    c->max_ports_ = (u8)((hcs1 >> 24) & 0xFFU);
    if (caplen < 0x20U || c->max_slots_ == 0 || c->max_ports_ == 0 || (u64)caplen + 0x400ULL + (u64)c->max_ports_ * 0x10ULL > bar_sz || dboff < (u32)caplen || (u64)dboff + ((u64)c->max_slots_ + 1ULL) * 4ULL > bar_sz || rtsoff < (u32)caplen || (u64)rtsoff + 0x40ULL > bar_sz)
        return;
    c->op_ = mmio + caplen;
    c->db_ = (volatile u32 *)(mmio + dboff);
    c->rt_ = mmio + rtsoff;
    c->csz_ = (hcc1 & (1U << 2)) ? 64U : 32U;
    c->has_ac64_ = (hcc1 & 1U) != 0;
    if (!(xhci__r32(c->op_, 0x08U) & 1U))
        return;
    xhci__bios_handoff(mmio, bar_sz, hcc1);
    xhci__w32(c->op_, 0x00U, xhci__r32(c->op_, 0x00U) & ~1U);
    u64 start = tsc__fetch_us();
    bool is_halted = false;
    while ((tsc__fetch_us() - start) < 500000ULL)
    {
        if (xhci__r32(c->op_, 0x04U) & 1U)
        {
            is_halted = true;
            break;
        }
        tsc__delay_us(100ULL);
    }
    if (!is_halted)
        return;
    xhci__w32(c->op_, 0x00U, xhci__r32(c->op_, 0x00U) | (1U << 1));
    start = tsc__fetch_us();
    bool is_reset = false;
    while ((tsc__fetch_us() - start) < 1000000ULL)
    {
        if (!(xhci__r32(c->op_, 0x00U) & (1U << 1)) && !(xhci__r32(c->op_, 0x04U) & (1U << 11)))
        {
            is_reset = true;
            break;
        }
        tsc__delay_us(200ULL);
    }
    if (!is_reset)
        return;
    u64 *dcbaa = (u64 *)xhci__alloc_dma(c, 1);
    struct xhci_trb *evt = (struct xhci_trb *)xhci__alloc_dma(c, 1);
    struct xhci_erst_ent *erst = (struct xhci_erst_ent *)xhci__alloc_dma(c, 1);
    if (!dcbaa || !evt || !erst || !xhci__ring_init(c, &c->cmd_ring_))
    {
        xhci__free_dma(dcbaa, 1);
        xhci__free_dma(evt, 1);
        xhci__free_dma(erst, 1);
        xhci__free_dma(c->cmd_ring_.trbs_, 1);
        return;
    }
    u32 max_sp = (((hcs2 >> 21) & 0x1FU) << 5) | ((hcs2 >> 27) & 0x1FU);
    if (max_sp > 0)
    {
        int sp_arr_pages = (int)(((u64)max_sp * 8ULL + 4095ULL) / 4096ULL);
        u64 *sp_arr = (u64 *)xhci__alloc_dma(c, sp_arr_pages);
        if (!sp_arr)
        {
            xhci__free_dma(dcbaa, 1);
            xhci__free_dma(evt, 1);
            xhci__free_dma(erst, 1);
            xhci__free_dma(c->cmd_ring_.trbs_, 1);
            return;
        }
        for (u32 i = 0; i < max_sp; i++)
        {
            u8 *pg = (u8 *)xhci__alloc_dma(c, 1);
            if (!pg)
            {
                for (u32 k = 0; k < i; k++)
                    xhci__free_dma((void *)sp_arr[k], 1);
                xhci__free_dma(sp_arr, sp_arr_pages);
                xhci__free_dma(dcbaa, 1);
                xhci__free_dma(evt, 1);
                xhci__free_dma(erst, 1);
                xhci__free_dma(c->cmd_ring_.trbs_, 1);
                return;
            }
            sp_arr[i] = (u64)pg;
        }
        dcbaa[0] = (u64)sp_arr;
    }
    c->dcbaa_ = dcbaa;
    c->evt_ring_ = evt;
    c->erst_ = erst;
    c->evt_deq_ = 0;
    c->evt_ccs_ = 1;
    erst[0].base_ = (u64)evt;
    erst[0].size_ = XHCI_RING_TRBS;
    xhci__w32(c->op_, 0x38U, c->max_slots_);
    xhci__w64(c->op_, 0x30U, (u64)dcbaa);
    xhci__w64(c->op_, 0x18U, (u64)c->cmd_ring_.trbs_ | 1ULL);
    xhci__w32(c->rt_, 0x28U, 1U);
    xhci__w64(c->rt_, 0x38U, (u64)evt | (1ULL << 3));
    xhci__w64(c->rt_, 0x30U, (u64)erst);
    xhci__w32(c->rt_, 0x20U, 2U);
    xhci__w32(c->op_, 0x00U, 1U | (1U << 2));
    serial__puts("xhci: controller ready (ports=");
    serial__put_dec(c->max_ports_);
    serial__puts(", slots=");
    serial__put_dec(c->max_slots_);
    serial__puts(c->has_ac64_ ? ", 64-bit DMA)\n" : ", 32-bit DMA)\n");
    irq_flags_t flags;
    spin_lock_irqsave(&c->lock_, &flags);
    for (u8 p = 1; p <= c->max_ports_; p++)
    {
        u8 spd = 0;
        if (xhci__reset_root_port(c, p, &spd))
            usb__attach_device(c, p, p, spd, 0U, 0U, 0U, 0U, 0U);
    }
    spin_unlock_irqrestore(&c->lock_, flags);
    xhci__flush_deferred_unreg(c);
    xhci_ctrl_cnt__++;
    u8 vec = 0;
    bool is_msi = false;
    if (pci__setup_irq(bus, slot, func, xhci__irq_fn, c, &vec, &is_msi))
    {
        serial__puts(is_msi ? "xhci: enabled MSI / MSI-X IRQ vector " : "xhci: enabled IOAPIC IRQ vector ");
        serial__put_dec(vec);
        serial__puts("\n");
    }
}
void xhci__poll(void)
{
    for (int i = 0; i < xhci_ctrl_cnt__; i++)
    {
        struct xhci_ctrl *c = &xhci_ctrls__[i];
        irq_flags_t flags = irq_save();
        if (!smp__trylock(&c->lock_))
        {
            irq_restore(flags);
            continue;
        }
        struct xhci_trb ev;
        int limit = 32;
        while (limit-- > 0 && xhci__pop_evt(c, &ev))
            xhci__handle_evt(c, &ev);
        smp__unlock(&c->lock_);
        irq_restore(flags);
    }
}
void xhci__poll_hotplug(void)
{
    for (int i = 0; i < xhci_ctrl_cnt__; i++)
    {
        struct xhci_ctrl *c = &xhci_ctrls__[i];
        usb_hid__poll_housekeeping(c);
        u64 masks[4];
        u64 any_mask = 0;
        for (int w = 0; w < 4; w++)
        {
            masks[w] = __atomic_exchange_n(&c->hotplug_mask_[w], 0ULL, __ATOMIC_ACQ_REL);
            any_mask |= masks[w];
        }
        if (any_mask != 0)
        {
            irq_flags_t flags;
            spin_lock_irqsave(&c->lock_, &flags);
            for (u32 p = 1U; p <= (u32)c->max_ports_; p++)
            {
                u32 idx = p - 1U;
                if (!(masks[idx >> 6] & (1ULL << (idx & 63U))))
                    continue;
                u32 port_off = 0x400U + idx * 0x10U;
                u32 sc = xhci__r32(c->op_, port_off);
                u32 clr = xhci__portsc_rw_preserve(sc) | (1U << 17) | (1U << 18) | (1U << 21);
                xhci__w32(c->op_, port_off, clr);
                if (sc & 1U)
                {
                    bool has_dev = false;
                    for (int k = 0; k < XHCI_MAX_DEVS; k++)
                    {
                        if (c->devs_[k].is_used_ && c->devs_[k].depth_ == 0 && c->devs_[k].root_port_ == (u8)p)
                        {
                            has_dev = true;
                            break;
                        }
                    }
                    if (!has_dev)
                    {
                        u8 spd = 0;
                        if (xhci__reset_root_port(c, (u8)p, &spd))
                            usb__attach_device(c, (u8)p, (u8)p, spd, 0U, 0U, 0U, 0U, 0U);
                    }
                }
                else
                {
                    usb__detach_port(c, (u8)p, 0U, (u8)p);
                }
            }
            spin_unlock_irqrestore(&c->lock_, flags);
            xhci__flush_deferred_unreg(c);
        }
        usb_hub__poll_ports(c);
    }
}
int xhci__fetch_info(int *out_ctrl_cnt, struct xhci_dev_summary *out_devs, int max_devs)
{
    if (out_ctrl_cnt)
        *out_ctrl_cnt = xhci_ctrl_cnt__;
    if (!out_devs || max_devs <= 0)
        return 0;
    int count = 0;
    for (int ci = 0; ci < xhci_ctrl_cnt__ && count < max_devs; ci++)
    {
        struct xhci_ctrl *c = &xhci_ctrls__[ci];
        for (int di = 0; di < XHCI_MAX_DEVS && count < max_devs; di++)
        {
            if (!c->devs_[di].is_used_)
                continue;
            struct xhci_dev_summary *s = &out_devs[count++];
            s->ctrl_idx_ = (u8)ci;
            s->slot_id_ = c->devs_[di].slot_id_;
            s->port_ = c->devs_[di].port_;
            s->speed_ = c->devs_[di].speed_;
            s->is_kbd_ = c->devs_[di].is_kbd_;
            s->is_msc_ = c->devs_[di].is_msc_;
            s->is_hub_ = c->devs_[di].is_hub_;
            s->sectors_ = c->devs_[di].sectors_;
            s->sect_sz_ = c->devs_[di].sect_sz_;
        }
    }
    return count;
}

// end