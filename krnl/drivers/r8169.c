// r8169.c
// last updated: 19/11/2026
#include "r8169.h"
#include "netdev.h"
#include "pci.h"
#include "core/lock.h"
#include "core/serial.h"
#include "crypto/random.h"
#include "dlib/string.h"
#include "mm/pmm.h"
#include "mm/vmm.h"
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
static bool r8169_init_done__ = false;
static inline u8 r8169_r8(volatile u8 *m, u32 off)
{
    return *(volatile u8 *)(m + off);
}
static inline void r8169_w8(volatile u8 *m, u32 off, u8 v)
{
    *(volatile u8 *)(m + off) = v;
}
static inline void r8169_w16(volatile u8 *m, u32 off, u16 v)
{
    *(volatile u16 *)(m + off) = v;
}
static inline u32 r8169_r32(volatile u8 *m, u32 off)
{
    return *(volatile u32 *)(m + off);
}
static inline void r8169_w32(volatile u8 *m, u32 off, u32 v)
{
    *(volatile u32 *)(m + off) = v;
}
static int r8169__send(void *ctx, const void *data, u16 len)
{
    struct r8169_ctx *c = (struct r8169_ctx *)ctx;
    if (!c || !c->mmio_ || !data || len == 0 || len > R8169_BUF_SZ)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&c->lock_, &flags);
    u16 idx = c->tx_cur_;
    for (u32 spin = 0; spin < 200000U; spin++)
    {
        if (!(c->tx_ring_[idx].opts1_ & R8169_DESC_OWN))
            break;
        __asm__ __volatile__("pause");
    }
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
    for (u32 spin = 0; spin < 1000000U; spin++)
    {
        if (!(c->tx_ring_[idx].opts1_ & R8169_DESC_OWN))
            break;
        __asm__ __volatile__("pause");
    }
    spin_unlock_irqrestore(&c->lock_, flags);
    csprng__add_entropy_u64((u64)send_len ^ ((u64)idx << 16));
    return (c->tx_ring_[idx].opts1_ & R8169_DESC_OWN) ? -err_timedout : 0;
}
static int r8169__poll(void *ctx, void *out_buf)
{
    struct r8169_ctx *c = (struct r8169_ctx *)ctx;
    if (!c || !c->mmio_ || !out_buf)
        return 0;
    irq_flags_t flags;
    spin_lock_irqsave(&c->lock_, &flags);
    u16 idx = c->rx_cur_;
    u32 opts1 = c->rx_ring_[idx].opts1_;
    if (opts1 & R8169_DESC_OWN)
    {
        spin_unlock_irqrestore(&c->lock_, flags);
        return 0;
    }
    int ret = 0;
    if (!(opts1 & (1U << 21)))
    {
        u32 len = opts1 & 0x3FFFU;
        if (len > 4U)
            len -= 4U;
        if (len > 0 && len <= R8169_BUF_SZ)
        {
            memcpy(out_buf, c->rx_bufs_[idx], len);
            ret = (int)len;
        }
    }
    c->rx_ring_[idx].addr_ = (u64)c->rx_bufs_[idx];
    c->rx_ring_[idx].opts2_ = 0;
    u32 eor = (idx == R8169_NUM_RX - 1) ? R8169_DESC_EOR : 0U;
    __asm__ __volatile__("mfence" ::: "memory");
    c->rx_ring_[idx].opts1_ = R8169_DESC_OWN | eor | R8169_BUF_SZ;
    c->rx_cur_ = (u16)((idx + 1U) % R8169_NUM_RX);
    r8169_w16(c->mmio_, R8169_REG_ISR, 0xFFFFU);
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
    if (r8169_init_done__)
        return;
    u64 mmio_phys = 0;
    int bars[3] = {2, 1, 0};
    for (int i = 0; i < 3; i++)
    {
        u64 phys = 0;
        bool is_io = false;
        if (pci__fetch_bar(bus, slot, func, bars[i], &phys, &is_io) && !is_io && phys)
        {
            mmio_phys = phys;
            break;
        }
    }
    if (!mmio_phys)
        return;
    pci__enable_bus_master(bus, slot, func);
    volatile u8 *mmio = (volatile u8 *)vmm__map_mmio(mmio_phys, 4096);
    if (!mmio)
        return;
    memset(&r8169_ctx__, 0, sizeof(r8169_ctx__));
    r8169_ctx__.mmio_ = mmio;
    r8169_ctx__.lock_ = SMP_SPINLOCK_INIT;
    r8169_w8(mmio, R8169_REG_CMD, 0x10U);
    for (u32 spin = 0; spin < 500000U; spin++)
    {
        if (!(r8169_r8(mmio, R8169_REG_CMD) & 0x10U))
            break;
        __asm__ __volatile__("pause");
    }
    for (int i = 0; i < 6; i++)
        r8169_ctx__.mac_[i] = r8169_r8(mmio, R8169_REG_IDR0 + (u32)i);
    csprng__add_entropy(r8169_ctx__.mac_, 6);
    u8 *ring_page = (u8 *)pmm__malloc_page();
    if (!ring_page)
        return;
    memset(ring_page, 0, PAGE_SIZE);
    r8169_ctx__.tx_ring_ = (struct r8169_desc *)ring_page;
    r8169_ctx__.rx_ring_ = (struct r8169_desc *)(ring_page + 1024);
    for (int i = 0; i < R8169_NUM_TX; i++)
    {
        u8 *b = (u8 *)pmm__malloc_page();
        if (!b)
            return;
        r8169_ctx__.tx_bufs_[i] = b;
        r8169_ctx__.tx_ring_[i].addr_ = (u64)b;
        r8169_ctx__.tx_ring_[i].opts1_ = (i == R8169_NUM_TX - 1) ? R8169_DESC_EOR : 0U;
    }
    for (int i = 0; i < R8169_NUM_RX; i++)
    {
        u8 *b = (u8 *)pmm__malloc_page();
        if (!b)
            return;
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
    r8169_init_done__ = true;
    netdev__register("re0", "realtek rtl8168/8169 gbe", r8169_ctx__.mac_, r8169__send, r8169__poll, r8169__link, &r8169_ctx__);
}

// end