// usb_msc.c
// last updated: 21/12/2026
#include "drivers/usb/usb_internal.h"
#include "arch/tsc.h"
#include "core/serial.h"
#include "drivers/blkdev.h"
#include "dlib/string.h"
#include "posix/errno.h"
static int usb_blk_idx__ = 0;
static u32 msc__be32(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
}
static u64 msc__be64(const u8 *p)
{
    return ((u64)msc__be32(p) << 32) | (u64)msc__be32(p + 4);
}
static void msc__put_be32(u8 *p, u32 v)
{
    p[0] = (u8)((v >> 24) & 0xFFU);
    p[1] = (u8)((v >> 16) & 0xFFU);
    p[2] = (u8)((v >> 8) & 0xFFU);
    p[3] = (u8)(v & 0xFFU);
}
static void msc__put_be64(u8 *p, u64 v)
{
    msc__put_be32(p, (u32)(v >> 32));
    msc__put_be32(p + 4, (u32)(v & 0xFFFFFFFFU));
}
// locked: caller holds d->ctrl_->lock_ ->
static void msc__clear_ep_halt(struct xhci_usb_dev *d, bool is_in)
{
    u8 dci = is_in ? d->bulk_in_dci_ : d->bulk_out_dci_;
    u8 ep = is_in ? d->bulk_in_ep_ : d->bulk_out_ep_;
    struct xhci_ring *r = is_in ? &d->bulk_in_ring_ : &d->bulk_out_ring_;
    xhci__reset_ep(d->ctrl_, d->slot_id_, dci, r);
    xhci__ctrl_xfer(d, 0x02U, 0x01U, 0U, (u16)ep, 0U, 0, false);
}
// locked: caller holds d->ctrl_->lock_ ->
static void msc__bot_reset(struct xhci_usb_dev *d)
{
    xhci__ctrl_xfer(d, 0x21U, 0xFFU, 0U, (u16)d->msc_if_, 0U, 0, false);
    tsc__delay_ms(5ULL);
    msc__clear_ep_halt(d, true);
    msc__clear_ep_halt(d, false);
}
// locked: caller holds d->ctrl_->lock_ ->
static int msc__scsi_once(struct xhci_usb_dev *d, const u8 *cdb, u8 cdb_len, void *data, u32 data_len, bool is_in, bool is_exact, u8 *out_status)
{
    u8 *cbw = d->msc_dma_;
    u8 *csw = d->msc_dma_ + 64U;
    memset(cbw, 0, 31);
    u32 tag = ++d->cbw_tag_;
    *(u32 *)(cbw + 0) = 0x43425355U;
    *(u32 *)(cbw + 4) = tag;
    *(u32 *)(cbw + 8) = data_len;
    cbw[12] = (data_len > 0 && is_in) ? 0x80U : 0x00U;
    cbw[13] = d->msc_lun_;
    cbw[14] = cdb_len;
    memcpy(cbw + 15, cdb, cdb_len);
    u8 cc = 0;
    u32 actual = 0;
    if (!xhci__bulk_xfer(d, false, cbw, 31U, &cc, &actual) || actual != 31U)
    {
        msc__bot_reset(d);
        return -err_io;
    }
    u32 data_actual = 0;
    if (data_len > 0 && data)
    {
        if (!xhci__bulk_xfer(d, is_in, data, data_len, &cc, &data_actual))
        {
            if (cc == XHCI_CC_STALL)
                msc__clear_ep_halt(d, is_in);
            else
            {
                msc__bot_reset(d);
                return -err_io;
            }
        }
    }
    memset(csw, 0xFF, 13);
    u32 csw_actual = 0;
    if (!xhci__bulk_xfer(d, true, csw, 13U, &cc, &csw_actual))
    {
        if (cc == XHCI_CC_STALL)
        {
            msc__clear_ep_halt(d, true);
            memset(csw, 0xFF, 13);
            if (!xhci__bulk_xfer(d, true, csw, 13U, &cc, &csw_actual))
            {
                msc__bot_reset(d);
                return -err_io;
            }
        }
        else
        {
            msc__bot_reset(d);
            return -err_io;
        }
    }
    if (csw_actual != 13U || *(u32 *)(csw + 0) != 0x53425355U || *(u32 *)(csw + 4) != tag)
    {
        msc__bot_reset(d);
        return -err_io;
    }
    u32 residue = *(u32 *)(csw + 8);
    if (out_status)
        *out_status = csw[12];
    if (csw[12] == 2U || residue > data_len)
    {
        msc__bot_reset(d);
        return -err_io;
    }
    if (csw[12] != 0U)
        return -err_io;
    if (is_exact && (residue != 0 || data_actual != data_len))
        return -err_io;
    return 0;
}
// locked: caller holds d->ctrl_->lock_ ->
static int msc__scsi(struct xhci_usb_dev *d, const u8 *cdb, u8 cdb_len, void *data, u32 data_len, bool is_in, bool is_exact)
{
    for (int tries = 0; tries < 2; tries++)
    {
        u8 csw_st = 0;
        if (msc__scsi_once(d, cdb, cdb_len, data, data_len, is_in, is_exact, &csw_st) == 0)
            return 0;
        if (csw_st == 1U && cdb[0] != 0x03U)
        {
            u8 sense_cdb[6] = {0x03U, 0, 0, 0, 18U, 0};
            msc__scsi_once(d, sense_cdb, 6U, d->msc_dma_ + 128U, 18U, true, false, 0);
        }
    }
    return -err_io;
}
// locked: caller holds d->ctrl_->lock_ ->
static int msc__rw_native(struct xhci_usb_dev *d, bool is_write, u64 lba_blk, u32 n_blks, u8 *io_buf)
{
    u32 bytes = n_blks * d->sect_sz_;
    if (lba_blk > 0xFFFFFFFFULL || n_blks > 0xFFFFU || lba_blk + (u64)n_blks > 0xFFFFFFFFULL)
    {
        u8 cdb16[16];
        memset(cdb16, 0, sizeof(cdb16));
        cdb16[0] = is_write ? 0x8AU : 0x88U;
        msc__put_be64(cdb16 + 2, lba_blk);
        msc__put_be32(cdb16 + 10, n_blks);
        return msc__scsi(d, cdb16, 16U, io_buf, bytes, !is_write, true);
    }
    u8 cdb10[10];
    memset(cdb10, 0, sizeof(cdb10));
    cdb10[0] = is_write ? 0x2AU : 0x28U;
    msc__put_be32(cdb10 + 2, (u32)lba_blk);
    cdb10[7] = (u8)((n_blks >> 8) & 0xFFU);
    cdb10[8] = (u8)(n_blks & 0xFFU);
    return msc__scsi(d, cdb10, 10U, io_buf, bytes, !is_write, true);
}
static int usb__blk_read(void *ctx, u64 lba, u32 cnt, u8 *buf, bool is_contig)
{
    (void)is_contig;
    struct xhci_usb_dev *d = (struct xhci_usb_dev *)ctx;
    if (!d || !d->ctrl_ || !buf)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&d->ctrl_->lock_, &flags);
    if (!d->is_used_ || !d->is_msc_ || !d->msc_dma_ ||
        lba + (u64)cnt < lba || lba + (u64)cnt > d->sectors_512_)
    {
        spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
        return -err_io;
    }
    u8 *io_buf = d->msc_dma_ + 4096U;
    if (d->sect_sz_ == 512U)
    {
        u32 done = 0;
        while (done < cnt)
        {
            u32 chunk = cnt - done;
            if (chunk > 64U)
                chunk = 64U;
            if (msc__rw_native(d, false, lba + done, chunk, io_buf) != 0)
            {
                spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
                return -err_io;
            }
            memcpy(buf + (usize)done * 512U, io_buf, (usize)chunk * 512U);
            done += chunk;
        }
    }
    else
    {
        u32 spb = d->sect_sz_ / 512U;
        u32 done = 0;
        while (done < cnt)
        {
            u64 dev_blk = (lba + done) / spb;
            u32 sec_in = (u32)((lba + done) % spb);
            if (msc__rw_native(d, false, dev_blk, 1U, io_buf) != 0)
            {
                spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
                return -err_io;
            }
            u32 take = spb - sec_in;
            if (take > cnt - done)
                take = cnt - done;
            memcpy(buf + (usize)done * 512U, io_buf + (usize)sec_in * 512U, (usize)take * 512U);
            done += take;
        }
    }
    spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
    return 0;
}
static int usb__blk_write(void *ctx, u64 lba, u32 cnt, const u8 *buf, bool is_contig)
{
    (void)is_contig;
    struct xhci_usb_dev *d = (struct xhci_usb_dev *)ctx;
    if (!d || !d->ctrl_ || !buf)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&d->ctrl_->lock_, &flags);
    if (!d->is_used_ || !d->is_msc_ || !d->msc_dma_ || lba + (u64)cnt < lba || lba + (u64)cnt > d->sectors_512_)
    {
        spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
        return -err_io;
    }
    u8 *io_buf = d->msc_dma_ + 4096U;
    if (d->sect_sz_ == 512U)
    {
        u32 done = 0;
        while (done < cnt)
        {
            u32 chunk = cnt - done;
            if (chunk > 64U)
                chunk = 64U;
            memcpy(io_buf, buf + (usize)done * 512U, (usize)chunk * 512U);
            if (msc__rw_native(d, true, lba + done, chunk, io_buf) != 0)
            {
                spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
                return -err_io;
            }
            done += chunk;
        }
    }
    else
    {
        u32 spb = d->sect_sz_ / 512U;
        u32 done = 0;
        while (done < cnt)
        {
            u64 dev_blk = (lba + done) / spb;
            u32 sec_in = (u32)((lba + done) % spb);
            u32 take = spb - sec_in;
            if (take > cnt - done)
                take = cnt - done;
            if (sec_in != 0 || take < spb)
            {
                if (msc__rw_native(d, false, dev_blk, 1U, io_buf) != 0)
                {
                    spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
                    return -err_io;
                }
            }
            memcpy(io_buf + (usize)sec_in * 512U, buf + (usize)done * 512U, (usize)take * 512U);
            if (msc__rw_native(d, true, dev_blk, 1U, io_buf) != 0)
            {
                spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
                return -err_io;
            }
            done += take;
        }
    }
    spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
    return 0;
}
static void usb__blk_flush(void *ctx)
{
    struct xhci_usb_dev *d = (struct xhci_usb_dev *)ctx;
    if (!d || !d->ctrl_)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&d->ctrl_->lock_, &flags);
    if (!d->is_used_ || !d->is_msc_ || !d->msc_dma_)
    {
        spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
        return;
    }
    u8 cdb[10];
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = 0x35U;
    msc__scsi_once(d, cdb, 10U, 0, 0U, false, false, 0);
    spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
}
void usb_msc__detach(struct xhci_usb_dev *d)
{
    if (!d || !d->ctrl_)
        return;
    d->gen_++;
    d->is_msc_ = false;
    if (d->blk_drive_ >= 0)
    {
        struct xhci_ctrl *c = d->ctrl_;
        if (c->deferred_unreg_cnt_ < XHCI_MAX_DEVS)
            c->deferred_unreg_[c->deferred_unreg_cnt_++] = d->blk_drive_;
        d->blk_drive_ = -1;
    }
}
static void usb_msc__cleanup_allocs(struct xhci_usb_dev *d)
{
    d->is_msc_ = false;
    if (d->msc_dma_)
    {
        xhci__free_dma(d->msc_dma_, 9);
        d->msc_dma_ = 0;
    }
    if (d->bulk_in_ring_.trbs_)
    {
        xhci__free_dma(d->bulk_in_ring_.trbs_, 1);
        d->bulk_in_ring_.trbs_ = 0;
    }
    if (d->bulk_out_ring_.trbs_)
    {
        xhci__free_dma(d->bulk_out_ring_.trbs_, 1);
        d->bulk_out_ring_.trbs_ = 0;
    }
}
static void usb_msc__fmt_name(int idx, char *out, usize cap)
{
    usize pos = 0;
    if (pos + 3 < cap)
    {
        out[pos++] = 'u';
        out[pos++] = 's';
        out[pos++] = 'b';
    }
    char digs[12];
    int nd = 0;
    int v = idx;
    do
    {
        digs[nd++] = (char)('0' + (v % 10));
        v /= 10;
    } while (v > 0 && nd < 10);
    while (nd > 0 && pos + 1 < cap)
        out[pos++] = digs[--nd];
    out[pos] = '\0';
}
// locked: caller holds d->ctrl_->lock_ ->
bool usb_msc__attach(struct xhci_usb_dev *d, u8 if_num, u8 in_ep, u8 in_dci, u16 in_mps, u8 out_ep, u8 out_dci, u16 out_mps)
{
    struct xhci_ctrl *c = d->ctrl_;
    if (in_dci < 2U || in_dci > 31U || out_dci < 2U || out_dci > 31U || in_dci == out_dci)
        return false;
    if (!xhci__ring_init(c, &d->bulk_in_ring_) || !xhci__ring_init(c, &d->bulk_out_ring_))
    {
        xhci__free_dma(d->bulk_in_ring_.trbs_, 1);
        xhci__free_dma(d->bulk_out_ring_.trbs_, 1);
        d->bulk_in_ring_.trbs_ = 0;
        d->bulk_out_ring_.trbs_ = 0;
        return false;
    }
    u8 *msc_dma = (u8 *)xhci__alloc_dma(c, 9);
    if (!msc_dma)
    {
        xhci__free_dma(d->bulk_in_ring_.trbs_, 1);
        xhci__free_dma(d->bulk_out_ring_.trbs_, 1);
        d->bulk_in_ring_.trbs_ = 0;
        d->bulk_out_ring_.trbs_ = 0;
        return false;
    }
    memset(d->in_ctx_, 0, 4096U);
    memcpy(d->in_ctx_ + c->csz_, d->out_ctx_, (usize)c->csz_);
    volatile u32 *icc = xhci__ctx_ptr(d->in_ctx_, 0, c->csz_);
    volatile u32 *slot_ctx = xhci__ctx_ptr(d->in_ctx_, 1, c->csz_);
    u8 max_dci = (in_dci > out_dci) ? in_dci : out_dci;
    u8 cur_entries = (u8)((slot_ctx[0] >> 27) & 0x1FU);
    if (cur_entries > max_dci)
        max_dci = cur_entries;
    icc[0] = 0;
    icc[1] = (1U << 0) | (1U << in_dci) | (1U << out_dci);
    slot_ctx[0] = (slot_ctx[0] & ~(0x1FU << 27)) | ((u32)max_dci << 27);
    xhci__setup_ep_ctx(xhci__ctx_ptr(d->in_ctx_, in_dci + 1, c->csz_), 6U, in_mps, 0U, (u64)d->bulk_in_ring_.trbs_, 512U);
    xhci__setup_ep_ctx(xhci__ctx_ptr(d->in_ctx_, out_dci + 1, c->csz_), 2U, out_mps, 0U, (u64)d->bulk_out_ring_.trbs_, 512U);
    u64 trb = xhci__ring_push(&c->cmd_ring_, (u64)d->in_ctx_, 0, (XHCI_TRB_CFG_EP << 10) | ((u32)d->slot_id_ << 24));
    xhci__ring_db(c, 0, 0);
    if (!xhci__wait_evt(c, XHCI_TRB_CMD_EVT, d->slot_id_, 0, trb, 500000ULL, 0, 0))
    {
        xhci__free_dma(msc_dma, 9);
        xhci__free_dma(d->bulk_in_ring_.trbs_, 1);
        xhci__free_dma(d->bulk_out_ring_.trbs_, 1);
        d->bulk_in_ring_.trbs_ = 0;
        d->bulk_out_ring_.trbs_ = 0;
        return false;
    }
    d->is_msc_ = true;
    d->msc_if_ = if_num;
    d->msc_lun_ = 0U;
    d->bulk_in_ep_ = in_ep;
    d->bulk_out_ep_ = out_ep;
    d->bulk_in_dci_ = in_dci;
    d->bulk_out_dci_ = out_dci;
    d->bulk_in_mps_ = in_mps;
    d->bulk_out_mps_ = out_mps;
    d->msc_dma_ = msc_dma;
    d->sect_sz_ = 512U;
    u8 *lun_buf = d->ctrl_dma_ + 256U;
    lun_buf[0] = 0;
    xhci__ctrl_xfer(d, 0xA1U, 0xFEU, 0U, (u16)if_num, 1U, lun_buf, true);
    u8 cdb[16];
    memset(cdb, 0, sizeof(cdb));
    memset(msc_dma + 4096U, 0, 64U);
    cdb[0] = 0x12U;
    cdb[4] = 36U;
    msc__scsi(d, cdb, 6U, msc_dma + 4096U, 36U, true, false);
    for (int t = 0; t < 6; t++)
    {
        memset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x00U;
        if (msc__scsi(d, cdb, 6U, 0, 0U, true, false) == 0)
            break;
        tsc__delay_ms(20ULL);
    }
    memset(cdb, 0, sizeof(cdb));
    memset(msc_dma + 4096U, 0, 32U);
    cdb[0] = 0x25U;
    if (msc__scsi(d, cdb, 10U, msc_dma + 4096U, 8U, true, true) != 0)
    {
        usb_msc__cleanup_allocs(d);
        return false;
    }
    u32 last_lba32 = msc__be32(msc_dma + 4096U);
    u32 blksz = msc__be32(msc_dma + 4100U);
    u64 last_lba = (u64)last_lba32;
    if (last_lba32 == 0xFFFFFFFFU)
    {
        memset(cdb, 0, sizeof(cdb));
        memset(msc_dma + 4096U, 0, 32U);
        cdb[0] = 0x9EU;
        cdb[1] = 0x10U;
        cdb[13] = 32U;
        if (msc__scsi(d, cdb, 16U, msc_dma + 4096U, 32U, true, true) == 0)
        {
            last_lba = msc__be64(msc_dma + 4096U);
            blksz = msc__be32(msc_dma + 4104U);
        }
    }
    if ((blksz != 512U && blksz != 4096U) || last_lba >= 0xFFFFFFFFFFFFFFFEULL)
    {
        usb_msc__cleanup_allocs(d);
        return false;
    }
    u64 sectors = last_lba + 1ULL;
    u64 mult = (u64)(blksz / 512U);
    if (sectors == 0 || sectors > (0xFFFFFFFFFFFFFFFFULL / mult))
    {
        usb_msc__cleanup_allocs(d);
        return false;
    }
    d->sectors_ = sectors;
    d->sect_sz_ = blksz;
    d->sectors_512_ = sectors * mult;
    u32 saved_gen = ++d->gen_;
    u64 reg_sects = d->sectors_512_;
    char uname[16];
    usb_msc__fmt_name(usb_blk_idx__++, uname, sizeof(uname));
    smp__unlock(&c->lock_);
    int drv = blk__register(-1, uname, "usb-xhci", reg_sects, 512U, usb__blk_read, usb__blk_write, usb__blk_flush, d);
    smp__lock(&c->lock_);
    if (!d->is_used_ || !d->is_msc_ || d->gen_ != saved_gen)
    {
        if (drv >= 0 && c->deferred_unreg_cnt_ < XHCI_MAX_DEVS)
            c->deferred_unreg_[c->deferred_unreg_cnt_++] = drv;
        return false;
    }
    if (drv < 0)
    {
        usb_msc__cleanup_allocs(d);
        return false;
    }
    d->blk_drive_ = drv;
    serial__puts("usb: mass storage BOT ready (");
    serial__puts(uname);
    serial__puts(", sects=");
    serial__put_dec(d->sectors_512_);
    serial__puts(", bsz=");
    serial__put_dec(d->sect_sz_);
    serial__puts(")\n");
    return true;
}

// end