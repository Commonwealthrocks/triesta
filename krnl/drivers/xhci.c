// xhci.c
// last updated: 14/12/2026
#include "xhci.h"
#include "blkdev.h"
#include "keyboard.h"
#include "pci.h"
#include "core/lock.h"
#include "core/serial.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "mm/pmm.h"
#include "mm/vmm.h"
#include "posix/errno.h"
#define XHCI_MAX_CTRLS 2
#define XHCI_MAX_DEVS 16
#define XHCI_RING_TRBS 256
#define XHCI_TRB_NORMAL 1U
#define XHCI_TRB_SETUP 2U
#define XHCI_TRB_DATA 3U
#define XHCI_TRB_STATUS 4U
#define XHCI_TRB_LINK 6U
#define XHCI_TRB_ENABLE_SLOT 9U
#define XHCI_TRB_ADDR_DEV 11U
#define XHCI_TRB_CFG_EP 12U
#define XHCI_TRB_EVAL_CTX 13U
#define XHCI_TRB_XFER_EVT 32U
#define XHCI_TRB_CMD_EVT 33U
struct xhci_trb
{
    volatile u64 param_;
    volatile u32 status_;
    volatile u32 ctrl_;
} __attribute__((packed));
struct xhci_erst_ent
{
    u64 base_;
    u32 size_;
    u32 rsvd_;
} __attribute__((packed));
struct xhci_ring
{
    struct xhci_trb *trbs_;
    u32 enq_;
    u8 pcs_;
};
struct xhci_ctrl;
struct xhci_usb_dev
{
    bool is_used_;
    bool is_kbd_;
    bool is_msc_;
    struct xhci_ctrl *ctrl_;
    u8 slot_id_;
    u8 port_;
    u8 speed_;
    u8 *out_ctx_;
    u8 *in_ctx_;
    struct xhci_ring ep0_ring_;
    u8 kbd_dci_;
    u8 kbd_mps_;
    struct xhci_ring kbd_ring_;
    u8 *kbd_buf_;
    u8 bulk_in_dci_;
    u8 bulk_out_dci_;
    u16 bulk_in_mps_;
    u16 bulk_out_mps_;
    struct xhci_ring bulk_in_ring_;
    struct xhci_ring bulk_out_ring_;
    u64 sectors_;
    u32 sect_sz_;
    u8 *msc_dma_;
    u32 cbw_tag_;
};
struct xhci_ctrl
{
    volatile u8 *cap_;
    volatile u8 *op_;
    volatile u8 *rt_;
    volatile u32 *db_;
    u32 csz_;
    u8 max_slots_;
    u8 max_ports_;
    u64 *dcbaa_;
    struct xhci_ring cmd_ring_;
    struct xhci_trb *evt_ring_;
    struct xhci_erst_ent *erst_;
    u32 evt_deq_;
    u8 evt_ccs_;
    smp_spinlock_t lock_;
    struct xhci_usb_dev devs_[XHCI_MAX_DEVS];
};
static struct xhci_ctrl xhci_ctrls__[XHCI_MAX_CTRLS];
static int xhci_ctrl_cnt__ = 0;
static int usb_blk_idx__ = 0;
static inline u32 xh_r32(volatile u8 *b, u32 off)
{
    return *(volatile u32 *)(b + off);
}
static inline void xh_w32(volatile u8 *b, u32 off, u32 v)
{
    *(volatile u32 *)(b + off) = v;
}
static inline void xh_w64(volatile u8 *b, u32 off, u64 v)
{
    *(volatile u32 *)(b + off) = (u32)(v & 0xFFFFFFFFU);
    *(volatile u32 *)(b + off + 4U) = (u32)(v >> 32);
}
static bool xh_ring_init(struct xhci_ring *r)
{
    struct xhci_trb *mem = (struct xhci_trb *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
    if (!mem)
        return false;
    memset(mem, 0, PAGE_SIZE);
    mem[XHCI_RING_TRBS - 1U].param_ = (u64)mem;
    mem[XHCI_RING_TRBS - 1U].ctrl_ = (XHCI_TRB_LINK << 10) | (1U << 1) | 1U;
    r->trbs_ = mem;
    r->enq_ = 0;
    r->pcs_ = 1;
    return true;
}
static u64 xh_ring_push(struct xhci_ring *r, u64 param, u32 status, u32 ctrl)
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
static inline void xh_ring_db(struct xhci_ctrl *c, u8 slot_id, u32 target)
{
    __asm__ __volatile__("mfence" ::: "memory");
    c->db_[slot_id] = target;
}
static void xh_kbd_rearm(struct xhci_usb_dev *d)
{
    if (!d || !d->is_kbd_ || !d->kbd_buf_)
        return;
    xh_ring_push(&d->kbd_ring_, (u64)d->kbd_buf_, 8U, (XHCI_TRB_NORMAL << 10) | (1U << 5));
    xh_ring_db(d->ctrl_, d->slot_id_, d->kbd_dci_);
}
static void xh_handle_evt(struct xhci_ctrl *c, const struct xhci_trb *ev)
{
    u32 type = (ev->ctrl_ >> 10) & 0x3FU;
    if (type != XHCI_TRB_XFER_EVT)
        return;
    u8 slot = (u8)((ev->ctrl_ >> 24) & 0xFFU);
    u8 ep_id = (u8)((ev->ctrl_ >> 16) & 0x1FU);
    u8 cc = (u8)((ev->status_ >> 24) & 0xFFU);
    for (int i = 0; i < XHCI_MAX_DEVS; i++)
    {
        struct xhci_usb_dev *d = &c->devs_[i];
        if (d->is_used_ && d->is_kbd_ && d->slot_id_ == slot && d->kbd_dci_ == ep_id)
        {
            if (cc == 1 || cc == 13)
                kbd__handle_hid_boot(d->kbd_buf_);
            xh_kbd_rearm(d);
            return;
        }
    }
}
static bool xh_pop_evt(struct xhci_ctrl *c, struct xhci_trb *out_ev)
{
    struct xhci_trb *ev = &c->evt_ring_[c->evt_deq_];
    if ((ev->ctrl_ & 1U) != (u32)c->evt_ccs_)
        return false;
    *out_ev = *ev;
    c->evt_deq_++;
    if (c->evt_deq_ >= XHCI_RING_TRBS)
    {
        c->evt_deq_ = 0;
        c->evt_ccs_ ^= 1U;
    }
    u64 erdp = (u64)&c->evt_ring_[c->evt_deq_];
    xh_w64(c->rt_, 0x38U, erdp | (1ULL << 3));
    return true;
}
// locked: caller holds c->lock_ ->
static bool xh_wait_evt(struct xhci_ctrl *c, u32 want_type, u8 want_slot, u8 want_ep, struct xhci_trb *out_ev)
{
    for (u32 spin = 0; spin < 2000000U; spin++)
    {
        struct xhci_trb ev;
        if (xh_pop_evt(c, &ev))
        {
            u32 type = (ev.ctrl_ >> 10) & 0x3FU;
            u8 slot = (u8)((ev.ctrl_ >> 24) & 0xFFU);
            u8 ep_id = (u8)((ev.ctrl_ >> 16) & 0x1FU);
            if (type == want_type &&
                (want_slot == 0 || slot == want_slot) &&
                (want_ep == 0 || ep_id == want_ep))
            {
                if (out_ev)
                    *out_ev = ev;
                u8 cc = (u8)((ev.status_ >> 24) & 0xFFU);
                return (cc == 1 || cc == 13);
            }
            xh_handle_evt(c, &ev);
            continue;
        }
        __asm__ __volatile__("pause");
    }
    return false;
}
static u8 xh_enable_slot(struct xhci_ctrl *c)
{
    xh_ring_push(&c->cmd_ring_, 0, 0, XHCI_TRB_ENABLE_SLOT << 10);
    xh_ring_db(c, 0, 0);
    struct xhci_trb ev;
    if (!xh_wait_evt(c, XHCI_TRB_CMD_EVT, 0, 0, &ev))
        return 0;
    return (u8)((ev.ctrl_ >> 24) & 0xFFU);
}
static volatile u32 *xh_ctx_ptr(u8 *base, int idx, u32 csz)
{
    return (volatile u32 *)(base + (u64)idx * csz);
}
static u16 xh_ep0_mps(u8 speed)
{
    if (speed == 2)
        return 8;
    if (speed == 3)
        return 64;
    if (speed >= 4)
        return 512;
    return 8;
}
static bool xh_ctrl_xfer(struct xhci_usb_dev *d, u8 req_type, u8 req, u16 val, u16 idx, u16 len, void *data, bool dir_in)
{
    u64 setup = ((u64)req_type) | ((u64)req << 8) | ((u64)val << 16) | ((u64)idx << 32) | ((u64)len << 48);
    u32 trt = (len == 0) ? 0U : (dir_in ? 3U : 2U);
    xh_ring_push(&d->ep0_ring_, setup, 8U, (XHCI_TRB_SETUP << 10) | (1U << 6) | (trt << 16));
    if (len > 0 && data)
    {
        u32 d_dir = dir_in ? (1U << 16) : 0U;
        xh_ring_push(&d->ep0_ring_, (u64)data, (u32)len, (XHCI_TRB_DATA << 10) | d_dir);
    }
    u32 st_dir = (len > 0 && dir_in) ? 0U : (1U << 16);
    xh_ring_push(&d->ep0_ring_, 0, 0, (XHCI_TRB_STATUS << 10) | st_dir | (1U << 5));
    xh_ring_db(d->ctrl_, d->slot_id_, 1);
    struct xhci_trb ev;
    return xh_wait_evt(d->ctrl_, XHCI_TRB_XFER_EVT, d->slot_id_, 1, &ev);
}
static bool xh_bulk_xfer(struct xhci_usb_dev *d, bool is_in, void *buf, u32 len)
{
    struct xhci_ring *r = is_in ? &d->bulk_in_ring_ : &d->bulk_out_ring_;
    u8 dci = is_in ? d->bulk_in_dci_ : d->bulk_out_dci_;
    u32 rem = len;
    u64 p = (u64)buf;
    while (rem > 0)
    {
        u32 chunk = rem;
        if (chunk > 32768U)
            chunk = 32768U;
        bool last = (rem == chunk);
        xh_ring_push(r, p, chunk, (XHCI_TRB_NORMAL << 10) | (last ? (1U << 5) : 0U));
        p += chunk;
        rem -= chunk;
    }
    if (len == 0)
        xh_ring_push(r, 0, 0, (XHCI_TRB_NORMAL << 10) | (1U << 5));
    xh_ring_db(d->ctrl_, d->slot_id_, dci);
    struct xhci_trb ev;
    return xh_wait_evt(d->ctrl_, XHCI_TRB_XFER_EVT, d->slot_id_, dci, &ev);
}
static u32 be32(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
}
static void put_be32(u8 *p, u32 v)
{
    p[0] = (u8)((v >> 24) & 0xFFU);
    p[1] = (u8)((v >> 16) & 0xFFU);
    p[2] = (u8)((v >> 8) & 0xFFU);
    p[3] = (u8)(v & 0xFFU);
}
// locked: caller holds d->ctrl_->lock_ ->
static int xh_msc_scsi(struct xhci_usb_dev *d, const u8 *cdb, u8 cdb_len, void *data, u32 data_len, bool is_in)
{
    u8 *cbw = d->msc_dma_;
    u8 *csw = d->msc_dma_ + 64U;
    memset(cbw, 0, 31);
    u32 tag = ++d->cbw_tag_;
    *(u32 *)(cbw + 0) = 0x43425355U;
    *(u32 *)(cbw + 4) = tag;
    *(u32 *)(cbw + 8) = data_len;
    cbw[12] = (data_len > 0 && is_in) ? 0x80U : 0x00U;
    cbw[13] = 0;
    cbw[14] = cdb_len;
    memcpy(cbw + 15, cdb, cdb_len);
    if (!xh_bulk_xfer(d, false, cbw, 31))
        return -err_io;
    if (data_len > 0 && data)
    {
        if (!xh_bulk_xfer(d, is_in, data, data_len))
            return -err_io;
    }
    memset(csw, 0xFF, 13);
    if (!xh_bulk_xfer(d, true, csw, 13))
        return -err_io;
    if (*(u32 *)(csw + 0) != 0x53425355U || *(u32 *)(csw + 4) != tag || csw[12] != 0)
        return -err_io;
    return 0;
}
static int usb__blk_read(void *ctx, u64 lba, u32 cnt, u8 *buf, bool is_contig)
{
    (void)is_contig;
    struct xhci_usb_dev *d = (struct xhci_usb_dev *)ctx;
    if (!d || !buf || lba + cnt < lba || lba + cnt > d->sectors_)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&d->ctrl_->lock_, &flags);
    u8 *io_buf = d->msc_dma_ + 4096U;
    u32 done = 0;
    while (done < cnt)
    {
        u32 chunk = cnt - done;
        if (chunk > 64U)
            chunk = 64U;
        u8 cdb[10];
        memset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x28U;
        put_be32(cdb + 2, (u32)(lba + done));
        cdb[7] = (u8)((chunk >> 8) & 0xFFU);
        cdb[8] = (u8)(chunk & 0xFFU);
        if (xh_msc_scsi(d, cdb, 10, io_buf, chunk * 512U, true) != 0)
        {
            spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
            return -err_io;
        }
        memcpy(buf + (usize)done * 512U, io_buf, (usize)chunk * 512U);
        done += chunk;
    }
    spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
    return 0;
}
static int usb__blk_write(void *ctx, u64 lba, u32 cnt, const u8 *buf, bool is_contig)
{
    (void)is_contig;
    struct xhci_usb_dev *d = (struct xhci_usb_dev *)ctx;
    if (!d || !buf || lba + cnt < lba || lba + cnt > d->sectors_)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&d->ctrl_->lock_, &flags);
    u8 *io_buf = d->msc_dma_ + 4096U;
    u32 done = 0;
    while (done < cnt)
    {
        u32 chunk = cnt - done;
        if (chunk > 64U)
            chunk = 64U;
        memcpy(io_buf, buf + (usize)done * 512U, (usize)chunk * 512U);
        u8 cdb[10];
        memset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x2AU;
        put_be32(cdb + 2, (u32)(lba + done));
        cdb[7] = (u8)((chunk >> 8) & 0xFFU);
        cdb[8] = (u8)(chunk & 0xFFU);
        if (xh_msc_scsi(d, cdb, 10, io_buf, chunk * 512U, false) != 0)
        {
            spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
            return -err_io;
        }
        done += chunk;
    }
    spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
    return 0;
}
static void usb__blk_flush(void *ctx)
{
    (void)ctx;
}
static void xh_setup_ep_ctx(volatile u32 *ep, u8 ep_type, u16 mps, u32 interval, u64 ring_phys, u16 avg_trb)
{
    ep[0] = (interval << 16);
    ep[1] = ((u32)mps << 16) | ((u32)ep_type << 3) | (3U << 1);
    ep[2] = (u32)(ring_phys & 0xFFFFFFF0U) | 1U;
    ep[3] = (u32)(ring_phys >> 32);
    ep[4] = (ep_type == 7U ? ((u32)mps << 16) : 0U) | (u32)avg_trb;
}
static void xh_probe_port(struct xhci_ctrl *c, u8 port)
{
    u32 port_off = 0x400U + (u32)(port - 1U) * 0x10U;
    u32 sc = xh_r32(c->op_, port_off);
    if (!(sc & 1U))
        return;
    if (!(sc & 2U))
    {
        u32 wr = (sc & ((1U << 9) | (7U << 5))) | (1U << 4);
        xh_w32(c->op_, port_off, wr);
        for (u32 spin = 0; spin < 200000U; spin++)
        {
            sc = xh_r32(c->op_, port_off);
            if ((sc & 2U) && !(sc & (1U << 4)))
                break;
            for (volatile int d = 0; d < 10; d++)
                __asm__ __volatile__("pause");
        }
        if (!(sc & 2U))
            return;
        xh_w32(c->op_, port_off, (sc & ~(1U << 4)) | (1U << 21) | (1U << 17));
    }
    u8 speed = (u8)((sc >> 10) & 0xFU);
    u8 slot_id = xh_enable_slot(c);
    if (!slot_id || slot_id > c->max_slots_)
        return;
    u8 *out_ctx = (u8 *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
    u8 *in_ctx = (u8 *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
    if (!out_ctx || !in_ctx)
        return;
    memset(out_ctx, 0, PAGE_SIZE);
    memset(in_ctx, 0, PAGE_SIZE);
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
        return;
    memset(d, 0, sizeof(*d));
    d->is_used_ = true;
    d->ctrl_ = c;
    d->slot_id_ = slot_id;
    d->port_ = port;
    d->speed_ = speed;
    d->out_ctx_ = out_ctx;
    d->in_ctx_ = in_ctx;
    if (!xh_ring_init(&d->ep0_ring_))
    {
        d->is_used_ = false;
        return;
    }
    c->dcbaa_[slot_id] = (u64)out_ctx;
    volatile u32 *icc = xh_ctx_ptr(in_ctx, 0, c->csz_);
    volatile u32 *slot_ctx = xh_ctx_ptr(in_ctx, 1, c->csz_);
    volatile u32 *ep0_ctx = xh_ctx_ptr(in_ctx, 2, c->csz_);
    icc[0] = 0;
    icc[1] = 0x3U;
    slot_ctx[0] = (1U << 27) | ((u32)speed << 20);
    slot_ctx[1] = ((u32)port << 16);
    u16 mps0 = xh_ep0_mps(speed);
    xh_setup_ep_ctx(ep0_ctx, 4U, mps0, 0U, (u64)d->ep0_ring_.trbs_, 8U);
    xh_ring_push(&c->cmd_ring_, (u64)in_ctx, 0, (XHCI_TRB_ADDR_DEV << 10) | ((u32)slot_id << 24));
    xh_ring_db(c, 0, 0);
    struct xhci_trb ev;
    if (!xh_wait_evt(c, XHCI_TRB_CMD_EVT, slot_id, 0, &ev))
    {
        d->is_used_ = false;
        return;
    }
    u8 *dma = (u8 *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
    if (!dma)
    {
        d->is_used_ = false;
        return;
    }
    memset(dma, 0, PAGE_SIZE);
    if (!xh_ctrl_xfer(d, 0x80, 6, 0x0100, 0, 18, dma, true))
    {
        d->is_used_ = false;
        return;
    }
    u16 dev_mps0 = (dma[7] >= 8U) ? (u16)dma[7] : mps0;
    if (speed >= 4)
        dev_mps0 = 512;
    if (dev_mps0 != mps0)
    {
        memset(in_ctx, 0, PAGE_SIZE);
        icc[1] = (1U << 1);
        ep0_ctx[1] = (ep0_ctx[1] & 0xFFFFU) | ((u32)dev_mps0 << 16);
        xh_ring_push(&c->cmd_ring_, (u64)in_ctx, 0, (XHCI_TRB_EVAL_CTX << 10) | ((u32)slot_id << 24));
        xh_ring_db(c, 0, 0);
        xh_wait_evt(c, XHCI_TRB_CMD_EVT, slot_id, 0, &ev);
    }
    if (!xh_ctrl_xfer(d, 0x80, 6, 0x0200, 0, 9, dma, true))
    {
        d->is_used_ = false;
        return;
    }
    u16 total_len = (u16)dma[2] | ((u16)dma[3] << 8);
    if (total_len > 512U)
        total_len = 512U;
    if (!xh_ctrl_xfer(d, 0x80, 6, 0x0200, 0, total_len, dma, true))
    {
        d->is_used_ = false;
        return;
    }
    u8 cfg_val = dma[5];
    if (!xh_ctrl_xfer(d, 0x00, 9, cfg_val, 0, 0, 0, false))
    {
        d->is_used_ = false;
        return;
    }
    u8 cur_cls = 0, cur_sub = 0, cur_pro = 0;
    u8 kbd_if = 0;
    u8 kbd_dci = 0;
    u8 kbd_iv = 10;
    u16 kbd_mps = 8;
    u8 bin_dci = 0, bout_dci = 0;
    u16 bin_mps = 64, bout_mps = 64;
    for (u16 pos = 0; pos + 2 <= total_len;)
    {
        u8 dlen = dma[pos];
        u8 dtype = dma[pos + 1];
        if (dlen < 2 || pos + dlen > total_len)
            break;
        if (dtype == 4 && dlen >= 9)
        {
            cur_cls = dma[pos + 5];
            cur_sub = dma[pos + 6];
            cur_pro = dma[pos + 7];
            if (cur_cls == 3 && cur_sub == 1 && cur_pro == 1)
                kbd_if = dma[pos + 2];
        }
        else if (dtype == 5 && dlen >= 7)
        {
            u8 addr = dma[pos + 2];
            u8 attr = dma[pos + 3] & 0x3U;
            u16 mps = (u16)dma[pos + 4] | ((u16)(dma[pos + 5] & 0x07U) << 8);
            u8 iv = dma[pos + 6];
            u8 dci = (u8)((addr & 0x0FU) * 2U + ((addr & 0x80U) ? 1U : 0U));
            if (cur_cls == 3 && cur_sub == 1 && cur_pro == 1 && attr == 3 && (addr & 0x80U) && !kbd_dci)
            {
                kbd_dci = dci;
                kbd_mps = mps ? mps : 8U;
                kbd_iv = iv ? iv : 10U;
            }
            else if (cur_cls == 8 && cur_sub == 6 && cur_pro == 0x50U && attr == 2)
            {
                if ((addr & 0x80U) && !bin_dci)
                {
                    bin_dci = dci;
                    bin_mps = mps ? mps : 512U;
                }
                else if (!(addr & 0x80U) && !bout_dci)
                {
                    bout_dci = dci;
                    bout_mps = mps ? mps : 512U;
                }
            }
        }
        pos = (u16)(pos + dlen);
    }
    if (kbd_dci && xh_ring_init(&d->kbd_ring_))
    {
        memset(in_ctx, 0, PAGE_SIZE);
        memcpy(in_ctx + c->csz_, out_ctx, c->csz_);
        icc[0] = 0;
        icc[1] = (1U << 0) | (1U << kbd_dci);
        slot_ctx[0] = (slot_ctx[0] & ~(0x1FU << 27)) | ((u32)kbd_dci << 27);
        u32 iv_exp = (speed >= 3) ? (u32)(kbd_iv > 0 ? kbd_iv - 1U : 3U) : 6U;
        if (iv_exp > 10U)
            iv_exp = 10U;
        xh_setup_ep_ctx(xh_ctx_ptr(in_ctx, kbd_dci + 1, c->csz_), 7U, kbd_mps, iv_exp, (u64)d->kbd_ring_.trbs_, 8U);
        xh_ring_push(&c->cmd_ring_, (u64)in_ctx, 0, (XHCI_TRB_CFG_EP << 10) | ((u32)slot_id << 24));
        xh_ring_db(c, 0, 0);
        if (xh_wait_evt(c, XHCI_TRB_CMD_EVT, slot_id, 0, &ev))
        {
            xh_ctrl_xfer(d, 0x21, 0x0B, 0, kbd_if, 0, 0, false);
            xh_ctrl_xfer(d, 0x21, 0x0A, 0, kbd_if, 0, 0, false);
            d->is_kbd_ = true;
            d->kbd_dci_ = kbd_dci;
            d->kbd_mps_ = (u8)kbd_mps;
            d->kbd_buf_ = dma;
            xh_kbd_rearm(d);
            serial__puts("usb: hid boot keyboard enabled (slot #");
            serial__put_dec(slot_id);
            serial__puts(")\n");
            return;
        }
    }
    if (bin_dci && bout_dci && xh_ring_init(&d->bulk_in_ring_) && xh_ring_init(&d->bulk_out_ring_))
    {
        u8 *msc_dma = (u8 *)pmm__malloc_pages_raw_flags(9, PMM_NO_RECLAIM);
        if (msc_dma)
        {
            u8 max_dci = (bin_dci > bout_dci) ? bin_dci : bout_dci;
            memset(in_ctx, 0, PAGE_SIZE);
            memcpy(in_ctx + c->csz_, out_ctx, c->csz_);
            icc[0] = 0;
            icc[1] = (1U << 0) | (1U << bin_dci) | (1U << bout_dci);
            slot_ctx[0] = (slot_ctx[0] & ~(0x1FU << 27)) | ((u32)max_dci << 27);
            xh_setup_ep_ctx(xh_ctx_ptr(in_ctx, bin_dci + 1, c->csz_), 6U, bin_mps, 0U, (u64)d->bulk_in_ring_.trbs_, 512U);
            xh_setup_ep_ctx(xh_ctx_ptr(in_ctx, bout_dci + 1, c->csz_), 2U, bout_mps, 0U, (u64)d->bulk_out_ring_.trbs_, 512U);
            xh_ring_push(&c->cmd_ring_, (u64)in_ctx, 0, (XHCI_TRB_CFG_EP << 10) | ((u32)slot_id << 24));
            xh_ring_db(c, 0, 0);
            if (xh_wait_evt(c, XHCI_TRB_CMD_EVT, slot_id, 0, &ev))
            {
                d->is_msc_ = true;
                d->bulk_in_dci_ = bin_dci;
                d->bulk_out_dci_ = bout_dci;
                d->bulk_in_mps_ = bin_mps;
                d->bulk_out_mps_ = bout_mps;
                d->msc_dma_ = msc_dma;
                d->sect_sz_ = 512U;
                u8 cdb[10];
                memset(cdb, 0, sizeof(cdb));
                cdb[0] = 0x12U;
                cdb[4] = 36U;
                xh_msc_scsi(d, cdb, 6, msc_dma + 4096U, 36, true);
                for (int t = 0; t < 4; t++)
                {
                    memset(cdb, 0, sizeof(cdb));
                    cdb[0] = 0x00U;
                    if (xh_msc_scsi(d, cdb, 6, 0, 0, true) == 0)
                        break;
                    memset(cdb, 0, sizeof(cdb));
                    cdb[0] = 0x03U;
                    cdb[4] = 18U;
                    xh_msc_scsi(d, cdb, 6, msc_dma + 4096U, 18, true);
                }
                memset(cdb, 0, sizeof(cdb));
                cdb[0] = 0x25U;
                if (xh_msc_scsi(d, cdb, 10, msc_dma + 4096U, 8, true) == 0)
                {
                    u32 last_lba = be32(msc_dma + 4096U);
                    u32 blksz = be32(msc_dma + 4100U);
                    d->sectors_ = (u64)last_lba + 1ULL;
                    d->sect_sz_ = blksz ? blksz : 512U;
                    if (d->sectors_ > 0 && d->sect_sz_ == 512U)
                    {
                        char uname[8] = {'u', 's', 'b', (char)('0' + (usb_blk_idx__++ % 10)), '\0', 0, 0, 0};
                        smp__unlock(&c->lock_);
                        blk__register(-1, uname, "usb-xhci", d->sectors_, 512, usb__blk_read, usb__blk_write, usb__blk_flush, d);
                        smp__lock(&c->lock_);
                    }
                }
            }
        }
    }
}
static void xhci__irq_fn(void *ctx)
{
    struct xhci_ctrl *c = (struct xhci_ctrl *)ctx;
    if (!c || !c->op_ || !c->rt_)
        return;
    u32 sts = xh_r32(c->op_, 0x04U);
    u32 iman = xh_r32(c->rt_, 0x20U);
    if (!(sts & (1U << 3)) && !(iman & 1U))
        return;
    if (sts & (1U << 3))
        xh_w32(c->op_, 0x04U, 1U << 3);
    xh_w32(c->rt_, 0x20U, iman | 1U);
    xhci__poll();
}
void xhci__init_dev(u8 bus, u8 slot, u8 func)
{
    if (xhci_ctrl_cnt__ >= XHCI_MAX_CTRLS)
        return;
    u64 bar0 = 0;
    bool is_io = false;
    if (!pci__fetch_bar(bus, slot, func, 0, &bar0, &is_io) || is_io || !bar0)
        return;
    pci__enable_bus_master(bus, slot, func);
    volatile u8 *mmio = (volatile u8 *)vmm__map_mmio(bar0, 0x10000ULL);
    if (!mmio)
        return;
    struct xhci_ctrl *c = &xhci_ctrls__[xhci_ctrl_cnt__];
    memset(c, 0, sizeof(*c));
    c->lock_ = SMP_SPINLOCK_INIT;
    c->cap_ = mmio;
    u8 caplen = mmio[0];
    u32 hcs1 = xh_r32(mmio, 0x04U);
    u32 hcs2 = xh_r32(mmio, 0x08U);
    u32 hcc1 = xh_r32(mmio, 0x10U);
    u32 dboff = xh_r32(mmio, 0x14U) & ~0x3U;
    u32 rtsoff = xh_r32(mmio, 0x18U) & ~0x1FU;
    if (caplen < 0x20U || (u32)caplen + 0x40U > 0x10000U ||
        dboff < (u32)caplen || dboff + 64U > 0x10000U ||
        rtsoff < (u32)caplen || rtsoff + 0x40U > 0x10000U)
        return;
    c->op_ = mmio + caplen;
    c->db_ = (volatile u32 *)(mmio + dboff);
    c->rt_ = mmio + rtsoff;
    c->csz_ = (hcc1 & (1U << 2)) ? 64U : 32U;
    c->max_slots_ = (u8)(hcs1 & 0xFFU);
    if (c->max_slots_ > XHCI_MAX_DEVS)
        c->max_slots_ = XHCI_MAX_DEVS;
    c->max_ports_ = (u8)((hcs1 >> 24) & 0xFFU);
    u32 xecp = ((hcc1 >> 16) & 0xFFFFU) * 4U;
    for (int hop = 0; xecp != 0 && hop < 256; hop++)
    {
        if (xecp + 4U > 0x10000U)
            break;
        u32 cap = xh_r32(mmio, xecp);
        if ((cap & 0xFFU) == 1U && (cap & (1U << 16)))
        {
            xh_w32(mmio, xecp, cap | (1U << 24));
            for (u32 spin = 0; spin < 200000U; spin++)
            {
                if (!(xh_r32(mmio, xecp) & (1U << 16)))
                    break;
                __asm__ __volatile__("pause");
            }
        }
        u32 nxt = ((cap >> 8) & 0xFFU) * 4U;
        if (!nxt)
            break;
        xecp += nxt;
    }
    xh_w32(c->op_, 0x00U, xh_r32(c->op_, 0x00U) & ~1U);
    for (u32 spin = 0; spin < 200000U; spin++)
    {
        if (xh_r32(c->op_, 0x04U) & 1U)
            break;
        __asm__ __volatile__("pause");
    }
    xh_w32(c->op_, 0x00U, xh_r32(c->op_, 0x00U) | (1U << 1));
    for (u32 spin = 0; spin < 500000U; spin++)
    {
        if (!(xh_r32(c->op_, 0x00U) & (1U << 1)) && !(xh_r32(c->op_, 0x04U) & (1U << 11)))
            break;
        __asm__ __volatile__("pause");
    }
    u64 *dcbaa = (u64 *)pmm__malloc_page();
    struct xhci_trb *evt = (struct xhci_trb *)pmm__malloc_page();
    struct xhci_erst_ent *erst = (struct xhci_erst_ent *)pmm__malloc_page();
    if (!dcbaa || !evt || !erst || !xh_ring_init(&c->cmd_ring_))
        return;
    memset(dcbaa, 0, PAGE_SIZE);
    memset(evt, 0, PAGE_SIZE);
    memset(erst, 0, PAGE_SIZE);
    u32 max_sp = (((hcs2 >> 21) & 0x1FU) << 5) | ((hcs2 >> 27) & 0x1FU);
    if (max_sp > 0 && max_sp <= 512U)
    {
        u64 *sp_arr = (u64 *)pmm__malloc_page();
        if (sp_arr)
        {
            for (u32 i = 0; i < max_sp; i++)
            {
                u8 *pg = (u8 *)pmm__malloc_page();
                if (pg)
                {
                    memset(pg, 0, PAGE_SIZE);
                    sp_arr[i] = (u64)pg;
                }
            }
            dcbaa[0] = (u64)sp_arr;
        }
    }
    c->dcbaa_ = dcbaa;
    c->evt_ring_ = evt;
    c->erst_ = erst;
    c->evt_deq_ = 0;
    c->evt_ccs_ = 1;
    erst[0].base_ = (u64)evt;
    erst[0].size_ = XHCI_RING_TRBS;
    xh_w32(c->op_, 0x38U, c->max_slots_);
    xh_w64(c->op_, 0x30U, (u64)dcbaa);
    xh_w64(c->op_, 0x18U, (u64)c->cmd_ring_.trbs_ | 1ULL);
    xh_w32(c->rt_, 0x28U, 1U);
    xh_w64(c->rt_, 0x38U, (u64)evt | (1ULL << 3));
    xh_w64(c->rt_, 0x30U, (u64)erst);
    xh_w32(c->rt_, 0x20U, 2U);
    xh_w32(c->op_, 0x00U, 1U | (1U << 2));
    irq_flags_t flags;
    spin_lock_irqsave(&c->lock_, &flags);
    for (u8 p = 1; p <= c->max_ports_; p++)
        xh_probe_port(c, p);
    spin_unlock_irqrestore(&c->lock_, flags);
    xhci_ctrl_cnt__++;
    u8 vec = 0;
    bool is_msi = false;
    if (pci__setup_irq(bus, slot, func, xhci__irq_fn, c, &vec, &is_msi))
    {
        serial__puts(is_msi ? "xhci: enabled MSI IRQ vector " : "xhci: enabled IOAPIC IRQ vector ");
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
        int limit = 16;
        while (limit-- > 0 && xh_pop_evt(c, &ev))
            xh_handle_evt(c, &ev);
        smp__unlock(&c->lock_);
        irq_restore(flags);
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
            s->sectors_ = c->devs_[di].sectors_;
            s->sect_sz_ = c->devs_[di].sect_sz_;
        }
    }
    return count;
}

// end