// blkdev.c
// last updated: 15/12/2026
#include "blkdev.h"
#include "ata.h"
#include "core/lock.h"
#include "core/serial.h"
#include "dlib/string.h"
#include "fs/vfs.h"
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
    return blk__read_sects(p->parent_drive_, p->start_lba_ + lba, cnt, buf, is_contig);
}
static int part__write(void *ctx, u64 lba, u32 cnt, const u8 *buf, bool is_contig)
{
    struct blk_part_ctx *p = (struct blk_part_ctx *)ctx;
    if (!p || !buf || lba + (u64)cnt < lba || lba + (u64)cnt > p->sect_cnt_)
        return -err_inval;
    return is_contig ? blk__write_sects_contig(p->parent_drive_, p->start_lba_ + lba, cnt, buf) : blk__write_sects(p->parent_drive_, p->start_lba_ + lba, cnt, buf);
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
    bd->is_part_ = is_part;
    bd->parent_drive_ = -1;
    strncpy(bd->name_, name, sizeof(bd->name_) - 1);
    if (ctrl)
        strncpy(bd->ctrl_, ctrl, sizeof(bd->ctrl_) - 1);
    bd->is_bcache_bypass_ = (ctrl && strcmp(ctrl, "loop") == 0);
    bd->total_sects_ = total_sects;
    bd->sect_sz_ = sect_sz;
    bd->read_fn_ = read_fn;
    bd->write_fn_ = write_fn;
    bd->flush_fn_ = flush_fn;
    bd->ctx_ = ctx;
    if (is_part && ctx)
    {
        const struct blk_part_ctx *p = (const struct blk_part_ctx *)ctx;
        bd->parent_drive_ = p->parent_drive_;
        bd->part_start_lba_ = p->start_lba_;
    }
    __atomic_store_n(&bd->is_used_, true, __ATOMIC_RELEASE);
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
    while (parent[i] && i < cap - 6)
    {
        out_name[i] = parent[i];
        i++;
    }
    if (i < cap - 1)
        out_name[i++] = 'p';
    char digs[12];
    int nd = 0;
    int v = (part_num > 0) ? part_num : 0;
    do
    {
        digs[nd++] = (char)('0' + (v % 10));
        v /= 10;
    } while (v > 0 && nd < 10);
    while (nd > 0 && i < cap - 1)
        out_name[i++] = digs[--nd];
    out_name[i] = '\0';
}
static bool has_partition(int raw_drive, u64 start_lba, u64 sect_cnt)
{
    irq_flags_t flags;
    spin_lock_irqsave(&blk_lock__, &flags);
    bool is_hit = false;
    for (int i = 0; i < BLKDEV_MAX; i++)
    {
        if (!blk_devs__[i].is_used_ || !blk_devs__[i].is_part_ || !blk_devs__[i].ctx_)
            continue;
        const struct blk_part_ctx *p = (const struct blk_part_ctx *)blk_devs__[i].ctx_;
        if (p->parent_drive_ == raw_drive && p->start_lba_ == start_lba && p->sect_cnt_ == sect_cnt)
        {
            is_hit = true;
            break;
        }
    }
    spin_unlock_irqrestore(&blk_lock__, flags);
    return is_hit;
}
static bool is_gpt_esp_guid(const u8 *guid)
{
    static const u8 esp_guid[16] = {
        0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11,
        0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B};
    return memcmp(guid, esp_guid, 16) == 0;
}
static bool is_gpt_triesta_root_name(const u8 *ent)
{
    static const char want[] = "TRIESTA-ROOT";
    for (int i = 0; want[i]; i++)
    {
        u8 lo = ent[56 + i * 2];
        u8 hi = ent[56 + i * 2 + 1];
        if (hi != 0 || lo != (u8)want[i])
            return false;
    }
    return ent[56 + 12 * 2] == 0 && ent[56 + 12 * 2 + 1] == 0;
}
static void add_partition(int raw_drive, const char *raw_name, const char *ctrl, u64 raw_sects, int part_num, u64 start_lba, u64 sect_cnt, bool is_esp, bool is_triesta_root)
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
    int slot = blk__register_ent(-1, true, pname, ctrl, sect_cnt, 512, part__read, part__write, part__flush, pctx);
    if (slot < 0)
    {
        mfree_kern(pctx);
        return;
    }
    blk_devs__[slot].is_efi_esp_ = is_esp;
    blk_devs__[slot].is_triesta_root_ = is_triesta_root;
}
static u32 gpt_crc32_step(u32 crc, const u8 *buf, usize len)
{
    for (usize i = 0; i < len; i++)
    {
        crc ^= (u32)buf[i];
        for (int b = 0; b < 8; b++)
            crc = (crc & 1U) ? ((crc >> 1) ^ 0xEDB88320U) : (crc >> 1);
    }
    return crc;
}
static u32 gpt_crc32(const u8 *buf, usize len)
{
    return ~gpt_crc32_step(0xFFFFFFFFU, buf, len);
}
static bool is_protective_mbr(const u8 *mbr)
{
    if (mbr[510] != 0x55 || mbr[511] != 0xAA)
        return false;
    for (int i = 0; i < 4; i++)
    {
        if (mbr[446 + i * 16 + 4] == 0xEEU)
            return true;
    }
    return false;
}
static bool is_gpt_hdr_valid(const u8 *sec, u64 expected_lba)
{
    if (memcmp(sec, "EFI PART", 8) != 0)
        return false;
    u32 hdr_sz = rd_le32(sec + 12);
    if (hdr_sz < 92U || hdr_sz > 512U)
        return false;
    if (rd_le64(sec + 24) != expected_lba)
        return false;
    u32 expected_crc = rd_le32(sec + 16);
    u8 tmp[512];
    memcpy(tmp, sec, hdr_sz);
    tmp[16] = 0;
    tmp[17] = 0;
    tmp[18] = 0;
    tmp[19] = 0;
    return gpt_crc32(tmp, hdr_sz) == expected_crc;
}
static bool try_scan_gpt(int raw_drive, const char *raw_name, const char *raw_ctrl, u64 raw_sects, u64 hdr_lba, u8 *sec)
{
    if (hdr_lba == 0 || hdr_lba >= raw_sects)
        return false;
    if (blk__read_sects(raw_drive, hdr_lba, 1, sec, false) != 0)
        return false;
    if (!is_gpt_hdr_valid(sec, hdr_lba))
        return false;
    u64 first_usable = rd_le64(sec + 40);
    u64 last_usable = rd_le64(sec + 48);
    u64 part_lba = rd_le64(sec + 72);
    u32 num_ents = rd_le32(sec + 80);
    u32 ent_sz = rd_le32(sec + 84);
    u32 part_crc_exp = rd_le32(sec + 88);
    if (first_usable < 2ULL || last_usable >= raw_sects || first_usable > last_usable)
        return false;
    if (num_ents == 0 || num_ents > 1024U)
        return false;
    if (ent_sz < 128U || ent_sz > 512U || (512U % ent_sz) != 0)
        return false;
    u32 per_sec = 512U / ent_sz;
    u32 total_secs = (num_ents + per_sec - 1U) / per_sec;
    if (part_lba < 2ULL || part_lba + (u64)total_secs < part_lba || part_lba + (u64)total_secs > raw_sects)
        return false;
    if (hdr_lba >= part_lba && hdr_lba < part_lba + (u64)total_secs)
        return false;
    u32 crc = 0xFFFFFFFFU;
    u64 rem = (u64)num_ents * (u64)ent_sz;
    for (u32 s = 0; s < total_secs; s++)
    {
        if (blk__read_sects(raw_drive, part_lba + s, 1, sec, false) != 0)
            return false;
        usize take = (rem < 512ULL) ? (usize)rem : 512U;
        crc = gpt_crc32_step(crc, sec, take);
        rem -= take;
    }
    if ((~crc) != part_crc_exp)
        return false;
    int added = 0;
    for (u32 s = 0; s < total_secs && added < 32; s++)
    {
        if (blk__read_sects(raw_drive, part_lba + s, 1, sec, false) != 0)
            break;
        for (u32 e = 0; e < per_sec && (s * per_sec + e) < num_ents && added < 32; e++)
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
            if (first >= first_usable && last <= last_usable && last >= first)
            {
                int part_idx = (int)(s * per_sec + e + 1U);
                bool is_esp = is_gpt_esp_guid(ent);
                bool is_troot = is_gpt_triesta_root_name(ent);
                add_partition(raw_drive, raw_name, raw_ctrl, raw_sects, part_idx, first, last - first + 1ULL, is_esp, is_troot);
                added++;
            }
        }
    }
    return true;
}
static int blk__unregister_parts(int raw_drive, bool is_force)
{
    void *to_free[BLKDEV_MAX];
    int free_cnt = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&blk_lock__, &flags);
    if (!is_force)
    {
        for (int i = 0; i < BLKDEV_MAX; i++)
        {
            if (!blk_devs__[i].is_used_ || !blk_devs__[i].is_part_)
                continue;
            if (blk_devs__[i].parent_drive_ != raw_drive)
                continue;
            if (__atomic_load_n(&blk_devs__[i].active_io_, __ATOMIC_ACQUIRE) > 0)
            {
                spin_unlock_irqrestore(&blk_lock__, flags);
                return -err_busy;
            }
        }
    }
    for (int i = 0; i < BLKDEV_MAX; i++)
    {
        if (!blk_devs__[i].is_used_ || !blk_devs__[i].is_part_)
            continue;
        if (blk_devs__[i].parent_drive_ != raw_drive)
            continue;
        __atomic_store_n(&blk_devs__[i].is_used_, false, __ATOMIC_RELEASE);
        while (__atomic_load_n(&blk_devs__[i].active_io_, __ATOMIC_ACQUIRE) > 0)
        {
            spin_unlock_irqrestore(&blk_lock__, flags);
            __asm__ __volatile__("pause");
            spin_lock_irqsave(&blk_lock__, &flags);
        }
        void *old_ctx = blk_devs__[i].ctx_;
        memset(&blk_devs__[i], 0, sizeof(blk_devs__[i]));
        if (old_ctx && free_cnt < BLKDEV_MAX)
            to_free[free_cnt++] = old_ctx;
    }
    spin_unlock_irqrestore(&blk_lock__, flags);
    for (int i = 0; i < free_cnt; i++)
        mfree_kern(to_free[i]);
    return 0;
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
    if (is_protective_mbr(mbr_copy))
    {
        if (try_scan_gpt(raw_drive, raw_name, raw_ctrl, raw_sects, 1ULL, sec))
        {
            mfree_kern(sec);
            return;
        }
        serial__puts("blk: primary GPT invalid on ");
        serial__puts(raw_name);
        serial__puts(", trying backup GPT\n");
        if (try_scan_gpt(raw_drive, raw_name, raw_ctrl, raw_sects, raw_sects - 1ULL, sec))
        {
            serial__puts("blk: recovered backup GPT on ");
            serial__puts(raw_name);
            serial__puts("\n");
            mfree_kern(sec);
            return;
        }
    }
    if (has_mbr_sig)
    {
        int next_log = 5;
        for (int i = 0; i < 4; i++)
        {
            const u8 *pe = mbr_copy + 446 + i * 16;
            u8 ptype = pe[4];
            u32 start = rd_le32(pe + 8);
            u32 len = rd_le32(pe + 12);
            if (ptype == 0x05U || ptype == 0x0FU || ptype == 0x85U)
            {
                u64 ext_base = (u64)start;
                u64 ext_end = ext_base + (u64)len;
                if (ext_base == 0 || ext_end < ext_base || ext_end > raw_sects)
                    continue;
                u64 ebr_lba = ext_base;
                u64 seen_ebrs[16];
                int seen_cnt = 0;
                for (int hop = 0; hop < 16 && ebr_lba >= ext_base && ebr_lba < ext_end; hop++)
                {
                    bool is_cyc = false;
                    for (int s = 0; s < seen_cnt; s++)
                    {
                        if (seen_ebrs[s] == ebr_lba)
                            is_cyc = true;
                    }
                    if (is_cyc)
                        break;
                    seen_ebrs[seen_cnt++] = ebr_lba;
                    if (blk__read_sects(raw_drive, ebr_lba, 1, sec, false) != 0)
                        break;
                    if (sec[510] != 0x55 || sec[511] != 0xAA)
                        break;
                    const u8 *le = sec + 446;
                    u8 ltype = le[4];
                    u32 lstart = rd_le32(le + 8);
                    u32 llen = rd_le32(le + 12);
                    u64 pstart = ebr_lba + (u64)lstart;
                    if (ltype != 0 && lstart > 0 && llen > 0 && pstart >= ext_base &&
                        pstart + (u64)llen >= pstart && pstart + (u64)llen <= ext_end)
                        add_partition(raw_drive, raw_name, raw_ctrl, raw_sects, next_log++, pstart, (u64)llen, ltype == 0xEFU, false);
                    const u8 *ne = sec + 462;
                    u32 nstart = rd_le32(ne + 8);
                    if (ne[4] == 0 || nstart == 0)
                        break;
                    ebr_lba = ext_base + (u64)nstart;
                }
                continue;
            }
            if (ptype != 0 && ptype != 0xEEU && start > 0 && len > 0)
                add_partition(raw_drive, raw_name, raw_ctrl, raw_sects, i + 1, (u64)start, (u64)len, ptype == 0xEFU, false);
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
    if (!__atomic_load_n(&blk_devs__[drive].is_used_, __ATOMIC_ACQUIRE))
        return 0;
    return &blk_devs__[drive];
}
int blk__resolve_phys(int drive, u64 lba, u64 cnt, int *out_drive, u64 *out_lba)
{
    const struct blk_dev *bd = blk__fetch_dev(drive);
    if (!bd)
        return -err_noent;
    if (cnt > 0 && (lba + cnt < lba || lba + cnt > bd->total_sects_))
        return -err_inval;
    if (bd->is_part_ && bd->parent_drive_ >= 0)
    {
        if (out_drive)
            *out_drive = bd->parent_drive_;
        if (out_lba)
            *out_lba = bd->part_start_lba_ + lba;
        return 0;
    }
    if (out_drive)
        *out_drive = drive;
    if (out_lba)
        *out_lba = lba;
    return 0;
}
bool is_blk_overlapping(int d1, int d2)
{
    if (d1 < 0 || d2 < 0)
        return false;
    if (d1 == d2)
        return true;
    const struct blk_dev *b1 = blk__fetch_dev(d1);
    const struct blk_dev *b2 = blk__fetch_dev(d2);
    if (!b1 || !b2)
        return false;
    int p1 = (b1->is_part_ && b1->parent_drive_ >= 0) ? b1->parent_drive_ : d1;
    int p2 = (b2->is_part_ && b2->parent_drive_ >= 0) ? b2->parent_drive_ : d2;
    if (p1 != p2)
        return false;
    if (!b1->is_part_ || !b2->is_part_)
        return true;
    u64 s1 = b1->part_start_lba_;
    u64 e1 = s1 + b1->total_sects_;
    u64 s2 = b2->part_start_lba_;
    u64 e2 = s2 + b2->total_sects_;
    return (s1 < e2 && s2 < e1);
}
int blk__read_sects(int drive, u64 lba, u32 cnt, u8 *buf, bool is_contig)
{
    if (cnt == 0)
        return 0;
    if (!buf)
        return -err_inval;
    if (is_blk_init__)
    {
        if (drive < 0 || drive >= BLKDEV_MAX)
            return -err_io;
        irq_flags_t flags;
        spin_lock_irqsave(&blk_lock__, &flags);
        struct blk_dev *bd = &blk_devs__[drive];
        if (!bd->is_used_ || !bd->read_fn_)
        {
            spin_unlock_irqrestore(&blk_lock__, flags);
            return -err_io;
        }
        if (lba + (u64)cnt < lba || (bd->total_sects_ > 0 && lba + (u64)cnt > bd->total_sects_))
        {
            spin_unlock_irqrestore(&blk_lock__, flags);
            return -err_inval;
        }
        blk_rw_fn fn = bd->read_fn_;
        void *ctx = bd->ctx_;
        __atomic_add_fetch(&bd->active_io_, 1, __ATOMIC_ACQ_REL);
        spin_unlock_irqrestore(&blk_lock__, flags);
        int rc = fn(ctx, lba, cnt, buf, is_contig);
        __atomic_sub_fetch(&bd->active_io_, 1, __ATOMIC_ACQ_REL);
        return rc;
    }
    u32 done = 0;
    while (done < cnt)
    {
        u32 chunk = cnt - done;
        if (chunk > 255U)
            chunk = 255U;
        u8 *dst = buf + ((u64)done * 512ULL);
        int res = is_contig ? ata__read_sects_contig(drive, (u32)(lba + done), (u8)chunk, dst) : ata__read_sects(drive, (u32)(lba + done), (u8)chunk, dst);
        if (res != 0)
            return res;
        done += chunk;
    }
    return 0;
}
static int blk__write_sects_ex(int drive, u64 lba, u32 cnt, const u8 *buf, bool is_contig)
{
    if (cnt == 0)
        return 0;
    if (!buf)
        return -err_inval;
    if (is_blk_init__)
    {
        if (drive < 0 || drive >= BLKDEV_MAX)
            return -err_io;
        irq_flags_t flags;
        spin_lock_irqsave(&blk_lock__, &flags);
        struct blk_dev *bd = &blk_devs__[drive];
        if (!bd->is_used_ || !bd->write_fn_)
        {
            spin_unlock_irqrestore(&blk_lock__, flags);
            return -err_io;
        }
        if (lba + (u64)cnt < lba || (bd->total_sects_ > 0 && lba + (u64)cnt > bd->total_sects_))
        {
            spin_unlock_irqrestore(&blk_lock__, flags);
            return -err_inval;
        }
        blk_wr_fn fn = bd->write_fn_;
        void *ctx = bd->ctx_;
        __atomic_add_fetch(&bd->active_io_, 1, __ATOMIC_ACQ_REL);
        spin_unlock_irqrestore(&blk_lock__, flags);
        int rc = fn(ctx, lba, cnt, buf, is_contig);
        __atomic_sub_fetch(&bd->active_io_, 1, __ATOMIC_ACQ_REL);
        return rc;
    }
    u32 done = 0;
    while (done < cnt)
    {
        u32 chunk = cnt - done;
        if (chunk > 255U)
            chunk = 255U;
        int res = ata__write_sects(drive, (u32)(lba + done), (u8)chunk, buf + ((u64)done * 512ULL));
        if (res != 0)
            return res;
        done += chunk;
    }
    return 0;
}
int blk__write_sects(int drive, u64 lba, u32 cnt, const u8 *buf)
{
    return blk__write_sects_ex(drive, lba, cnt, buf, false);
}
int blk__write_sects_contig(int drive, u64 lba, u32 cnt, const u8 *buf)
{
    return blk__write_sects_ex(drive, lba, cnt, buf, true);
}
void blk__unregister(int drive)
{
    if (!is_blk_init__ || drive < 0 || drive >= BLKDEV_MAX)
        return;
    blk__unregister_parts(drive, true);
    irq_flags_t flags;
    spin_lock_irqsave(&blk_lock__, &flags);
    if (blk_devs__[drive].is_used_)
    {
        __atomic_store_n(&blk_devs__[drive].is_used_, false, __ATOMIC_RELEASE);
        while (__atomic_load_n(&blk_devs__[drive].active_io_, __ATOMIC_ACQUIRE) > 0)
        {
            spin_unlock_irqrestore(&blk_lock__, flags);
            __asm__ __volatile__("pause");
            spin_lock_irqsave(&blk_lock__, &flags);
        }
        blk_devs__[drive].name_[0] = '\0';
        blk_devs__[drive].read_fn_ = 0;
        blk_devs__[drive].write_fn_ = 0;
        blk_devs__[drive].flush_fn_ = 0;
        blk_devs__[drive].ctx_ = 0;
        blk_devs__[drive].parent_drive_ = -1;
        blk_devs__[drive].total_sects_ = 0;
    }
    spin_unlock_irqrestore(&blk_lock__, flags);
}
int blk__rescan(int raw_drive)
{
    const struct blk_dev *bd = blk__fetch_dev(raw_drive);
    if (!bd)
        return -err_badf;
    if (bd->is_part_)
        return -err_inval;
    if (is_vfs_blk_mounted(raw_drive))
        return -err_busy;
    int rc = blk__unregister_parts(raw_drive, false);
    if (rc != 0)
        return rc;
    blk__scan_partitions(raw_drive);
    return 0;
}
void blk__flush(int drive)
{
    if (is_blk_init__)
    {
        if (drive < 0 || drive >= BLKDEV_MAX)
            return;
        irq_flags_t flags;
        spin_lock_irqsave(&blk_lock__, &flags);
        struct blk_dev *bd = &blk_devs__[drive];
        if (!bd->is_used_ || !bd->flush_fn_)
        {
            spin_unlock_irqrestore(&blk_lock__, flags);
            return;
        }
        blk_flush_fn fn = bd->flush_fn_;
        void *ctx = bd->ctx_;
        __atomic_add_fetch(&bd->active_io_, 1, __ATOMIC_ACQ_REL);
        spin_unlock_irqrestore(&blk_lock__, flags);
        fn(ctx);
        __atomic_sub_fetch(&bd->active_io_, 1, __ATOMIC_ACQ_REL);
        return;
    }
    ata__flush_cache(drive);
}

// end