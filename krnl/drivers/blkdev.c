// blkdev.c
// last updated: 19/11/2026
#include "blkdev.h"
#include "ata.h"
#include "core/lock.h"
#include "core/serial.h"
#include "dlib/string.h"
#include "posix/errno.h"
static struct blk_dev blk_devs__[BLKDEV_MAX];
static smp_spinlock_t blk_lock__ = SMP_SPINLOCK_INIT;
static bool is_blk_init__ = false;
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
const struct blk_dev *blk__fetch_dev(int drive)
{
    if (!is_blk_init__ || drive < 0 || drive >= BLKDEV_MAX)
        return 0;
    if (!blk_devs__[drive].is_used_)
        return 0;
    return &blk_devs__[drive];
}
int blk__read_sects(int drive, u32 lba, u8 cnt, u8 *buf, bool is_contig)
{
    if (cnt == 0)
        return 0;
    if (is_blk_init__ && drive >= 0 && drive < BLKDEV_MAX &&
        blk_devs__[drive].is_used_ && blk_devs__[drive].read_fn_)
        return blk_devs__[drive].read_fn_(blk_devs__[drive].ctx_, (u64)lba, (u32)cnt, buf, is_contig);
    return is_contig ? ata__read_sects_contig(drive, lba, cnt, buf) : ata__read_sects(drive, lba, cnt, buf);
}
int blk__write_sects(int drive, u32 lba, u8 cnt, const u8 *buf)
{
    if (cnt == 0)
        return 0;
    if (is_blk_init__ && drive >= 0 && drive < BLKDEV_MAX &&
        blk_devs__[drive].is_used_ && blk_devs__[drive].write_fn_)
        return blk_devs__[drive].write_fn_(blk_devs__[drive].ctx_, (u64)lba, (u32)cnt, buf);
    return ata__write_sects(drive, lba, cnt, buf);
}
void blk__flush(int drive)
{
    if (is_blk_init__ && drive >= 0 && drive < BLKDEV_MAX &&
        blk_devs__[drive].is_used_)
    {
        if (blk_devs__[drive].flush_fn_)
            blk_devs__[drive].flush_fn_(blk_devs__[drive].ctx_);
        return;
    }
    ata__flush_cache(drive);
}

// end