// r8169.c
// last updated: 15/12/2026
#include "r8169.h"
#include "netdev.h"
#include "pci.h"
#include "arch/tsc.h"
#include "core/lock.h"
#include "core/serial.h"
#include "crypto/random.h"
#include "dlib/string.h"
#include "mm/pmm.h"
#include "mm/vmm.h"
#include "net/net.h"
#include "posix/errno.h"
#define R8169_NUM_TX 16
#define R8169_NUM_RX 32
#define R8169_BUF_SZ 2048
#define R8169_REG_IDR0 0x00
#define R8169_REG_TNPDS 0x20
#define R8169_REG_CMD 0x37
#define R8169_REG_TPPOLL 0x38
#define R8169_REG_IMR 0x3C
#define R8169_REG_ISR 0x3E
#define R8169_REG_TCR 0x40
#define R8169_REG_RCR 0x44
#define R8169_REG_9346CR 0x50
#define R8169_REG_PHYST 0x6C
#define R8169_REG_RXMAX 0xDA
#define R8169_REG_RDSAR 0xE4
#define R8169_REG_TXMAX 0xEC
#define R8169_DESC_OWN (1U << 31)
#define R8169_DESC_EOR (1U << 30)
#define R8169_DESC_FS (1U << 29)
#define R8169_DESC_LS (1U << 28)
struct r8169_desc
{
    volatile u32 opts1_;
    volatile u32 opts2_;
    volatile u64 addr_;
} __attribute__((packed));
struct r8169_ctx
{
    volatile u8 *mmio_;
    u8 *ring_page_;
    struct r8169_desc *tx_ring_;
    struct r8169_desc *rx_ring_;
    u8 *tx_bufs_[R8169_NUM_TX];
    u8 *rx_bufs_[R8169_NUM_RX];
    u8 mac_[6];
    u16 tx_cur_;
    u16 rx_cur_;
    smp_spinlock_t lock_;
};
static struct r8169_ctx r8169_ctx__;
static bool is_r8169_init__ = false;
static inline u8 r8169_r8(volatile u8 *m, u32 off)
{
    return *(volatile u8 *)(m + off);
}
static inline void r8169_w8(volatile u8 *m, u32 off, u8 v)
{
    *(volatile u8 *)(m + off) = v;
}
static inline u16 r8169_r16(volatile u8 *m, u32 off)
{
    return *(volatile u16 *)(m + off);
}
static inline void r8169_w16(volatile u8 *m, u32 off, u16 v)
{
    *(volatile u16 *)(m + off) = v;
}
static inline void r8169_w32(volatile u8 *m, u32 off, u32 v)
{
    *(volatile u32 *)(m + off) = v;
}
static void r8169__free_dma(struct r8169_ctx *c)
{
    for (int i = 0; i < R8169_NUM_TX; i++)
    {
        if (c->tx_bufs_[i])
        {
            pmm__mfree_page(c->tx_bufs_[i]);
            c->tx_bufs_[i] = 0;
        }
    }
    for (int i = 0; i < R8169_NUM_RX; i++)
    {
        if (c->rx_bufs_[i])
        {
            pmm__mfree_page(c->rx_bufs_[i]);
            c->rx_bufs_[i] = 0;
        }
    }
    if (c->ring_page_)
    {
        pmm__mfree_page(c->ring_page_);
        c->ring_page_ = 0;
    }
    c->tx_ring_ = 0;
    c->rx_ring_ = 0;
}
static void r8169__irq_fn(void *ctx)
{
    struct r8169_ctx *c = (struct r8169_ctx *)ctx;
    if (!c || !c->mmio_)
        return;
    u16 isr = r8169_r16(c->mmio_, R8169_REG_ISR);
    if (isr == 0)
        return;
    r8169_w16(c->mmio_, R8169_REG_ISR, isr);
    csprng__add_entropy_u64(isr);
    net__poll_try();
}
static int r8169__send(void *ctx, const void *data, u16 len)
{
    struct r8169_ctx *c = (struct r8169_ctx *)ctx;
    if (!c || !c->mmio_ || !data || len == 0 || len > R8169_BUF_SZ)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&c->lock_, &flags);
    u16 idx = c->tx_cur_;
    u64 start = tsc__fetch_us();
    while ((c->tx_ring_[idx].opts1_ & R8169_DESC_OWN) && (tsc__fetch_us() - start < 50000ULL))
        __asm__ __volatile__("pause");
    if (c->tx_ring_[idx].opts1_ & R8169_DESC_OWN)
    {
        spin_unlock_irqrestore(&c->lock_, flags);
        return -err_busy;
    }
    u16 send_len = (len < 60) ? 60 : len;
    memset(c->tx_bufs_[idx], 0, send_len);
    memcpy(c->tx_bufs_[idx], data, len);
    c->tx_ring_[idx].addr_ = (u64)c->tx_bufs_[idx];
    c->tx_ring_[idx].opts2_ = 0;
    u32 eor = (idx == R8169_NUM_TX - 1) ? R8169_DESC_EOR : 0U;
    __asm__ __volatile__("mfence" ::: "memory");
    c->tx_ring_[idx].opts1_ = R8169_DESC_OWN | R8169_DESC_FS | R8169_DESC_LS | eor | (u32)(send_len & 0x3FFFU);
    c->tx_cur_ = (u16)((idx + 1U) % R8169_NUM_TX);
    r8169_w8(c->mmio_, R8169_REG_TPPOLL, 0x40U);
    start = tsc__fetch_us();
    bool is_done = false;
    while (tsc__fetch_us() - start < 500000ULL)
    {
        if (!(c->tx_ring_[idx].opts1_ & R8169_DESC_OWN))
        {
            is_done = true;
            break;
        }
        __asm__ __volatile__("pause");
    }
    spin_unlock_irqrestore(&c->lock_, flags);
    csprng__add_entropy_u64((u64)send_len ^ ((u64)idx << 16));
    return is_done ? 0 : -err_timedout;
}
static int r8169__poll(void *ctx, void *out_buf, usize out_cap)
{
    struct r8169_ctx *c = (struct r8169_ctx *)ctx;
    if (!c || !c->mmio_ || !out_buf || out_cap == 0)
        return 0;
    irq_flags_t flags = irq_save();
    if (!smp__trylock(&c->lock_))
    {
        irq_restore(flags);
        return 0;
    }
    u16 idx = c->rx_cur_;
    u32 opts1 = c->rx_ring_[idx].opts1_;
    if (opts1 & R8169_DESC_OWN)
    {
        spin_unlock_irqrestore(&c->lock_, flags);
        return 0;
    }
    __asm__ __volatile__("lfence" ::: "memory");
    int ret = 0;
    bool is_whole = (opts1 & (R8169_DESC_FS | R8169_DESC_LS)) == (R8169_DESC_FS | R8169_DESC_LS);
    if (is_whole && !(opts1 & (1U << 21)))
    {
        u32 raw_len = opts1 & 0x3FFFU;
        if (raw_len > 4U)
        {
            u32 len = raw_len - 4U;
            if (len <= R8169_BUF_SZ && (usize)len <= out_cap)
            {
                memcpy(out_buf, c->rx_bufs_[idx], len);
                ret = (int)len;
            }
        }
    }
    c->rx_ring_[idx].addr_ = (u64)c->rx_bufs_[idx];
    c->rx_ring_[idx].opts2_ = 0;
    u32 eor = (idx == R8169_NUM_RX - 1) ? R8169_DESC_EOR : 0U;
    __asm__ __volatile__("mfence" ::: "memory");
    c->rx_ring_[idx].opts1_ = R8169_DESC_OWN | eor | R8169_BUF_SZ;
    c->rx_cur_ = (u16)((idx + 1U) % R8169_NUM_RX);
    spin_unlock_irqrestore(&c->lock_, flags);
    if (ret > 0)
        csprng__add_entropy_u64((u64)ret ^ ((u64)idx << 16));
    return ret;
}
static bool r8169__link(void *ctx)
{
    struct r8169_ctx *c = (struct r8169_ctx *)ctx;
    if (!c || !c->mmio_)
        return false;
    return (r8169_r8(c->mmio_, R8169_REG_PHYST) & 0x02U) != 0;
}
void r8169__init_dev(u8 bus, u8 slot, u8 func)
{
    if (is_r8169_init__)
        return;
    u64 mmio_phys = 0;
    u64 map_sz = 0;
    int bars[3] = {2, 1, 0};
    for (int i = 0; i < 3; i++)
    {
        u64 phys = 0;
        u64 sz = 0;
        bool is_io = false;
        if (pci__fetch_bar_size(bus, slot, func, bars[i], &phys, &sz, &is_io) && !is_io && phys)
        {
            mmio_phys = phys;
            map_sz = sz;
            break;
        }
    }
    if (!mmio_phys || map_sz < 256ULL)
        return;
    if (map_sz > 65536ULL)
        map_sz = 65536ULL;
    pci__enable_bus_master(bus, slot, func);
    volatile u8 *mmio = (volatile u8 *)vmm__map_mmio(mmio_phys, map_sz);
    if (!mmio)
        return;
    memset(&r8169_ctx__, 0, sizeof(r8169_ctx__));
    r8169_ctx__.mmio_ = mmio;
    r8169_ctx__.lock_ = SMP_SPINLOCK_INIT;
    r8169_w8(mmio, R8169_REG_CMD, 0x10U);
    u64 rst_start = tsc__fetch_us();
    while (tsc__fetch_us() - rst_start < 100000ULL)
    {
        if (!(r8169_r8(mmio, R8169_REG_CMD) & 0x10U))
            break;
        __asm__ __volatile__("pause");
    }
    if (r8169_r8(mmio, R8169_REG_CMD) & 0x10U)
        return;
    for (int i = 0; i < 6; i++)
        r8169_ctx__.mac_[i] = r8169_r8(mmio, R8169_REG_IDR0 + (u32)i);
    csprng__add_entropy(r8169_ctx__.mac_, 6);
    u8 *ring_page = (u8 *)pmm__malloc_dma32_flags(1, PMM_NO_RECLAIM);
    if (!ring_page)
        return;
    r8169_ctx__.ring_page_ = ring_page;
    r8169_ctx__.tx_ring_ = (struct r8169_desc *)ring_page;
    r8169_ctx__.rx_ring_ = (struct r8169_desc *)(ring_page + 1024U);
    for (int i = 0; i < R8169_NUM_TX; i++)
    {
        u8 *b = (u8 *)pmm__malloc_dma32_flags(1, PMM_NO_RECLAIM);
        if (!b)
        {
            r8169__free_dma(&r8169_ctx__);
            return;
        }
        r8169_ctx__.tx_bufs_[i] = b;
        r8169_ctx__.tx_ring_[i].addr_ = (u64)b;
        r8169_ctx__.tx_ring_[i].opts1_ = (i == R8169_NUM_TX - 1) ? R8169_DESC_EOR : 0U;
    }
    for (int i = 0; i < R8169_NUM_RX; i++)
    {
        u8 *b = (u8 *)pmm__malloc_dma32_flags(1, PMM_NO_RECLAIM);
        if (!b)
        {
            r8169__free_dma(&r8169_ctx__);
            return;
        }
        r8169_ctx__.rx_bufs_[i] = b;
        r8169_ctx__.rx_ring_[i].addr_ = (u64)b;
        u32 eor = (i == R8169_NUM_RX - 1) ? R8169_DESC_EOR : 0U;
        r8169_ctx__.rx_ring_[i].opts1_ = R8169_DESC_OWN | eor | R8169_BUF_SZ;
    }
    r8169_w8(mmio, R8169_REG_9346CR, 0xC0U);
    r8169_w16(mmio, R8169_REG_IMR, 0x0000U);
    r8169_w16(mmio, R8169_REG_ISR, 0xFFFFU);
    u64 tx_phys = (u64)r8169_ctx__.tx_ring_;
    u64 rx_phys = (u64)r8169_ctx__.rx_ring_;
    r8169_w32(mmio, R8169_REG_TNPDS, (u32)(tx_phys & 0xFFFFFFFFU));
    r8169_w32(mmio, R8169_REG_TNPDS + 4U, (u32)(tx_phys >> 32));
    r8169_w32(mmio, R8169_REG_RDSAR, (u32)(rx_phys & 0xFFFFFFFFU));
    r8169_w32(mmio, R8169_REG_RDSAR + 4U, (u32)(rx_phys >> 32));
    r8169_w16(mmio, R8169_REG_RXMAX, 0x05F3U);
    r8169_w8(mmio, R8169_REG_TXMAX, 0x3FU);
    r8169_w32(mmio, R8169_REG_RCR, 0x0000E70EU);
    r8169_w32(mmio, R8169_REG_TCR, 0x03000700U);
    r8169_w8(mmio, R8169_REG_CMD, 0x0CU);
    r8169_w8(mmio, R8169_REG_9346CR, 0x00U);
    is_r8169_init__ = true;
    netdev__register("re0", "realtek rtl8168/8169 gbe", r8169_ctx__.mac_, r8169__send, r8169__poll, r8169__link, &r8169_ctx__);
    u8 vec = 0;
    bool is_msi = false;
    if (pci__setup_irq(bus, slot, func, r8169__irq_fn, &r8169_ctx__, &vec, &is_msi))
    {
        r8169_w16(mmio, R8169_REG_IMR, 0x0005U);
        serial__puts(is_msi ? "r8169: enabled MSI IRQ vector " : "r8169: enabled IOAPIC IRQ vector ");
        serial__put_dec(vec);
        serial__puts("\n");
    }
}

// end
