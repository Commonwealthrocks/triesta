// virtio_blk.c
// last updated: 15/12/2026
#include "virtio_blk.h"
#include "blkdev.h"
#include "pci.h"
#include "arch/tsc.h"
#include "core/io.h"
#include "core/lock.h"
#include "core/serial.h"
#include "dlib/string.h"
#include "mm/pmm.h"
#include "posix/errno.h"
#define VBLK_MAX_DEVS 8
#define VBLK_DMA_PAGES 16
#define VBLK_MAX_CHUNK_SECTS 128U
#define VIO_REG_DEV_FEAT 0x00
#define VIO_REG_GST_FEAT 0x04
#define VIO_REG_Q_ADDR 0x08
#define VIO_REG_Q_SIZE 0x0C
#define VIO_REG_Q_SEL 0x0E
#define VIO_REG_Q_NOTIFY 0x10
#define VIO_REG_STATUS 0x12
#define VIO_REG_ISR 0x13
#define VIO_REG_CFG_CAP_LO 0x14
#define VIO_REG_CFG_CAP_HI 0x18
#define VIRTIO_BLK_F_RO (1U << 5)
#define VIRTIO_BLK_F_FLUSH (1U << 9)
#define VIRTIO_BLK_T_IN 0U
#define VIRTIO_BLK_T_OUT 1U
#define VIRTIO_BLK_T_FLUSH 4U
#define VRING_DESC_F_NEXT 1U
#define VRING_DESC_F_WRITE 2U
#define VRING_AVAIL_F_NO_INTERRUPT 1U
#define PCI_CMD_INTX_DISABLE 0x0400U
struct vblk_desc
{
    u64 addr_;
    u32 len_;
    u16 flags_;
    u16 next_;
} __attribute__((packed));
struct vblk_avail
{
    volatile u16 flags_;
    volatile u16 idx_;
    volatile u16 ring_[];
} __attribute__((packed));
struct vblk_used_elem
{
    u32 id_;
    u32 len_;
} __attribute__((packed));
struct vblk_used
{
    volatile u16 flags_;
    volatile u16 idx_;
    volatile struct vblk_used_elem ring_[];
} __attribute__((packed));
struct vblk_req_hdr
{
    u32 type_;
    u32 rsvd_;
    u64 sector_;
} __attribute__((packed));
struct vblk_ctx
{
    u16 io_base_;
    u16 hw_size_;
    u16 avail_idx_;
    u16 last_used_;
    u64 sectors_;
    struct vblk_desc *desc_;
    struct vblk_avail *avail_;
    struct vblk_used *used_;
    struct vblk_req_hdr *req_hdr_;
    volatile u8 *status_;
    u8 *dma_buf_;
    smp_spinlock_t lock_;
    bool is_ro_;
    bool has_flush_;
    bool is_dead_;
};
static struct vblk_ctx vblk_devs__[VBLK_MAX_DEVS];
static int vblk_cnt__ = 0;
// locked: caller holds ctx->lock_ ->
static int vblk_exec_req__(struct vblk_ctx *ctx, u32 req_type, u64 lba, u64 data_phys, u32 bytes)
{
    if (ctx->is_dead_)
        return -err_io;
    ctx->req_hdr_->type_ = req_type;
    ctx->req_hdr_->rsvd_ = 0;
    ctx->req_hdr_->sector_ = lba;
    *ctx->status_ = 0xFFU;
    ctx->desc_[0].addr_ = (u64)ctx->req_hdr_;
    ctx->desc_[0].len_ = (u32)sizeof(struct vblk_req_hdr);
    ctx->desc_[0].flags_ = VRING_DESC_F_NEXT;
    if (bytes > 0)
    {
        ctx->desc_[0].next_ = 1;
        ctx->desc_[1].addr_ = data_phys;
        ctx->desc_[1].len_ = bytes;
        ctx->desc_[1].flags_ = (u16)(VRING_DESC_F_NEXT | ((req_type == VIRTIO_BLK_T_IN) ? VRING_DESC_F_WRITE : 0U));
        ctx->desc_[1].next_ = 2;
        ctx->desc_[2].addr_ = (u64)ctx->status_;
        ctx->desc_[2].len_ = 1U;
        ctx->desc_[2].flags_ = VRING_DESC_F_WRITE;
        ctx->desc_[2].next_ = 0;
    }
    else
    {
        ctx->desc_[0].next_ = 1;
        ctx->desc_[1].addr_ = (u64)ctx->status_;
        ctx->desc_[1].len_ = 1U;
        ctx->desc_[1].flags_ = VRING_DESC_F_WRITE;
        ctx->desc_[1].next_ = 0;
    }
    u16 a_slot = ctx->avail_idx_ % ctx->hw_size_;
    ctx->avail_->ring_[a_slot] = 0;
    __asm__ __volatile__("mfence" ::: "memory");
    ctx->avail_idx_++;
    ctx->avail_->idx_ = ctx->avail_idx_;
    __asm__ __volatile__("mfence" ::: "memory");
    outw(ctx->io_base_ + VIO_REG_Q_NOTIFY, 0);
    u64 start = tsc__fetch_us();
    while (tsc__fetch_us() - start < 5000000ULL)
    {
        __asm__ __volatile__("lfence" ::: "memory");
        if (ctx->used_->idx_ != ctx->last_used_)
        {
            ctx->last_used_++;
            (void)inb(ctx->io_base_ + VIO_REG_ISR);
            return (*ctx->status_ == 0U) ? 0 : -err_io;
        }
        __asm__ __volatile__("pause");
    }
    outb(ctx->io_base_ + VIO_REG_STATUS, 0);
    ctx->is_dead_ = true;
    return -err_io;
}
static int vblk__blk_read(void *ctx_ptr, u64 lba, u32 cnt, u8 *buf, bool is_contig)
{
    struct vblk_ctx *ctx = (struct vblk_ctx *)ctx_ptr;
    if (!ctx || !buf || lba + (u64)cnt < lba || lba + (u64)cnt > ctx->sectors_)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&ctx->lock_, &flags);
    u32 done = 0;
    while (done < cnt)
    {
        u32 chunk = cnt - done;
        if (chunk > VBLK_MAX_CHUNK_SECTS)
            chunk = VBLK_MAX_CHUNK_SECTS;
        u32 bytes = chunk * 512U;
        u8 *dst = buf + (usize)done * 512U;
        bool can_direct = is_contig && (((u64)dst & 0xFFFULL) == 0) && ((u64)dst <= 0x1000000000ULL - (u64)bytes);
        u64 dma_phys = can_direct ? (u64)dst : (u64)ctx->dma_buf_;
        int rc = vblk_exec_req__(ctx, VIRTIO_BLK_T_IN, lba + done, dma_phys, bytes);
        if (rc != 0)
        {
            spin_unlock_irqrestore(&ctx->lock_, flags);
            return rc;
        }
        if (!can_direct)
            memcpy(dst, ctx->dma_buf_, bytes);
        done += chunk;
    }
    spin_unlock_irqrestore(&ctx->lock_, flags);
    return 0;
}
static int vblk__blk_write(void *ctx_ptr, u64 lba, u32 cnt, const u8 *buf, bool is_contig)
{
    struct vblk_ctx *ctx = (struct vblk_ctx *)ctx_ptr;
    if (!ctx || !buf || lba + (u64)cnt < lba || lba + (u64)cnt > ctx->sectors_)
        return -err_inval;
    if (ctx->is_ro_)
        return -err_rofs;
    irq_flags_t flags;
    spin_lock_irqsave(&ctx->lock_, &flags);
    u32 done = 0;
    while (done < cnt)
    {
        u32 chunk = cnt - done;
        if (chunk > VBLK_MAX_CHUNK_SECTS)
            chunk = VBLK_MAX_CHUNK_SECTS;
        u32 bytes = chunk * 512U;
        const u8 *src = buf + (usize)done * 512U;
        bool can_direct = is_contig && (((u64)src & 0xFFFULL) == 0) && ((u64)src <= 0x1000000000ULL - (u64)bytes);
        u64 dma_phys = can_direct ? (u64)src : (u64)ctx->dma_buf_;
        if (!can_direct)
            memcpy(ctx->dma_buf_, src, bytes);
        int rc = vblk_exec_req__(ctx, VIRTIO_BLK_T_OUT, lba + done, dma_phys, bytes);
        if (rc != 0)
        {
            spin_unlock_irqrestore(&ctx->lock_, flags);
            return rc;
        }
        done += chunk;
    }
    spin_unlock_irqrestore(&ctx->lock_, flags);
    return 0;
}
static void vblk__blk_flush(void *ctx_ptr)
{
    struct vblk_ctx *ctx = (struct vblk_ctx *)ctx_ptr;
    if (!ctx || !ctx->has_flush_)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&ctx->lock_, &flags);
    (void)vblk_exec_req__(ctx, VIRTIO_BLK_T_FLUSH, 0, 0, 0);
    spin_unlock_irqrestore(&ctx->lock_, flags);
}
void virtio_blk__init_dev(u8 bus, u8 slot, u8 func)
{
    if (vblk_cnt__ >= VBLK_MAX_DEVS)
        return;
    u64 bar0 = 0;
    bool is_io = false;
    if (!pci__fetch_bar(bus, slot, func, 0, &bar0, &is_io) || !is_io || !bar0)
        return;
    u16 io_base = (u16)bar0;
    pci__enable_bus_master(bus, slot, func);
    u16 pcmd = pci__fetch_cfg16(bus, slot, func, 0x04);
    pci__write_cfg16(bus, slot, func, 0x04, (u16)(pcmd | PCI_CMD_INTX_DISABLE));
    outb(io_base + VIO_REG_STATUS, 0);
    outb(io_base + VIO_REG_STATUS, 1);
    outb(io_base + VIO_REG_STATUS, 3);
    u32 dev_feat = inl(io_base + VIO_REG_DEV_FEAT);
    bool is_ro = (dev_feat & VIRTIO_BLK_F_RO) != 0;
    bool has_flush = (dev_feat & VIRTIO_BLK_F_FLUSH) != 0;
    u32 gst_feat = dev_feat & (VIRTIO_BLK_F_RO | VIRTIO_BLK_F_FLUSH);
    outl(io_base + VIO_REG_GST_FEAT, gst_feat);
    outw(io_base + VIO_REG_Q_SEL, 0);
    u16 qsz = inw(io_base + VIO_REG_Q_SIZE);
    if (qsz < 4U || qsz > 4096U)
    {
        outb(io_base + VIO_REG_STATUS, 0x80U);
        return;
    }
    u64 desc_bytes = (u64)qsz * 16ULL;
    u64 avail_bytes = 6ULL + (u64)qsz * 2ULL;
    u64 used_off = (desc_bytes + avail_bytes + 4095ULL) & ~4095ULL;
    u64 used_bytes = 6ULL + (u64)qsz * 8ULL;
    u64 total_pages = (used_off + used_bytes + 4095ULL) / 4096ULL;
    u8 *qmem = (u8 *)pmm__malloc_pages_raw_flags(total_pages, PMM_NO_RECLAIM);
    u8 *req_page = (u8 *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
    u8 *dma_buf = (u8 *)pmm__malloc_pages_raw_flags(VBLK_DMA_PAGES, PMM_NO_RECLAIM);
    if (!qmem || !req_page || !dma_buf || ((u64)qmem >> 12) > 0xFFFFFFFFULL || (u64)req_page >= 0x1000000000ULL || (u64)dma_buf >= 0x1000000000ULL)
    {
        if (qmem)
            pmm__mfree_pages(qmem, (int)total_pages);
        if (req_page)
            pmm__mfree_page(req_page);
        if (dma_buf)
            pmm__mfree_pages(dma_buf, VBLK_DMA_PAGES);
        outb(io_base + VIO_REG_STATUS, 0x80U);
        return;
    }
    memset(qmem, 0, total_pages * 4096ULL);
    memset(req_page, 0, PAGE_SIZE);
    u64 cap_lo = (u64)inl(io_base + VIO_REG_CFG_CAP_LO);
    u64 cap_hi = (u64)inl(io_base + VIO_REG_CFG_CAP_HI);
    u64 sectors = cap_lo | (cap_hi << 32);
    if (sectors == 0)
    {
        pmm__mfree_pages(qmem, (int)total_pages);
        pmm__mfree_page(req_page);
        pmm__mfree_pages(dma_buf, VBLK_DMA_PAGES);
        outb(io_base + VIO_REG_STATUS, 0x80U);
        return;
    }
    struct vblk_ctx *ctx = &vblk_devs__[vblk_cnt__];
    memset(ctx, 0, sizeof(*ctx));
    ctx->io_base_ = io_base;
    ctx->hw_size_ = qsz;
    ctx->sectors_ = sectors;
    ctx->desc_ = (struct vblk_desc *)qmem;
    ctx->avail_ = (struct vblk_avail *)(qmem + desc_bytes);
    ctx->used_ = (struct vblk_used *)(qmem + used_off);
    ctx->req_hdr_ = (struct vblk_req_hdr *)req_page;
    ctx->status_ = (volatile u8 *)(req_page + 64);
    ctx->dma_buf_ = dma_buf;
    ctx->lock_ = SMP_SPINLOCK_INIT;
    ctx->is_ro_ = is_ro;
    ctx->has_flush_ = has_flush;
    ctx->avail_->flags_ = VRING_AVAIL_F_NO_INTERRUPT;
    outl(io_base + VIO_REG_Q_ADDR, (u32)((u64)qmem >> 12));
    outb(io_base + VIO_REG_STATUS, 7);
    (void)inb(io_base + VIO_REG_ISR);
    char name[16] = "vda";
    name[2] = (char)('a' + vblk_cnt__);
    vblk_cnt__++;
    blk__register(-1, name, "virtio-blk", ctx->sectors_, 512, vblk__blk_read, vblk__blk_write, vblk__blk_flush, ctx);
}

// end