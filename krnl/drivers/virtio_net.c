// virtio_net.c
// last updated: 23/12/2026
#include "virtio_net.h"
#include "netdev.h"
#include "pci.h"
#include "arch/tsc.h"
#include "core/io.h"
#include "core/lock.h"
#include "core/serial.h"
#include "net/net.h"
#include "crypto/random.h"
#include "dlib/string.h"
#include "mm/pmm.h"
#include "posix/errno.h"
#define VIO_REG_DEV_FEAT 0x00
#define VIO_REG_GST_FEAT 0x04
#define VIO_REG_Q_ADDR 0x08
#define VIO_REG_Q_SIZE 0x0C
#define VIO_REG_Q_SEL 0x0E
#define VIO_REG_Q_NOTIFY 0x10
#define VIO_REG_STATUS 0x12
#define VIO_REG_ISR 0x13
#define VIO_REG_MSIX_CFG 0x14
#define VIO_REG_MSIX_Q 0x16
#define VIO_REG_MAC 0x14
#define VIO_NET_F_MAC (1U << 5)
#define VRING_DESC_F_WRITE 2U
#define VNET_MAX_Q 64
struct vring_desc
{
    u64 addr_;
    u32 len_;
    u16 flags_;
    u16 next_;
} __attribute__((packed));
struct vring_avail
{
    volatile u16 flags_;
    volatile u16 idx_;
    volatile u16 ring_[];
} __attribute__((packed));
struct vring_used_elem
{
    u32 id_;
    u32 len_;
} __attribute__((packed));
struct vring_used
{
    volatile u16 flags_;
    volatile u16 idx_;
    volatile struct vring_used_elem ring_[];
} __attribute__((packed));
struct vnet_hdr
{
    u8 flags_;
    u8 gso_type_;
    u16 hdr_len_;
    u16 gso_size_;
    u16 csum_start_;
    u16 csum_offset_;
} __attribute__((packed));
struct vnet_queue
{
    u16 size_;
    u16 hw_size_;
    u16 last_used_;
    u16 avail_idx_;
    u8 *mem_;
    int total_pages_;
    struct vring_desc *desc_;
    struct vring_avail *avail_;
    struct vring_used *used_;
    u8 *bufs_[VNET_MAX_Q];
};
struct vnet_ctx
{
    u16 io_base_;
    u8 mac_[6];
    struct vnet_queue rxq_;
    struct vnet_queue txq_;
    u16 tx_cur_;
    bool tx_in_flight_[VNET_MAX_Q];
    bool is_msix_;
    smp_spinlock_t lock_;
};
static struct vnet_ctx vnet_ctx__;
static bool vnet_init_done__ = false;
static void vnet__free_queue(struct vnet_queue *q)
{
    for (u16 i = 0; i < q->size_; i++)
    {
        if (q->bufs_[i])
        {
            pmm__mfree_page(q->bufs_[i]);
            q->bufs_[i] = 0;
        }
    }
    if (q->mem_ && q->total_pages_ > 0)
    {
        pmm__mfree_pages(q->mem_, q->total_pages_);
        q->mem_ = 0;
        q->total_pages_ = 0;
    }
    q->size_ = 0;
    q->hw_size_ = 0;
    q->desc_ = 0;
    q->avail_ = 0;
    q->used_ = 0;
}
static bool vnet__setup_queue(u16 io_base, u16 q_idx, struct vnet_queue *q, bool is_rx)
{
    outw(io_base + VIO_REG_Q_SEL, q_idx);
    u16 qsz = inw(io_base + VIO_REG_Q_SIZE);
    if (qsz == 0 || qsz > 4096U)
        return false;
    u16 hw_sz = qsz;
    u16 active_cnt = (qsz > VNET_MAX_Q) ? VNET_MAX_Q : qsz;
    u64 desc_bytes = (u64)hw_sz * 16ULL;
    u64 avail_bytes = 6ULL + (u64)hw_sz * 2ULL;
    u64 used_off = (desc_bytes + avail_bytes + 4095ULL) & ~4095ULL;
    u64 used_bytes = 6ULL + (u64)hw_sz * 8ULL;
    u64 total_pages = (used_off + used_bytes + 4095ULL) / 4096ULL;
    u8 *mem = (u8 *)pmm__malloc_pages_raw_flags(total_pages, PMM_NO_RECLAIM);
    if (!mem || ((u64)mem >> 12) > 0xFFFFFFFFULL)
    {
        if (mem)
            pmm__mfree_pages(mem, (int)total_pages);
        return false;
    }
    memset(mem, 0, total_pages * 4096ULL);
    q->size_ = active_cnt;
    q->hw_size_ = hw_sz;
    q->last_used_ = 0;
    q->avail_idx_ = 0;
    q->mem_ = mem;
    q->total_pages_ = (int)total_pages;
    q->desc_ = (struct vring_desc *)mem;
    q->avail_ = (struct vring_avail *)(mem + desc_bytes);
    q->used_ = (struct vring_used *)(mem + used_off);
    for (u16 i = 0; i < active_cnt; i++)
    {
        u8 *buf = (u8 *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
        if (!buf)
        {
            vnet__free_queue(q);
            return false;
        }
        memset(buf, 0, PAGE_SIZE);
        q->bufs_[i] = buf;
        q->desc_[i].addr_ = (u64)buf;
        q->desc_[i].len_ = is_rx ? 2048U : 0U;
        q->desc_[i].flags_ = is_rx ? VRING_DESC_F_WRITE : 0U;
        q->desc_[i].next_ = 0;
        if (is_rx)
        {
            q->avail_->ring_[i] = i;
            q->avail_idx_++;
        }
    }
    __asm__ __volatile__("mfence" ::: "memory");
    if (is_rx)
        q->avail_->idx_ = q->avail_idx_;
    outl(io_base + VIO_REG_Q_ADDR, (u32)((u64)mem >> 12));
    return true;
}
static void vnet__reclaim_tx_locked(struct vnet_ctx *c)
{
    __asm__ __volatile__("lfence" ::: "memory");
    while (c->txq_.last_used_ != c->txq_.used_->idx_)
    {
        u16 u_slot = (u16)(c->txq_.last_used_ % c->txq_.hw_size_);
        u32 done_id = c->txq_.used_->ring_[u_slot].id_;
        if (done_id < (u32)c->txq_.size_)
            c->tx_in_flight_[done_id] = false;
        c->txq_.last_used_++;
    }
}
static int vnet__send(void *ctx, const void *data, u16 len)
{
    struct vnet_ctx *c = (struct vnet_ctx *)ctx;
    if (!c || !c->io_base_ || !data || len == 0 || len > 1514U)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&c->lock_, &flags);
    vnet__reclaim_tx_locked(c);
    int chosen = -1;
    for (u16 step = 0; step < c->txq_.size_; step++)
    {
        u16 cand = (u16)((c->tx_cur_ + step) % c->txq_.size_);
        if (!c->tx_in_flight_[cand])
        {
            chosen = (int)cand;
            c->tx_cur_ = (u16)((cand + 1U) % c->txq_.size_);
            break;
        }
    }
    if (chosen < 0)
    {
        u64 wait_start = tsc__fetch_us();
        while (chosen < 0 && tsc__fetch_us() - wait_start < 50000ULL)
        {
            vnet__reclaim_tx_locked(c);
            for (u16 step = 0; step < c->txq_.size_; step++)
            {
                u16 cand = (u16)((c->tx_cur_ + step) % c->txq_.size_);
                if (!c->tx_in_flight_[cand])
                {
                    chosen = (int)cand;
                    c->tx_cur_ = (u16)((cand + 1U) % c->txq_.size_);
                    break;
                }
            }
            if (chosen < 0)
                __asm__ __volatile__("pause");
        }
        if (chosen < 0)
        {
            spin_unlock_irqrestore(&c->lock_, flags);
            return -err_again;
        }
    }
    u16 idx = (u16)chosen;
    c->tx_in_flight_[idx] = true;
    u8 *buf = c->txq_.bufs_[idx];
    memset(buf, 0, sizeof(struct vnet_hdr));
    memcpy(buf + sizeof(struct vnet_hdr), data, len);
    c->txq_.desc_[idx].addr_ = (u64)buf;
    c->txq_.desc_[idx].len_ = (u32)(sizeof(struct vnet_hdr) + len);
    c->txq_.desc_[idx].flags_ = 0;
    u16 slot = (u16)(c->txq_.avail_idx_ % c->txq_.hw_size_);
    c->txq_.avail_->ring_[slot] = idx;
    __asm__ __volatile__("mfence" ::: "memory");
    c->txq_.avail_idx_++;
    c->txq_.avail_->idx_ = c->txq_.avail_idx_;
    outw(c->io_base_ + VIO_REG_Q_NOTIFY, 1);
    spin_unlock_irqrestore(&c->lock_, flags);
    csprng__add_entropy_u64((u64)len ^ ((u64)idx << 16));
    return 0;
}
static int vnet__poll(void *ctx, void *out_buf, usize out_cap)
{
    struct vnet_ctx *c = (struct vnet_ctx *)ctx;
    if (!c || !c->io_base_ || !out_buf || out_cap == 0)
        return 0;
    irq_flags_t flags = irq_save();
    if (!smp__trylock(&c->lock_))
    {
        irq_restore(flags);
        return 0;
    }
    vnet__reclaim_tx_locked(c);
    if (c->rxq_.last_used_ == c->rxq_.used_->idx_)
    {
        spin_unlock_irqrestore(&c->lock_, flags);
        return 0;
    }
    __asm__ __volatile__("lfence" ::: "memory");
    u16 u_slot = (u16)(c->rxq_.last_used_ % c->rxq_.hw_size_);
    u32 raw_id = c->rxq_.used_->ring_[u_slot].id_;
    u32 tot_len = c->rxq_.used_->ring_[u_slot].len_;
    c->rxq_.last_used_++;
    int ret = 0;
    if (raw_id < (u32)c->rxq_.size_ && tot_len > sizeof(struct vnet_hdr) && tot_len <= 2048U)
    {
        u32 plen = tot_len - (u32)sizeof(struct vnet_hdr);
        if ((usize)plen <= out_cap)
        {
            memcpy(out_buf, c->rxq_.bufs_[raw_id] + sizeof(struct vnet_hdr), plen);
            ret = (int)plen;
        }
    }
    if (raw_id < (u32)c->rxq_.size_)
    {
        u16 desc_id = (u16)raw_id;
        c->rxq_.desc_[desc_id].len_ = 2048U;
        c->rxq_.desc_[desc_id].flags_ = VRING_DESC_F_WRITE;
        u16 a_slot = (u16)(c->rxq_.avail_idx_ % c->rxq_.hw_size_);
        c->rxq_.avail_->ring_[a_slot] = desc_id;
        __asm__ __volatile__("mfence" ::: "memory");
        c->rxq_.avail_idx_++;
        c->rxq_.avail_->idx_ = c->rxq_.avail_idx_;
        outw(c->io_base_ + VIO_REG_Q_NOTIFY, 0);
    }
    spin_unlock_irqrestore(&c->lock_, flags);
    if (ret > 0)
        csprng__add_entropy_u64((u64)ret ^ ((u64)raw_id << 16));
    return ret;
}
static bool vnet__link(void *ctx)
{
    struct vnet_ctx *c = (struct vnet_ctx *)ctx;
    return c && c->io_base_ != 0;
}
static void vnet__irq_fn(void *ctx)
{
    struct vnet_ctx *c = (struct vnet_ctx *)ctx;
    if (!c || !c->io_base_)
        return;
    if (!c->is_msix_)
    {
        u8 isr = inb(c->io_base_ + VIO_REG_ISR);
        if (isr == 0)
            return;
        csprng__add_entropy_u64(isr);
    }
    net__poll_try();
}
void vnet__init_dev(u8 bus, u8 slot, u8 func)
{
    if (vnet_init_done__)
        return;
    u64 bar0 = 0;
    bool is_io = false;
    if (!pci__fetch_bar(bus, slot, func, 0, &bar0, &is_io) || !is_io || !bar0)
        return;
    u16 io_base = (u16)bar0;
    pci__enable_bus_master(bus, slot, func);
    outb(io_base + VIO_REG_STATUS, 0);
    outb(io_base + VIO_REG_STATUS, 1);
    outb(io_base + VIO_REG_STATUS, 3);
    u32 dev_feat = inl(io_base + VIO_REG_DEV_FEAT);
    if (!(dev_feat & VIO_NET_F_MAC))
        return;
    outl(io_base + VIO_REG_GST_FEAT, VIO_NET_F_MAC);
    memset(&vnet_ctx__, 0, sizeof(vnet_ctx__));
    vnet_ctx__.io_base_ = io_base;
    vnet_ctx__.lock_ = SMP_SPINLOCK_INIT;
    for (int i = 0; i < 6; i++)
        vnet_ctx__.mac_[i] = inb(io_base + VIO_REG_MAC + (u16)i);
    csprng__add_entropy(vnet_ctx__.mac_, 6);
    if (!vnet__setup_queue(io_base, 0, &vnet_ctx__.rxq_, true))
    {
        outb(io_base + VIO_REG_STATUS, 0x80U);
        return;
    }
    if (!vnet__setup_queue(io_base, 1, &vnet_ctx__.txq_, false))
    {
        outb(io_base + VIO_REG_STATUS, 0);
        vnet__free_queue(&vnet_ctx__.rxq_);
        outb(io_base + VIO_REG_STATUS, 0x80U);
        return;
    }
    u8 vec = 0;
    bool is_msi = false;
    if (pci__setup_irq(bus, slot, func, vnet__irq_fn, &vnet_ctx__, &vec, &is_msi))
    {
        if (is_pci_msix_enabled(bus, slot, func))
        {
            vnet_ctx__.is_msix_ = true;
            outw(io_base + VIO_REG_MSIX_CFG, 0U);
            outw(io_base + VIO_REG_Q_SEL, 0U);
            outw(io_base + VIO_REG_MSIX_Q, 0U);
            outw(io_base + VIO_REG_Q_SEL, 1U);
            outw(io_base + VIO_REG_MSIX_Q, 0U);
        }
        serial__puts(vnet_ctx__.is_msix_ ? "virtio-net: enabled MSI-X IRQ vector " : (is_msi ? "virtio-net: enabled MSI IRQ vector " : "virtio-net: enabled IOAPIC IRQ vector "));
        serial__put_dec(vec);
        serial__puts("\n");
    }
    vnet_init_done__ = true;
    netdev__register("vio0", "virtio-net paravirtual nic", vnet_ctx__.mac_, vnet__send, vnet__poll, vnet__link, &vnet_ctx__);
    outb(io_base + VIO_REG_STATUS, 7);
    outw(io_base + VIO_REG_Q_NOTIFY, 0);
}

// end