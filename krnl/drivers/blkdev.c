// blkdev.c
// last updated: 02/12/2026
#include "blkdev.h"
#include "ata.h"
#include "core/lock.h"
#include "core/serial.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "posix/errno.h"
struct blk_part_ctx
{
    int parent_drive_;
    u64 start_lba_;
    u64 sect_cnt_;
};
static struct blk_dev blk_devs__[BLKDEV_MAX];
static smp_spinlock_t blk_lock__ = SMP_SPINLOCK_INIT;
static bool is_blk_init__ = false;
static u32 rd_le32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static u64 rd_le64(const u8 *p)
{
    return (u64)rd_le32(p) | ((u64)rd_le32(p + 4) << 32);
}
static int part__read(void *ctx, u64 lba, u32 cnt, u8 *buf, bool is_contig)
{
    struct blk_part_ctx *p = (struct blk_part_ctx *)ctx;
    if (!p || !buf || lba + (u64)cnt < lba || lba + (u64)cnt > p->sect_cnt_)
        return -err_inval;
    u32 done = 0;
    while (done < cnt)
    {
        u32 chunk = cnt - done;
        if (chunk > 255U)
            chunk = 255U;
        int res = blk__read_sects(p->parent_drive_, p->start_lba_ + lba + done, (u8)chunk, buf + ((u64)done * 512ULL), is_contig);
        if (res != 0)
            return res;
        done += chunk;
    }
    return 0;
}
static int part__write(void *ctx, u64 lba, u32 cnt, const u8 *buf)
{
    struct blk_part_ctx *p = (struct blk_part_ctx *)ctx;
    if (!p || !buf || lba + (u64)cnt < lba || lba + (u64)cnt > p->sect_cnt_)
        return -err_inval;
    u32 done = 0;
    while (done < cnt)
    {
        u32 chunk = cnt - done;
        if (chunk > 255U)
            chunk = 255U;
        int res = blk__write_sects(p->parent_drive_, p->start_lba_ + lba + done, (u8)chunk, buf + ((u64)done * 512ULL));
        if (res != 0)
            return res;
        done += chunk;
    }
    return 0;
}
static void part__flush(void *ctx)
{
    struct blk_part_ctx *p = (struct blk_part_ctx *)ctx;
    if (p)
        blk__flush(p->parent_drive_);
}
static int blk__register_ent(int slot, bool is_part, const char *name, const char *ctrl, u64 total_sects, u32 sect_sz, blk_rw_fn read_fn, blk_wr_fn write_fn, blk_flush_fn flush_fn, void *ctx)
{
    if (!read_fn || !name || sect_sz == 0)
        return -err_inval;
    if (!is_blk_init__)
        blk__init();
    irq_flags_t flags;
    spin_lock_irqsave(&blk_lock__, &flags);
    int target = -1;
    if (slot >= 0 && slot < BLKDEV_MAX && !blk_devs__[slot].is_used_)
    {
        target = slot;
    }
    else
    {
        for (int i = 4; i < BLKDEV_MAX; i++)
        {
            if (!blk_devs__[i].is_used_)
            {
                target = i;
                break;
            }
        }
        if (target < 0)
        {
            for (int i = 0; i < BLKDEV_MAX; i++)
            {
                if (!blk_devs__[i].is_used_)
                {
                    target = i;
                    break;
                }
            }
        }
    }
    if (target < 0)
    {
        spin_unlock_irqrestore(&blk_lock__, flags);
        return -err_nospc;
    }
    struct blk_dev *bd = &blk_devs__[target];
    memset(bd, 0, sizeof(*bd));
    bd->is_used_ = true;
    bd->is_part_ = is_part;
    strncpy(bd->name_, name, sizeof(bd->name_) - 1);
    if (ctrl)
        strncpy(bd->ctrl_, ctrl, sizeof(bd->ctrl_) - 1);
    bd->total_sects_ = total_sects;
    bd->sect_sz_ = sect_sz;
    bd->read_fn_ = read_fn;
    bd->write_fn_ = write_fn;
    bd->flush_fn_ = flush_fn;
    bd->ctx_ = ctx;
    spin_unlock_irqrestore(&blk_lock__, flags);
    serial__puts("blk: registered ");
    serial__puts(bd->name_);
    if (bd->ctrl_[0])
    {
        serial__puts(" (");
        serial__puts(bd->ctrl_);
        serial__puts(")");
    }
    serial__puts(" as drive #");
    serial__put_dec((u64)target);
    serial__puts(", ");
    serial__put_dec((total_sects * (u64)sect_sz) / (1024ULL * 1024ULL));
    serial__puts(" MiB\n");
    return target;
}
static void mk_part_name(const char *parent, int part_num, char *out_name, int cap)
{
    int i = 0;
    while (parent[i] && i < cap - 5)
    {
        out_name[i] = parent[i];
        i++;
    }
    out_name[i++] = 'p';
    if (part_num >= 10 && i < cap - 2)
        out_name[i++] = (char)('0' + (part_num / 10) % 10);
    if (i < cap - 1)
        out_name[i++] = (char)('0' + (part_num % 10));
    out_name[i] = '\0';
}
static bool has_partition(int raw_drive, u64 start_lba, u64 sect_cnt)
{
    for (int i = 0; i < BLKDEV_MAX; i++)
    {
        if (!blk_devs__[i].is_used_ || !blk_devs__[i].is_part_ || !blk_devs__[i].ctx_)
            continue;
        const struct blk_part_ctx *p = (const struct blk_part_ctx *)blk_devs__[i].ctx_;
        if (p->parent_drive_ == raw_drive && p->start_lba_ == start_lba && p->sect_cnt_ == sect_cnt)
            return true;
    }
    return false;
}
static void add_partition(int raw_drive, const char *raw_name, const char *ctrl, u64 raw_sects, int part_num, u64 start_lba, u64 sect_cnt)
{
    if (start_lba == 0 || sect_cnt == 0 || start_lba + sect_cnt < start_lba || start_lba + sect_cnt > raw_sects)
        return;
    if (has_partition(raw_drive, start_lba, sect_cnt))
        return;
    struct blk_part_ctx *pctx = (struct blk_part_ctx *)malloc_kern(sizeof(*pctx));
    if (!pctx)
        return;
    pctx->parent_drive_ = raw_drive;
    pctx->start_lba_ = start_lba;
    pctx->sect_cnt_ = sect_cnt;
    char pname[16];
    mk_part_name(raw_name, part_num, pname, sizeof(pname));
    if (blk__register_ent(-1, true, pname, ctrl, sect_cnt, 512, part__read, part__write, part__flush, pctx) < 0)
        mfree_kern(pctx);
}
static void blk__scan_partitions(int raw_drive)
{
    const struct blk_dev *bd = blk__fetch_dev(raw_drive);
    if (!bd || bd->is_part_ || bd->sect_sz_ != 512 || bd->total_sects_ < 34ULL)
        return;
    char raw_name[16];
    char raw_ctrl[16];
    u64 raw_sects = bd->total_sects_;
    strncpy(raw_name, bd->name_, sizeof(raw_name) - 1);
    raw_name[sizeof(raw_name) - 1] = '\0';
    strncpy(raw_ctrl, bd->ctrl_, sizeof(raw_ctrl) - 1);
    raw_ctrl[sizeof(raw_ctrl) - 1] = '\0';
    u8 *sec = (u8 *)malloc_kern(512);
    if (!sec)
        return;
    if (blk__read_sects(raw_drive, 0, 1, sec, false) != 0)
    {
        mfree_kern(sec);
        return;
    }
    bool has_mbr_sig = (sec[510] == 0x55 && sec[511] == 0xAA);
    u8 mbr_copy[512];
    memcpy(mbr_copy, sec, 512);
    if (blk__read_sects(raw_drive, 1, 1, sec, false) == 0 && memcmp(sec, "EFI PART", 8) == 0)
    {
        u64 part_lba = rd_le64(sec + 72);
        u32 num_ents = rd_le32(sec + 80);
        u32 ent_sz = rd_le32(sec + 84);
        if (num_ents > 128U)
            num_ents = 128U;
        if (part_lba >= 2ULL && ent_sz >= 128U && ent_sz <= 512U && (512U % ent_sz) == 0)
        {
            u32 per_sec = 512U / ent_sz;
            u32 total_secs = (num_ents + per_sec - 1U) / per_sec;
            int found = 0;
            for (u32 s = 0; s < total_secs; s++)
            {
                if (blk__read_sects(raw_drive, part_lba + s, 1, sec, false) != 0)
                    break;
                for (u32 e = 0; e < per_sec && (s * per_sec + e) < num_ents; e++)
                {
                    const u8 *ent = sec + e * ent_sz;
                    bool is_zero = true;
                    for (int k = 0; k < 16; k++)
                    {
                        if (ent[k] != 0)
                        {
                            is_zero = false;
                            break;
                        }
                    }
                    if (is_zero)
                        continue;
                    u64 first = rd_le64(ent + 32);
                    u64 last = rd_le64(ent + 40);
                    if (first > 0 && last >= first)
                    {
                        found++;
                        add_partition(raw_drive, raw_name, raw_ctrl, raw_sects, found, first, last - first + 1ULL);
                    }
                }
            }
            mfree_kern(sec);
            return;
        }
    }
    if (has_mbr_sig)
    {
        for (int i = 0; i < 4; i++)
        {
            const u8 *pe = mbr_copy + 446 + i * 16;
            u8 ptype = pe[4];
            u32 start = rd_le32(pe + 8);
            u32 len = rd_le32(pe + 12);
            if (ptype != 0 && ptype != 0xEEU && start > 0 && len > 0)
                add_partition(raw_drive, raw_name, raw_ctrl, raw_sects, i + 1, (u64)start, (u64)len);
        }
    }
    mfree_kern(sec);
}
void blk__init(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&blk_lock__, &flags);
    memset(blk_devs__, 0, sizeof(blk_devs__));
    is_blk_init__ = true;
    spin_unlock_irqrestore(&blk_lock__, flags);
}
int blk__register(int slot, const char *name, const char *ctrl, u64 total_sects, u32 sect_sz, blk_rw_fn read_fn, blk_wr_fn write_fn, blk_flush_fn flush_fn, void *ctx)
{
    int target = blk__register_ent(slot, false, name, ctrl, total_sects, sect_sz, read_fn, write_fn, flush_fn, ctx);
    if (target >= 0)
        blk__scan_partitions(target);
    return target;
}
const struct blk_dev *blk__fetch_dev(int drive)
{
    if (!is_blk_init__ || drive < 0 || drive >= BLKDEV_MAX)
        return 0;
    if (!blk_devs__[drive].is_used_)
        return 0;
    return &blk_devs__[drive];
}
int blk__read_sects(int drive, u64 lba, u8 cnt, u8 *buf, bool is_contig)
{
    if (cnt == 0)
        return 0;
    if (is_blk_init__)
    {
        if (drive < 0 || drive >= BLKDEV_MAX || !blk_devs__[drive].is_used_ || !blk_devs__[drive].read_fn_)
            return -err_io;
        return blk_devs__[drive].read_fn_(blk_devs__[drive].ctx_, lba, (u32)cnt, buf, is_contig);
    }
    return is_contig ? ata__read_sects_contig(drive, (u32)lba, cnt, buf) : ata__read_sects(drive, (u32)lba, cnt, buf);
}
int blk__write_sects(int drive, u64 lba, u8 cnt, const u8 *buf)
{
    if (cnt == 0)
        return 0;
    if (is_blk_init__)
    {
        if (drive < 0 || drive >= BLKDEV_MAX || !blk_devs__[drive].is_used_ || !blk_devs__[drive].write_fn_)
            return -err_io;
        return blk_devs__[drive].write_fn_(blk_devs__[drive].ctx_, lba, (u32)cnt, buf);
    }
    return ata__write_sects(drive, (u32)lba, cnt, buf);
}
int blk__rescan(int raw_drive)
{
    const struct blk_dev *bd = blk__fetch_dev(raw_drive);
    if (!bd)
        return -err_badf;
    if (bd->is_part_)
        return -err_inval;
    blk__scan_partitions(raw_drive);
    return 0;
}
void blk__flush(int drive)
{
    if (is_blk_init__)
    {
        if (drive >= 0 && drive < BLKDEV_MAX && blk_devs__[drive].is_used_ && blk_devs__[drive].flush_fn_)
            blk_devs__[drive].flush_fn_(blk_devs__[drive].ctx_);
        return;
    }
    ata__flush_cache(drive);
}

// end