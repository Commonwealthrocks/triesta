// ata.c
// last updated: 13/12/2026
#include "ata.h"
#include "blkdev.h"
#include "core/io.h"
#include "core/lock.h"
#include "arch/smp.h"
#include "crypto/random.h"
#include "mm/pmm.h"
#include "dlib/string.h"
#include "posix/errno.h"
struct bmide_prdt_entry
{
    u32 phys_addr_;
    u16 byte_cnt_;
    u16 flags_;
} __attribute__((packed));
static smp_spinlock_t ata_lock__ = SMP_SPINLOCK_INIT;
static u16 bmide_base__ = 0;
static struct bmide_prdt_entry *bmide_prdt__ = 0;
static u8 *bmide_bounce__ = 0;
static inline u16 ata__base_port(int drive)
{
    return (drive >= 2) ? 0x170 : 0x1F0;
}
static inline u16 ata__ctrl_port(int drive)
{
    return (drive >= 2) ? 0x376 : 0x3F6;
}
static int ata__wait(u16 base)
{
    for (int i = 0; i < 4; i++)
        inb(base + 7);
    for (u32 spin = 0; spin < 2000000U; spin++)
    {
        u8 st = inb(base + 7);
        if (st & 0x21U)
            return -err_io;
        if (!(st & 0x80U) && (st & 0x08U))
            return 0;
        __asm__ __volatile__("pause");
    }
    return -err_io;
}
static int ata__wait_bsy(u16 base)
{
    for (int i = 0; i < 4; i++)
        inb(base + 7);
    for (u32 spin = 0; spin < 2000000U; spin++)
    {
        u8 st = inb(base + 7);
        if (st & 0x21U)
            return -err_io;
        if (!(st & 0x80U))
            return 0;
        __asm__ __volatile__("pause");
    }
    return -err_io;
}
static int ata__wait_drq(u16 base)
{
    for (u32 spin = 0; spin < 2000000U; spin++)
    {
        u8 st = inb(base + 7);
        if (st & 0x21U)
            return -err_io;
        if (st & 0x08U)
            return 0;
        __asm__ __volatile__("pause");
    }
    return -err_io;
}
void ata__init_bmide(u16 bm_base)
{
    if (!bm_base || bmide_base__)
        return;
    struct bmide_prdt_entry *prdt = (struct bmide_prdt_entry *)pmm__malloc_page();
    u8 *bounce = (u8 *)pmm__malloc_pages(16);
    if (!prdt || !bounce ||
        (u64)prdt >= 0x100000000ULL ||
        (u64)bounce + 65536ULL > 0x100000000ULL)
    {
        if (prdt)
            pmm__mfree_page(prdt);
        if (bounce)
        {
            for (int i = 0; i < 16; i++)
                pmm__mfree_page(bounce + (i * 4096));
        }
        return;
    }
    memset(prdt, 0, 4096);
    bmide_prdt__ = prdt;
    bmide_bounce__ = bounce;
    bmide_base__ = bm_base;
}
// locked: caller holds ata_lock__ ->
static int ata__dma_rw__(int drive, u32 lba, u8 sec_cnt, void *buf, bool is_write, bool contig_ok)
{
    if (!bmide_base__ || !bmide_prdt__ || !bmide_bounce__ || sec_cnt < 1 || sec_cnt > 128)
        return -err_inval;
    u32 total_bytes = (u32)sec_cnt * 512U;
    u64 buf_addr = (u64)buf;
    bool direct = (!is_write && contig_ok &&
                   buf_addr >= 0x100000ULL &&
                   buf_addr + total_bytes <= 0x100000000ULL &&
                   (buf_addr & 0x3ULL) == 0);
    if (is_write)
        memcpy(bmide_bounce__, buf, total_bytes);
    u64 phys = direct ? buf_addr : (u64)bmide_bounce__;
    u32 rem = total_bytes;
    int prdt_idx = 0;
    while (rem > 0)
    {
        if (prdt_idx >= 8)
            return -err_inval;
        u64 boundary_rem = 0x10000ULL - (phys & 0xFFFFULL);
        u32 chunk = (rem < boundary_rem) ? rem : (u32)boundary_rem;
        bmide_prdt__[prdt_idx].phys_addr_ = (u32)phys;
        bmide_prdt__[prdt_idx].byte_cnt_ = (u16)(chunk & 0xFFFFU);
        rem -= chunk;
        phys += chunk;
        bmide_prdt__[prdt_idx].flags_ = (rem == 0) ? 0x8000U : 0x0000U;
        prdt_idx++;
    }
    u16 base = ata__base_port(drive);
    u16 ctrl = ata__ctrl_port(drive);
    u16 bm_port = (u16)(bmide_base__ + ((drive >= 2) ? 8U : 0U));
    u8 dir_bit = is_write ? 0x00U : 0x08U;
    outb(ctrl, 0x00);
    outb(bm_port + 0, 0x00);
    outb(bm_port + 2, 0x06);
    outl(bm_port + 4, (u32)(u64)bmide_prdt__);
    outb(bm_port + 0, dir_bit);
    u8 drive_sel = ((drive & 1) == 0) ? 0xE0 : 0xF0;
    outb(base + 6, (u8)(drive_sel | ((lba >> 24) & 0x0F)));
    for (int i = 0; i < 4; i++)
        inb(base + 7);
    ata__wait_bsy(base);
    outb(base + 2, sec_cnt);
    outb(base + 3, (u8)(lba & 0xFF));
    outb(base + 4, (u8)((lba >> 8) & 0xFF));
    outb(base + 5, (u8)((lba >> 16) & 0xFF));
    outb(base + 7, is_write ? 0xCA : 0xC8);
    outb(bm_port + 0, (u8)(dir_bit | 0x01U));
    bool ok = false;
    for (u32 spin = 0; spin < 5000000U; spin++)
    {
        u8 bm_st = inb(bm_port + 2);
        if (bm_st & 0x02U)
        {
            ok = false;
            break;
        }
        if ((bm_st & 0x04U) || !(bm_st & 0x01U))
        {
            ata__wait_bsy(base);
            u8 ata_st = inb(base + 7);
            if (!(ata_st & 0x21U))
                ok = true;
            break;
        }
        __asm__ __volatile__("pause");
    }
    outb(bm_port + 0, 0x00);
    outb(bm_port + 2, 0x06);
    if (!ok)
        return -err_io;
    if (!is_write && !direct)
        memcpy(buf, bmide_bounce__, total_bytes);
    return 0;
}
static int ata__read_sects_opt__(int drive, u32 lba, u8 sec_cnt, u8 *buf, bool contig_ok)
{
    if (lba > 0x0FFFFFFFU || (u64)lba + sec_cnt > 0x10000000ULL)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&ata_lock__, &flags);
    if (sec_cnt >= 1 && sec_cnt <= 128 &&
        ata__dma_rw__(drive, lba, sec_cnt, buf, false, contig_ok) == 0)
    {
        spin_unlock_irqrestore(&ata_lock__, flags);
        csprng__add_entropy_u64(((u64)lba << 8) ^ (u64)sec_cnt);
        return 0;
    }
    u16 base = ata__base_port(drive);
    u8 drive_sel = ((drive & 1) == 0) ? 0xE0 : 0xF0;
    outb(base + 6, (u8)(drive_sel | ((lba >> 24) & 0x0F)));
    for (int i = 0; i < 4; i++)
        inb(base + 7);
    outb(base + 2, sec_cnt);
    outb(base + 3, (u8)lba);
    outb(base + 4, (u8)(lba >> 8));
    outb(base + 5, (u8)(lba >> 16));
    outb(base + 7, 0x20);
    for (int i = 0; i < 4; i++)
        inb(base + 7);
    u16 *ptr = (u16 *)buf;
    for (int i = 0; i < sec_cnt; i++)
    {
        if (ata__wait(base) != 0)
        {
            spin_unlock_irqrestore(&ata_lock__, flags);
            return -err_io;
        }
        unsigned long words = 256;
        __asm__ __volatile__("cld; rep insw" : "+D"(ptr), "+c"(words) : "d"(base) : "memory");
    }
    spin_unlock_irqrestore(&ata_lock__, flags);
    return 0;
}
int ata__read_sects(int drive, u32 lba, u8 sec_cnt, u8 *buf)
{
    return ata__read_sects_opt__(drive, lba, sec_cnt, buf, false);
}
int ata__read_sects_contig(int drive, u32 lba, u8 sec_cnt, u8 *buf)
{
    return ata__read_sects_opt__(drive, lba, sec_cnt, buf, true);
}
int ata__write_sects(int drive, u32 lba, u8 sec_cnt, const u8 *buf)
{
    if (lba > 0x0FFFFFFFU || (u64)lba + sec_cnt > 0x10000000ULL)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&ata_lock__, &flags);
    if (sec_cnt >= 1 && sec_cnt <= 128 &&
        ata__dma_rw__(drive, lba, sec_cnt, (void *)buf, true, false) == 0)
    {
        spin_unlock_irqrestore(&ata_lock__, flags);
        return 0;
    }
    u16 base = ata__base_port(drive);
    u8 drive_sel = ((drive & 1) == 0) ? 0xE0 : 0xF0;
    outb(base + 6, (u8)(drive_sel | ((lba >> 24) & 0x0F)));
    for (int i = 0; i < 4; i++)
        inb(base + 7);
    ata__wait_bsy(base);
    outb(base + 2, sec_cnt);
    outb(base + 3, (u8)(lba & 0xFF));
    outb(base + 4, (u8)((lba >> 8) & 0xFF));
    outb(base + 5, (u8)((lba >> 16) & 0xFF));
    outb(base + 7, 0x30);
    for (int i = 0; i < 4; i++)
        inb(base + 7);
    const u16 *ptr = (const u16 *)buf;
    for (int i = 0; i < sec_cnt; i++)
    {
        if (ata__wait_bsy(base) != 0 || ata__wait_drq(base) != 0)
        {
            spin_unlock_irqrestore(&ata_lock__, flags);
            return -err_io;
        }
        unsigned long words = 256;
        __asm__ __volatile__("cld; rep outsw" : "+S"(ptr), "+c"(words) : "d"(base) : "memory");
    }
    ata__wait_bsy(base);
    spin_unlock_irqrestore(&ata_lock__, flags);
    return 0;
}
void ata__flush_cache(int drive)
{
    irq_flags_t flags;
    spin_lock_irqsave(&ata_lock__, &flags);
    u16 base = ata__base_port(drive);
    u8 drive_sel = ((drive & 1) == 0) ? 0xE0 : 0xF0;
    outb(base + 6, drive_sel);
    for (int i = 0; i < 4; i++)
        inb(base + 7);
    ata__wait_bsy(base);
    outb(base + 7, 0xE7);
    for (int i = 0; i < 4; i++)
        inb(base + 7);
    ata__wait_bsy(base);
    spin_unlock_irqrestore(&ata_lock__, flags);
}
static int ata__read_sects_lba48__(int drive, u64 lba, u8 sec_cnt, u8 *buf)
{
    if (lba > 0x0000FFFFFFFFFFFFULL || (u64)sec_cnt > 0x0001000000000000ULL - lba)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&ata_lock__, &flags);
    u16 base = ata__base_port(drive);
    u8 drive_sel = ((drive & 1) == 0) ? 0x40 : 0x50;
    outb(base + 6, drive_sel);
    for (int i = 0; i < 4; i++)
        inb(base + 7);
    if (ata__wait_bsy(base) != 0)
    {
        spin_unlock_irqrestore(&ata_lock__, flags);
        return -err_io;
    }
    outb(base + 2, 0);
    outb(base + 3, (u8)((lba >> 24) & 0xFF));
    outb(base + 4, (u8)((lba >> 32) & 0xFF));
    outb(base + 5, (u8)((lba >> 40) & 0xFF));
    outb(base + 2, sec_cnt);
    outb(base + 3, (u8)(lba & 0xFF));
    outb(base + 4, (u8)((lba >> 8) & 0xFF));
    outb(base + 5, (u8)((lba >> 16) & 0xFF));
    outb(base + 7, 0x24);
    for (int i = 0; i < 4; i++)
        inb(base + 7);
    u16 *ptr = (u16 *)buf;
    for (int i = 0; i < sec_cnt; i++)
    {
        if (ata__wait(base) != 0)
        {
            spin_unlock_irqrestore(&ata_lock__, flags);
            return -err_io;
        }
        unsigned long words = 256;
        __asm__ __volatile__("cld; rep insw" : "+D"(ptr), "+c"(words) : "d"(base) : "memory");
    }
    spin_unlock_irqrestore(&ata_lock__, flags);
    return 0;
}
static int ata__write_sects_lba48__(int drive, u64 lba, u8 sec_cnt, const u8 *buf)
{
    if (lba > 0x0000FFFFFFFFFFFFULL || (u64)sec_cnt > 0x0001000000000000ULL - lba)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&ata_lock__, &flags);
    u16 base = ata__base_port(drive);
    u8 drive_sel = ((drive & 1) == 0) ? 0x40 : 0x50;
    outb(base + 6, drive_sel);
    for (int i = 0; i < 4; i++)
        inb(base + 7);
    if (ata__wait_bsy(base) != 0)
    {
        spin_unlock_irqrestore(&ata_lock__, flags);
        return -err_io;
    }
    outb(base + 2, 0);
    outb(base + 3, (u8)((lba >> 24) & 0xFF));
    outb(base + 4, (u8)((lba >> 32) & 0xFF));
    outb(base + 5, (u8)((lba >> 40) & 0xFF));
    outb(base + 2, sec_cnt);
    outb(base + 3, (u8)(lba & 0xFF));
    outb(base + 4, (u8)((lba >> 8) & 0xFF));
    outb(base + 5, (u8)((lba >> 16) & 0xFF));
    outb(base + 7, 0x34);
    for (int i = 0; i < 4; i++)
        inb(base + 7);
    const u16 *ptr = (const u16 *)buf;
    for (int i = 0; i < sec_cnt; i++)
    {
        if (ata__wait_bsy(base) != 0 || ata__wait_drq(base) != 0)
        {
            spin_unlock_irqrestore(&ata_lock__, flags);
            return -err_io;
        }
        unsigned long words = 256;
        __asm__ __volatile__("cld; rep outsw" : "+S"(ptr), "+c"(words) : "d"(base) : "memory");
    }
    ata__wait_bsy(base);
    spin_unlock_irqrestore(&ata_lock__, flags);
    return 0;
}
static int ata__blk_read(void *ctx, u64 lba, u32 cnt, u8 *buf, bool is_contig)
{
    int drive = (int)(u64)ctx;
    if (cnt > 0 && (lba > 0x0000FFFFFFFFFFFFULL || (u64)cnt > 0x0001000000000000ULL - lba))
        return -err_inval;
    u32 done = 0;
    while (done < cnt)
    {
        u32 chunk = cnt - done;
        if (chunk > 128U)
            chunk = 128U;
        u64 cur_lba = lba + done;
        int rc = 0;
        if (cur_lba + chunk > 0x10000000ULL)
            rc = ata__read_sects_lba48__(drive, cur_lba, (u8)chunk, buf + (usize)done * 512U);
        else
            rc = is_contig ? ata__read_sects_contig(drive, (u32)cur_lba, (u8)chunk, buf + (usize)done * 512U) : ata__read_sects(drive, (u32)cur_lba, (u8)chunk, buf + (usize)done * 512U);
        if (rc != 0)
            return rc;
        done += chunk;
    }
    return 0;
}
static int ata__blk_write(void *ctx, u64 lba, u32 cnt, const u8 *buf, bool is_contig)
{
    (void)is_contig;
    int drive = (int)(u64)ctx;
    if (cnt > 0 && (lba > 0x0000FFFFFFFFFFFFULL || (u64)cnt > 0x0001000000000000ULL - lba))
        return -err_inval;
    u32 done = 0;
    while (done < cnt)
    {
        u32 chunk = cnt - done;
        if (chunk > 128U)
            chunk = 128U;
        u64 cur_lba = lba + done;
        int rc = 0;
        if (cur_lba + chunk > 0x10000000ULL)
            rc = ata__write_sects_lba48__(drive, cur_lba, (u8)chunk, buf + (usize)done * 512U);
        else
            rc = ata__write_sects(drive, (u32)cur_lba, (u8)chunk, buf + (usize)done * 512U);
        if (rc != 0)
            return rc;
        done += chunk;
    }
    return 0;
}
static void ata__blk_flush(void *ctx)
{
    ata__flush_cache((int)(u64)ctx);
}
static bool ata__identify_drive(int drive, u64 *out_sects)
{
    u16 base = ata__base_port(drive);
    if (inb(base + 7) == 0xFFU)
        return false;
    u8 drive_sel = ((drive & 1) == 0) ? 0xA0 : 0xB0;
    outb(base + 6, drive_sel);
    for (int i = 0; i < 4; i++)
        inb(base + 7);
    outb(base + 2, 0);
    outb(base + 3, 0);
    outb(base + 4, 0);
    outb(base + 5, 0);
    outb(base + 7, 0xEC);
    u8 st = inb(base + 7);
    if (st == 0 || st == 0xFFU)
        return false;
    for (u32 spin = 0; spin < 100000U; spin++)
    {
        st = inb(base + 7);
        if (!(st & 0x80U))
            break;
        __asm__ __volatile__("pause");
    }
    if (st & 0x80U)
        return false;
    if (inb(base + 4) != 0 || inb(base + 5) != 0)
        return false;
    for (u32 spin = 0; spin < 100000U; spin++)
    {
        st = inb(base + 7);
        if (st & 0x01U)
            return false;
        if (st & 0x08U)
            break;
        __asm__ __volatile__("pause");
    }
    if (!(st & 0x08U))
        return false;
    u16 id[256];
    u16 *dst = id;
    unsigned long words = 256;
    __asm__ __volatile__("cld; rep insw" : "+D"(dst), "+c"(words) : "d"(base) : "memory");
    u64 lba48 = ((u64)id[103] << 48) | ((u64)id[102] << 32) | ((u64)id[101] << 16) | (u64)id[100];
    u64 lba28 = ((u64)id[61] << 16) | (u64)id[60];
    *out_sects = lba48 ? lba48 : lba28;
    return *out_sects > 0;
}
void ata__probe_all(void)
{
    static const char *const names[4] = {"ata0", "ata1", "ata2", "ata3"};
    for (int d = 0; d < 4; d++)
    {
        u64 sects = 0;
        irq_flags_t flags;
        spin_lock_irqsave(&ata_lock__, &flags);
        bool ok = ata__identify_drive(d, &sects);
        spin_unlock_irqrestore(&ata_lock__, flags);
        if (ok)
            blk__register(d, names[d], "ata-ide", sects, 512, ata__blk_read, ata__blk_write, ata__blk_flush, (void *)(u64)d);
    }
}

// end