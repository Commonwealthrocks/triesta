// virtio_rng.c
// last updated: 02/12/2026
#include "virtio_rng.h"
#include "pci.h"
#include "core/io.h"
#include "core/lock.h"
#include "core/serial.h"
#include "crypto/random.h"
#include "dlib/string.h"
#include "mm/pmm.h"
#define VIO_REG_DEV_FEAT 0x00
#define VIO_REG_GST_FEAT 0x04
#define VIO_REG_Q_ADDR 0x08
#define VIO_REG_Q_SIZE 0x0C
#define VIO_REG_Q_SEL 0x0E
#define VIO_REG_Q_NOTIFY 0x10
#define VIO_REG_STATUS 0x12
#define VIO_REG_ISR 0x13
#define VRING_DESC_F_WRITE 2U
#define VRING_AVAIL_F_NO_INTERRUPT 1U
#define PCI_CMD_INTX_DISABLE 0x0400U
struct vrng_desc
{
    u64 addr_;
    u32 len_;
    u16 flags_;
    u16 next_;
} __attribute__((packed));
struct vrng_avail
{
    volatile u16 flags_;
    volatile u16 idx_;
    volatile u16 ring_[64];
} __attribute__((packed));
struct vrng_used_elem
{
    u32 id_;
    u32 len_;
} __attribute__((packed));
struct vrng_used
{
    volatile u16 flags_;
    volatile u16 idx_;
    volatile struct vrng_used_elem ring_[64];
} __attribute__((packed));
struct vrng_ctx
{
    u16 io_base_;
    u16 hw_size_;
    u16 avail_idx_;
    u16 last_used_;
    struct vrng_desc *desc_;
    struct vrng_avail *avail_;
    struct vrng_used *used_;
    u8 *dma_buf_;
    smp_spinlock_t lock_;
    bool is_ready_;
};
static struct vrng_ctx vrng_ctx__;
static void vrng__wipe(void *ptr, u32 len)
{
    volatile u8 *p = (volatile u8 *)ptr;
    while (len--)
        *p++ = 0;
    __asm__ __volatile__("" : : "r"(ptr) : "memory");
}
void virtio_rng__init_dev(u8 bus, u8 slot, u8 func)
{
    if (vrng_ctx__.is_ready_)
        return;
    u64 bar0 = 0;
    bool is_io = false;
    if (!pci__fetch_bar(bus, slot, func, 0, &bar0, &is_io) || !is_io || !bar0)
        return;
    u16 io_base = (u16)bar0;
    pci__enable_bus_master(bus, slot, func);
    // polling driver: suppress legacy PCI INTx to avoid shared GSI storms
    u16 pcmd = pci__fetch_cfg16(bus, slot, func, 0x04);
    pci__write_cfg16(bus, slot, func, 0x04, (u16)(pcmd | PCI_CMD_INTX_DISABLE));
    outb(io_base + VIO_REG_STATUS, 0);
    outb(io_base + VIO_REG_STATUS, 1);
    outb(io_base + VIO_REG_STATUS, 3);
    (void)inl(io_base + VIO_REG_DEV_FEAT);
    outl(io_base + VIO_REG_GST_FEAT, 0);
    outw(io_base + VIO_REG_Q_SEL, 0);
    u16 qsz = inw(io_base + VIO_REG_Q_SIZE);
    if (qsz == 0)
    {
        outb(io_base + VIO_REG_STATUS, 0x80U);
        return;
    }
    u64 desc_bytes = (u64)qsz * 16ULL;
    u64 avail_bytes = 6ULL + (u64)qsz * 2ULL;
    u64 used_off = (desc_bytes + avail_bytes + 4095ULL) & ~4095ULL;
    u64 used_bytes = 6ULL + (u64)qsz * 8ULL;
    u64 total_pages = (used_off + used_bytes + 4095ULL) / 4096ULL;
    u8 *qmem = (u8 *)pmm__malloc_pages_raw(total_pages);
    if (!qmem || (u64)qmem >= 0x100000000000ULL)
    {
        outb(io_base + VIO_REG_STATUS, 0x80U);
        return;
    }
    u8 *dbuf = (u8 *)pmm__malloc_page();
    if (!dbuf)
    {
        pmm__mfree_pages(qmem, (int)total_pages);
        outb(io_base + VIO_REG_STATUS, 0x80U);
        return;
    }
    memset(qmem, 0, total_pages * 4096ULL);
    memset(dbuf, 0, PAGE_SIZE);
    memset(&vrng_ctx__, 0, sizeof(vrng_ctx__));
    vrng_ctx__.io_base_ = io_base;
    vrng_ctx__.hw_size_ = qsz;
    vrng_ctx__.desc_ = (struct vrng_desc *)qmem;
    vrng_ctx__.avail_ = (struct vrng_avail *)(qmem + desc_bytes);
    vrng_ctx__.used_ = (struct vrng_used *)(qmem + used_off);
    vrng_ctx__.dma_buf_ = dbuf;
    vrng_ctx__.lock_ = SMP_SPINLOCK_INIT;
    vrng_ctx__.avail_->flags_ = VRING_AVAIL_F_NO_INTERRUPT;
    outl(io_base + VIO_REG_Q_ADDR, (u32)((u64)qmem >> 12));
    outb(io_base + VIO_REG_STATUS, 7);
    (void)inb(io_base + VIO_REG_ISR);
    vrng_ctx__.is_ready_ = true;
    serial__puts("virtio-rng: initialized paravirtual entropy device\n");
    csprng__reseed_now();
}
bool virtio_rng__is_ready(void)
{
    return vrng_ctx__.is_ready_;
}
int virtio_rng__fetch_bytes(u8 *out_buf, u32 len)
{
    if (!vrng_ctx__.is_ready_ || !out_buf || len == 0)
        return 0;
    if (len > 256U)
        len = 256U;
    irq_flags_t flags;
    spin_lock_irqsave(&vrng_ctx__.lock_, &flags);
    vrng_ctx__.desc_[0].addr_ = (u64)vrng_ctx__.dma_buf_;
    vrng_ctx__.desc_[0].len_ = len;
    vrng_ctx__.desc_[0].flags_ = VRING_DESC_F_WRITE;
    vrng_ctx__.desc_[0].next_ = 0;
    u16 a_slot = vrng_ctx__.avail_idx_ % vrng_ctx__.hw_size_;
    vrng_ctx__.avail_->ring_[a_slot] = 0;
    __asm__ __volatile__("mfence" ::: "memory");
    vrng_ctx__.avail_idx_++;
    vrng_ctx__.avail_->idx_ = vrng_ctx__.avail_idx_;
    __asm__ __volatile__("mfence" ::: "memory");
    outw(vrng_ctx__.io_base_ + VIO_REG_Q_NOTIFY, 0);
    int got = 0;
    for (u32 spin = 0; spin < 2000000U; spin++)
    {
        __asm__ __volatile__("lfence" ::: "memory");
        if (vrng_ctx__.used_->idx_ != vrng_ctx__.last_used_)
        {
            u16 u_slot = vrng_ctx__.last_used_ % vrng_ctx__.hw_size_;
            u32 produced = vrng_ctx__.used_->ring_[u_slot].len_;
            if (produced > len)
                produced = len;
            for (u32 i = 0; i < produced; i++)
                out_buf[i] = vrng_ctx__.dma_buf_[i];
            vrng__wipe(vrng_ctx__.dma_buf_, len);
            vrng_ctx__.last_used_++;
            got = (int)produced;
            break;
        }
        __asm__ __volatile__("pause");
    }
    (void)inb(vrng_ctx__.io_base_ + VIO_REG_ISR);
    spin_unlock_irqrestore(&vrng_ctx__.lock_, flags);
    return got;
}

// end