// usb_msc.c
// last updated: 15/12/2026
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
static int msc__scsi_once(struct xhci_usb_dev *d, const u8 *cdb, u8 cdb_len, void *data, u32 data_len, bool is_in, u8 *out_status)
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
    if (!xhci__bulk_xfer(d, false, cbw, 31U, &cc))
    {
        msc__bot_reset(d);
        return -err_io;
    }
    if (data_len > 0 && data)
    {
        if (!xhci__bulk_xfer(d, is_in, data, data_len, &cc))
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
    if (!xhci__bulk_xfer(d, true, csw, 13U, &cc))
    {
        if (cc == XHCI_CC_STALL)
        {
            msc__clear_ep_halt(d, true);
            memset(csw, 0xFF, 13);
            if (!xhci__bulk_xfer(d, true, csw, 13U, &cc))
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
    if (*(u32 *)(csw + 0) != 0x53425355U || *(u32 *)(csw + 4) != tag)
    {
        msc__bot_reset(d);
        return -err_io;
    }
    if (out_status)
        *out_status = csw[12];
    if (csw[12] == 2U)
    {
        msc__bot_reset(d);
        return -err_io;
    }
    return (csw[12] == 0U) ? 0 : -err_io;
}
// locked: caller holds d->ctrl_->lock_ ->
static int msc__scsi(struct xhci_usb_dev *d, const u8 *cdb, u8 cdb_len, void *data, u32 data_len, bool is_in)
{
    for (int tries = 0; tries < 2; tries++)
    {
        u8 csw_st = 0;
        if (msc__scsi_once(d, cdb, cdb_len, data, data_len, is_in, &csw_st) == 0)
            return 0;
        if (csw_st == 1U && cdb[0] != 0x03U)
        {
            u8 sense_cdb[6] = {0x03U, 0, 0, 0, 18U, 0};
            msc__scsi_once(d, sense_cdb, 6U, d->msc_dma_ + 128U, 18U, true, 0);
        }
    }
    return -err_io;
}
static int usb__blk_read(void *ctx, u64 lba, u32 cnt, u8 *buf, bool is_contig)
{
    (void)is_contig;
    struct xhci_usb_dev *d = (struct xhci_usb_dev *)ctx;
    if (!d || !d->is_used_ || !d->is_msc_ || !buf || lba + cnt < lba || lba + cnt > d->sectors_)
        return -err_inval;
    u32 ssz = d->sect_sz_ ? d->sect_sz_ : 512U;
    u32 max_chunk = 32768U / ssz;
    if (max_chunk == 0)
        max_chunk = 1U;
    irq_flags_t flags;
    spin_lock_irqsave(&d->ctrl_->lock_, &flags);
    u8 *io_buf = d->msc_dma_ + 4096U;
    u32 done = 0;
    while (done < cnt)
    {
        u32 chunk = cnt - done;
        if (chunk > max_chunk)
            chunk = max_chunk;
        u64 cur_lba = lba + done;
        int rc;
        if (cur_lba + chunk > 0xFFFFFFFFULL)
        {
            u8 cdb16[16];
            memset(cdb16, 0, sizeof(cdb16));
            cdb16[0] = 0x88U;
            msc__put_be64(cdb16 + 2, cur_lba);
            msc__put_be32(cdb16 + 10, chunk);
            rc = msc__scsi(d, cdb16, 16U, io_buf, chunk * ssz, true);
        }
        else
        {
            u8 cdb10[10];
            memset(cdb10, 0, sizeof(cdb10));
            cdb10[0] = 0x28U;
            msc__put_be32(cdb10 + 2, (u32)cur_lba);
            cdb10[7] = (u8)((chunk >> 8) & 0xFFU);
            cdb10[8] = (u8)(chunk & 0xFFU);
            rc = msc__scsi(d, cdb10, 10U, io_buf, chunk * ssz, true);
        }
        if (rc != 0)
        {
            spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
            return -err_io;
        }
        memcpy(buf + (usize)done * ssz, io_buf, (usize)chunk * ssz);
        done += chunk;
    }
    spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
    return 0;
}
static int usb__blk_write(void *ctx, u64 lba, u32 cnt, const u8 *buf, bool is_contig)
{
    (void)is_contig;
    struct xhci_usb_dev *d = (struct xhci_usb_dev *)ctx;
    if (!d || !d->is_used_ || !d->is_msc_ || !buf || lba + cnt < lba || lba + cnt > d->sectors_)
        return -err_inval;
    u32 ssz = d->sect_sz_ ? d->sect_sz_ : 512U;
    u32 max_chunk = 32768U / ssz;
    if (max_chunk == 0)
        max_chunk = 1U;
    irq_flags_t flags;
    spin_lock_irqsave(&d->ctrl_->lock_, &flags);
    u8 *io_buf = d->msc_dma_ + 4096U;
    u32 done = 0;
    while (done < cnt)
    {
        u32 chunk = cnt - done;
        if (chunk > max_chunk)
            chunk = max_chunk;
        u64 cur_lba = lba + done;
        memcpy(io_buf, buf + (usize)done * ssz, (usize)chunk * ssz);
        int rc;
        if (cur_lba + chunk > 0xFFFFFFFFULL)
        {
            u8 cdb16[16];
            memset(cdb16, 0, sizeof(cdb16));
            cdb16[0] = 0x8AU;
            msc__put_be64(cdb16 + 2, cur_lba);
            msc__put_be32(cdb16 + 10, chunk);
            rc = msc__scsi(d, cdb16, 16U, io_buf, chunk * ssz, false);
        }
        else
        {
            u8 cdb10[10];
            memset(cdb10, 0, sizeof(cdb10));
            cdb10[0] = 0x2AU;
            msc__put_be32(cdb10 + 2, (u32)cur_lba);
            cdb10[7] = (u8)((chunk >> 8) & 0xFFU);
            cdb10[8] = (u8)(chunk & 0xFFU);
            rc = msc__scsi(d, cdb10, 10U, io_buf, chunk * ssz, false);
        }
        if (rc != 0)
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
    struct xhci_usb_dev *d = (struct xhci_usb_dev *)ctx;
    if (!d || !d->is_used_ || !d->is_msc_)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&d->ctrl_->lock_, &flags);
    u8 cdb[10];
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = 0x35U;
    msc__scsi_once(d, cdb, 10U, 0, 0U, false, 0);
    spin_unlock_irqrestore(&d->ctrl_->lock_, flags);
}
void usb_msc__detach(struct xhci_usb_dev *d)
{
    if (!d || d->blk_drive_ < 0)
        return;
    int drv = d->blk_drive_;
    d->blk_drive_ = -1;
    smp__unlock(&d->ctrl_->lock_);
    blk__unregister(drv);
    smp__lock(&d->ctrl_->lock_);
}
// locked: caller holds d->ctrl_->lock_ ->
bool usb_msc__attach(struct xhci_usb_dev *d, u8 if_num, u8 in_ep, u8 in_dci, u16 in_mps, u8 out_ep, u8 out_dci, u16 out_mps)
{
    struct xhci_ctrl *c = d->ctrl_;
    if (!xhci__ring_init(c, &d->bulk_in_ring_) || !xhci__ring_init(c, &d->bulk_out_ring_))
        return false;
    u8 *msc_dma = (u8 *)xhci__alloc_dma(c, 9);
    if (!msc_dma)
        return false;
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
    xhci__ring_push(&c->cmd_ring_, (u64)d->in_ctx_, 0, (XHCI_TRB_CFG_EP << 10) | ((u32)d->slot_id_ << 24));
    xhci__ring_db(c, 0, 0);
    if (!xhci__wait_evt(c, XHCI_TRB_CMD_EVT, d->slot_id_, 0, 500000ULL, 0, 0))
        return false;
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
    cdb[0] = 0x12U;
    cdb[4] = 36U;
    msc__scsi(d, cdb, 6U, msc_dma + 4096U, 36U, true);
    for (int t = 0; t < 6; t++)
    {
        memset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x00U;
        if (msc__scsi(d, cdb, 6U, 0, 0U, true) == 0)
            break;
        tsc__delay_ms(20ULL);
    }
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = 0x25U;
    if (msc__scsi(d, cdb, 10U, msc_dma + 4096U, 8U, true) != 0)
    {
        d->is_msc_ = false;
        return false;
    }
    u32 last_lba32 = msc__be32(msc_dma + 4096U);
    u32 blksz = msc__be32(msc_dma + 4100U);
    if (last_lba32 == 0xFFFFFFFFU)
    {
        memset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x9EU;
        cdb[1] = 0x10U;
        cdb[13] = 32U;
        if (msc__scsi(d, cdb, 16U, msc_dma + 4096U, 32U, true) == 0)
        {
            d->sectors_ = msc__be64(msc_dma + 4096U) + 1ULL;
            blksz = msc__be32(msc_dma + 4104U);
        }
        else
        {
            d->sectors_ = (u64)last_lba32 + 1ULL;
        }
    }
    else
    {
        d->sectors_ = (u64)last_lba32 + 1ULL;
    }
    d->sect_sz_ = (blksz == 4096U || blksz == 512U) ? blksz : 512U;
    if (d->sectors_ > 0)
    {
        char uname[8] = {'u', 's', 'b', (char)('0' + (usb_blk_idx__++ % 10)), '\0', 0, 0, 0};
        smp__unlock(&c->lock_);
        d->blk_drive_ = blk__register(-1, uname, "usb-xhci", d->sectors_, d->sect_sz_, usb__blk_read, usb__blk_write, usb__blk_flush, d);
        smp__lock(&c->lock_);
        serial__puts("usb: mass storage BOT ready (");
        serial__puts(uname);
        serial__puts(", sects=");
        serial__put_dec(d->sectors_);
        serial__puts(", bsz=");
        serial__put_dec(d->sect_sz_);
        serial__puts(")\n");
        return true;
    }
    d->is_msc_ = false;
    return false;
}

// end