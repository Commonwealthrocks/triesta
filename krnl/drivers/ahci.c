// ahci.c
// last updated: 15/12/2026
#include "ahci.h"
#include "blkdev.h"
#include "pci.h"
#include "arch/tsc.h"
#include "core/lock.h"
#include "core/serial.h"
#include "dlib/string.h"
#include "mm/pmm.h"
#include "mm/vmm.h"
#include "posix/errno.h"
#define AHCI_MAX_PORTS 8
#define AHCI_GHC_AE (1U << 31)
#define AHCI_CAP_SSS (1U << 27)
#define AHCI_CAP_S64A (1U << 31)
#define AHCI_CAP2_BOH (1U << 0)
#define AHCI_BOHC_BOS (1U << 0)
#define AHCI_BOHC_OOS (1U << 1)
#define AHCI_BOHC_OOC (1U << 3)
#define AHCI_BOHC_BB (1U << 4)
#define AHCI_PX_CMD_ST (1U << 0)
#define AHCI_PX_CMD_SUD (1U << 1)
#define AHCI_PX_CMD_POD (1U << 2)
#define AHCI_PX_CMD_FRE (1U << 4)
#define AHCI_PX_CMD_FR (1U << 14)
#define AHCI_PX_CMD_CR (1U << 15)
#define AHCI_PX_IS_TFES (1U << 30)
#define AHCI_SIG_ATA 0x00000101U
struct ahci_cmd_hdr
{
    u16 flags_;
    u16 prdtl_;
    u32 prdbc_;
    u32 ctba_;
    u32 ctbau_;
    u32 rsvd_[4];
} __attribute__((packed));
struct ahci_prdt_entry
{
    u32 dba_;
    u32 dbau_;
    u32 rsvd_;
    u32 dbc_;
} __attribute__((packed));
struct ahci_fis_h2d
{
    u8 fis_type_;
    u8 pmport_c_;
    u8 command_;
    u8 featurel_;
    u8 lba0_;
    u8 lba1_;
    u8 lba2_;
    u8 device_;
    u8 lba3_;
    u8 lba4_;
    u8 lba5_;
    u8 featureh_;
    u8 countl_;
    u8 counth_;
    u8 icc_;
    u8 control_;
    u8 rsvd_[4];
} __attribute__((packed));
struct ahci_port_ctx
{
    volatile u8 *port_mmio_;
    u8 *clb_;
    u8 *fb_;
    u8 *ctba_;
    u8 *dma_buf_;
    u64 sectors_;
    smp_spinlock_t lock_;
    int port_idx_;
    bool has_64a_;
    bool has_lba48_;
};
static struct ahci_port_ctx ahci_ports__[AHCI_MAX_PORTS];
static int ahci_port_cnt__ = 0;
static inline u32 ahci_r32(volatile u8 *base, u32 off)
{
    return *(volatile u32 *)(base + off);
}
static inline void ahci_w32(volatile u8 *base, u32 off, u32 val)
{
    *(volatile u32 *)(base + off) = val;
}
static void ahci_bios_handoff(volatile u8 *abar)
{
    u32 cap2 = ahci_r32(abar, 0x24);
    if (!(cap2 & AHCI_CAP2_BOH))
        return;
    u32 bohc = ahci_r32(abar, 0x28);
    if ((bohc & AHCI_BOHC_OOS) && !(bohc & AHCI_BOHC_BOS))
        return;
    ahci_w32(abar, 0x28, bohc | AHCI_BOHC_OOS);
    u64 start = tsc__fetch_us();
    while (tsc__fetch_us() - start < 25000ULL)
    {
        if (!(ahci_r32(abar, 0x28) & AHCI_BOHC_BOS))
            break;
        __asm__ __volatile__("pause");
    }
    if (ahci_r32(abar, 0x28) & AHCI_BOHC_BB)
    {
        u64 bb_start = tsc__fetch_us();
        while (tsc__fetch_us() - bb_start < 2000000ULL)
        {
            if (!(ahci_r32(abar, 0x28) & AHCI_BOHC_BOS))
                break;
            __asm__ __volatile__("pause");
        }
    }
    bohc = ahci_r32(abar, 0x28);
    if (bohc & AHCI_BOHC_OOC)
        ahci_w32(abar, 0x28, bohc | AHCI_BOHC_OOC);
}
static void ahci_stop_port(volatile u8 *port)
{
    u32 cmd = ahci_r32(port, 0x18);
    cmd &= ~(AHCI_PX_CMD_ST | AHCI_PX_CMD_FRE);
    ahci_w32(port, 0x18, cmd);
    u64 start = tsc__fetch_us();
    while (tsc__fetch_us() - start < 500000ULL)
    {
        u32 cur = ahci_r32(port, 0x18);
        if (!(cur & (AHCI_PX_CMD_FR | AHCI_PX_CMD_CR)))
            break;
        __asm__ __volatile__("pause");
    }
}
static void ahci_start_port(volatile u8 *port)
{
    u64 start = tsc__fetch_us();
    while (tsc__fetch_us() - start < 500000ULL)
    {
        if (!(ahci_r32(port, 0x18) & AHCI_PX_CMD_CR))
            break;
        __asm__ __volatile__("pause");
    }
    u32 cmd = ahci_r32(port, 0x18) | AHCI_PX_CMD_SUD | AHCI_PX_CMD_POD;
    ahci_w32(port, 0x18, cmd | AHCI_PX_CMD_FRE);
    ahci_w32(port, 0x18, cmd | AHCI_PX_CMD_FRE | AHCI_PX_CMD_ST);
}
static void ahci_comreset_port(volatile u8 *port)
{
    ahci_stop_port(port);
    u32 sctl = ahci_r32(port, 0x2C);
    ahci_w32(port, 0x2C, (sctl & ~0x0FU) | 1U);
    tsc__delay_ms(2);
    ahci_w32(port, 0x2C, sctl & ~0x0FU);
    u64 start = tsc__fetch_us();
    while (tsc__fetch_us() - start < 100000ULL)
    {
        if ((ahci_r32(port, 0x28) & 0x0FU) == 3U)
            break;
        __asm__ __volatile__("pause");
    }
    ahci_w32(port, 0x30, 0xFFFFFFFFU);
    start = tsc__fetch_us();
    while (tsc__fetch_us() - start < 500000ULL)
    {
        if (!(ahci_r32(port, 0x20) & 0x88U))
            break;
        __asm__ __volatile__("pause");
    }
}
static void *ahci_alloc_dma(int pages, bool has_64a, bool is_zero)
{
    if (!has_64a)
        return is_zero ? pmm__malloc_dma32_flags(pages, PMM_NO_RECLAIM) : pmm__malloc_dma32_raw_flags(pages, PMM_NO_RECLAIM);
    if (pages == 1)
        return is_zero ? pmm__malloc_page_flags(PMM_NO_RECLAIM) : pmm__malloc_page_raw_flags(PMM_NO_RECLAIM);
    return is_zero ? pmm__malloc_pages_flags(pages, PMM_NO_RECLAIM) : pmm__malloc_pages_raw_flags(pages, PMM_NO_RECLAIM);
}
// locked: caller holds ctx->lock_ ->
static void ahci_recover_port__(volatile u8 *port)
{
    ahci_stop_port(port);
    ahci_w32(port, 0x30, 0xFFFFFFFFU);
    ahci_w32(port, 0x10, 0xFFFFFFFFU);
    ahci_comreset_port(port);
    ahci_start_port(port);
}
// locked: caller holds ctx->lock_ ->
static int ahci_exec_cmd__(struct ahci_port_ctx *ctx, u8 ata_cmd, u64 lba, u16 cnt, bool is_write, bool use_lba, u64 buf_phys, u32 bytes)
{
    if (bytes > 4U * 1024U * 1024U)
        return -err_inval;
    volatile u8 *port = ctx->port_mmio_;
    u64 start = tsc__fetch_us();
    for (;;)
    {
        u32 tfd = ahci_r32(port, 0x20);
        if (!(tfd & 0x88U))
            break;
        if (tsc__fetch_us() - start >= 5000000ULL)
        {
            ahci_recover_port__(port);
            return -err_io;
        }
        __asm__ __volatile__("pause");
    }
    ahci_w32(port, 0x10, 0xFFFFFFFFU);
    ahci_w32(port, 0x30, 0xFFFFFFFFU);
    struct ahci_cmd_hdr *hdr = (struct ahci_cmd_hdr *)ctx->clb_;
    memset(hdr, 0, sizeof(*hdr));
    hdr->flags_ = 5U | (is_write ? (1U << 6) : 0U);
    hdr->prdtl_ = (bytes > 0) ? 1U : 0U;
    hdr->prdbc_ = 0;
    u64 ctba_phys = (u64)ctx->ctba_;
    hdr->ctba_ = (u32)(ctba_phys & 0xFFFFFFFFU);
    hdr->ctbau_ = ctx->has_64a_ ? (u32)(ctba_phys >> 32) : 0U;
    memset(ctx->ctba_, 0, 256);
    struct ahci_fis_h2d *fis = (struct ahci_fis_h2d *)ctx->ctba_;
    fis->fis_type_ = 0x27;
    fis->pmport_c_ = 0x80;
    fis->command_ = ata_cmd;
    fis->device_ = use_lba ? 0x40 : 0x00;
    fis->lba0_ = (u8)(lba & 0xFFU);
    fis->lba1_ = (u8)((lba >> 8) & 0xFFU);
    fis->lba2_ = (u8)((lba >> 16) & 0xFFU);
    if (use_lba && !ctx->has_lba48_ && (ata_cmd == 0xC8 || ata_cmd == 0xCA))
    {
        fis->device_ = (u8)(0x40U | ((lba >> 24) & 0x0FU));
    }
    else
    {
        fis->lba3_ = (u8)((lba >> 24) & 0xFFU);
        fis->lba4_ = (u8)((lba >> 32) & 0xFFU);
        fis->lba5_ = (u8)((lba >> 40) & 0xFFU);
    }
    fis->countl_ = (u8)(cnt & 0xFFU);
    fis->counth_ = (u8)((cnt >> 8) & 0xFFU);
    if (bytes > 0)
    {
        struct ahci_prdt_entry *prdt = (struct ahci_prdt_entry *)(ctx->ctba_ + 0x80);
        prdt->dba_ = (u32)(buf_phys & 0xFFFFFFFFU);
        prdt->dbau_ = ctx->has_64a_ ? (u32)(buf_phys >> 32) : 0U;
        prdt->rsvd_ = 0;
        prdt->dbc_ = (bytes - 1U) | 1U;
    }
    __asm__ __volatile__("mfence" : : : "memory");
    ahci_w32(port, 0x38, 1U);
    start = tsc__fetch_us();
    for (;;)
    {
        u32 ci = ahci_r32(port, 0x38);
        u32 is = ahci_r32(port, 0x10);
        if (is & AHCI_PX_IS_TFES)
        {
            ahci_recover_port__(port);
            return -err_io;
        }
        if (!(ci & 1U))
        {
            __asm__ __volatile__("lfence" : : : "memory");
            u32 tfd = ahci_r32(port, 0x20);
            if (tfd & 0x01U)
                return -err_io;
            if (bytes > 0 && hdr->prdbc_ != bytes)
                return -err_io;
            return 0;
        }
        if (tsc__fetch_us() - start >= 5000000ULL)
        {
            ahci_recover_port__(port);
            return -err_io;
        }
        __asm__ __volatile__("pause");
    }
}
static int ahci__blk_read(void *ctx_ptr, u64 lba, u32 cnt, u8 *buf, bool is_contig)
{
    struct ahci_port_ctx *ctx = (struct ahci_port_ctx *)ctx_ptr;
    if (!ctx || !buf)
        return -err_inval;
    u64 lba_max = ctx->has_lba48_ ? (1ULL << 48) : (1ULL << 28);
    if (lba + (u64)cnt < lba || lba + (u64)cnt > ctx->sectors_ || lba + (u64)cnt > lba_max)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&ctx->lock_, &flags);
    u64 dma_limit = ctx->has_64a_ ? 0x1000000000ULL : 0x100000000ULL;
    u8 rd_cmd = ctx->has_lba48_ ? 0x25 : 0xC8;
    u32 done = 0;
    while (done < cnt)
    {
        u32 chunk = cnt - done;
        if (chunk > 128U)
            chunk = 128U;
        u32 bytes = chunk * 512U;
        u8 *dst = buf + (usize)done * 512U;
        bool can_direct = is_contig && (((u64)dst & 0xFFFULL) == 0) && ((u64)dst <= dma_limit - (u64)bytes);
        u64 dma_phys = can_direct ? (u64)dst : (u64)ctx->dma_buf_;
        int rc = ahci_exec_cmd__(ctx, rd_cmd, lba + done, (u16)chunk, false, true, dma_phys, bytes);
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
static int ahci__blk_write(void *ctx_ptr, u64 lba, u32 cnt, const u8 *buf, bool is_contig)
{
    struct ahci_port_ctx *ctx = (struct ahci_port_ctx *)ctx_ptr;
    if (!ctx || !buf)
        return -err_inval;
    u64 lba_max = ctx->has_lba48_ ? (1ULL << 48) : (1ULL << 28);
    if (lba + (u64)cnt < lba || lba + (u64)cnt > ctx->sectors_ || lba + (u64)cnt > lba_max)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&ctx->lock_, &flags);
    u64 dma_limit = ctx->has_64a_ ? 0x1000000000ULL : 0x100000000ULL;
    u8 wr_cmd = ctx->has_lba48_ ? 0x35 : 0xCA;
    u32 done = 0;
    while (done < cnt)
    {
        u32 chunk = cnt - done;
        if (chunk > 128U)
            chunk = 128U;
        u32 bytes = chunk * 512U;
        const u8 *src = buf + (usize)done * 512U;
        bool can_direct = is_contig && (((u64)src & 0xFFFULL) == 0) && ((u64)src <= dma_limit - (u64)bytes);
        u64 dma_phys = can_direct ? (u64)src : (u64)ctx->dma_buf_;
        if (!can_direct)
            memcpy(ctx->dma_buf_, src, bytes);
        int rc = ahci_exec_cmd__(ctx, wr_cmd, lba + done, (u16)chunk, true, true, dma_phys, bytes);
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
static void ahci__blk_flush(void *ctx_ptr)
{
    struct ahci_port_ctx *ctx = (struct ahci_port_ctx *)ctx_ptr;
    if (!ctx)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&ctx->lock_, &flags);
    ahci_exec_cmd__(ctx, ctx->has_lba48_ ? 0xEA : 0xE7, 0, 0, false, true, 0, 0);
    spin_unlock_irqrestore(&ctx->lock_, flags);
}
void ahci__init_dev(u8 bus, u8 slot, u8 func)
{
    u64 abar_phys = 0;
    u64 map_sz = 0;
    bool is_io = false;
    if (!pci__fetch_bar_size(bus, slot, func, 5, &abar_phys, &map_sz, &is_io) || is_io || !abar_phys)
        return;
    if (map_sz < 0x180ULL)
        return;
    if (map_sz > 65536ULL)
        map_sz = 65536ULL;
    pci__enable_bus_master(bus, slot, func);
    volatile u8 *abar = (volatile u8 *)vmm__map_mmio(abar_phys, map_sz);
    if (!abar)
        return;
    ahci_bios_handoff(abar);
    u32 ghc = ahci_r32(abar, 0x04);
    ahci_w32(abar, 0x04, ghc | AHCI_GHC_AE);
    u32 cap = ahci_r32(abar, 0x00);
    u32 pi = ahci_r32(abar, 0x0C);
    bool has_64a = (cap & AHCI_CAP_S64A) != 0;
    bool has_sss = (cap & AHCI_CAP_SSS) != 0;
    for (int p = 0; p < 32 && ahci_port_cnt__ < AHCI_MAX_PORTS; p++)
    {
        if (!(pi & (1U << p)))
            continue;
        if (0x100ULL + ((u64)p + 1ULL) * 0x80ULL > map_sz)
            break;
        volatile u8 *port = abar + 0x100U + (u32)(p * 0x80U);
        u32 ssts = ahci_r32(port, 0x28);
        if (has_sss && (ssts & 0x0FU) != 3U)
        {
            u32 pcmd = ahci_r32(port, 0x18);
            ahci_w32(port, 0x18, (pcmd & 0x0FFFFFFFU) | AHCI_PX_CMD_SUD | AHCI_PX_CMD_POD | (1U << 28));
            u64 sp_start = tsc__fetch_us();
            while (tsc__fetch_us() - sp_start < 20000ULL)
            {
                if ((ahci_r32(port, 0x28) & 0x0FU) == 3U)
                    break;
                __asm__ __volatile__("pause");
            }
            ssts = ahci_r32(port, 0x28);
        }
        if ((ssts & 0x0FU) != 3U)
            continue;
        if (((ssts >> 8) & 0x0FU) != 1U || (ahci_r32(port, 0x20) & 0x88U) != 0)
        {
            ahci_comreset_port(port);
            ssts = ahci_r32(port, 0x28);
        }
        if ((ssts & 0x0FU) != 3U || ((ssts >> 8) & 0x0FU) != 1U)
            continue;
        if (ahci_r32(port, 0x24) != AHCI_SIG_ATA)
            continue;
        u8 *clb = (u8 *)ahci_alloc_dma(1, has_64a, true);
        u8 *fb = (u8 *)ahci_alloc_dma(1, has_64a, true);
        u8 *ctba = (u8 *)ahci_alloc_dma(1, has_64a, true);
        u8 *dma_buf = (u8 *)ahci_alloc_dma(16, has_64a, false);
        if (!clb || !fb || !ctba || !dma_buf)
        {
            if (clb)
                pmm__mfree_page(clb);
            if (fb)
                pmm__mfree_page(fb);
            if (ctba)
                pmm__mfree_page(ctba);
            if (dma_buf)
                pmm__mfree_pages(dma_buf, 16);
            continue;
        }
        ahci_stop_port(port);
        ahci_w32(port, 0x00, (u32)((u64)clb & 0xFFFFFFFFU));
        ahci_w32(port, 0x04, has_64a ? (u32)((u64)clb >> 32) : 0U);
        ahci_w32(port, 0x08, (u32)((u64)fb & 0xFFFFFFFFU));
        ahci_w32(port, 0x0C, has_64a ? (u32)((u64)fb >> 32) : 0U);
        ahci_w32(port, 0x30, 0xFFFFFFFFU);
        ahci_w32(port, 0x10, 0xFFFFFFFFU);
        ahci_start_port(port);
        struct ahci_port_ctx *ctx = &ahci_ports__[ahci_port_cnt__];
        memset(ctx, 0, sizeof(*ctx));
        ctx->port_mmio_ = port;
        ctx->clb_ = clb;
        ctx->fb_ = fb;
        ctx->ctba_ = ctba;
        ctx->dma_buf_ = dma_buf;
        ctx->port_idx_ = p;
        ctx->has_64a_ = has_64a;
        ctx->lock_ = SMP_SPINLOCK_INIT;
        memset(dma_buf, 0, 512);
        if (ahci_exec_cmd__(ctx, 0xEC, 0, 0, false, false, (u64)dma_buf, 512) != 0)
        {
            ahci_stop_port(port);
            pmm__mfree_page(clb);
            pmm__mfree_page(fb);
            pmm__mfree_page(ctba);
            pmm__mfree_pages(dma_buf, 16);
            continue;
        }
        const u16 *id = (const u16 *)dma_buf;
        bool has_lba48 = (id[83] & (1U << 10)) != 0;
        u64 lba48 = ((u64)id[103] << 48) | ((u64)id[102] << 32) | ((u64)id[101] << 16) | (u64)id[100];
        u64 lba28 = ((u64)id[61] << 16) | (u64)id[60];
        ctx->has_lba48_ = has_lba48 && (lba48 != 0);
        ctx->sectors_ = ctx->has_lba48_ ? lba48 : lba28;
        if (ctx->sectors_ == 0)
        {
            ahci_stop_port(port);
            pmm__mfree_page(clb);
            pmm__mfree_page(fb);
            pmm__mfree_page(ctba);
            pmm__mfree_pages(dma_buf, 16);
            continue;
        }
        char name[16] = "ahci0";
        name[4] = (char)('0' + ahci_port_cnt__);
        ahci_port_cnt__++;
        serial__puts("ahci: port ");
        serial__put_dec((u64)p);
        serial__puts(" ready (");
        serial__puts(name);
        serial__puts(", ");
        serial__puts(has_64a ? "64-bit DMA)\n" : "32-bit DMA)\n");
        blk__register(-1, name, "ahci-sata", ctx->sectors_, 512, ahci__blk_read, ahci__blk_write, ahci__blk_flush, ctx);
    }
}

// end