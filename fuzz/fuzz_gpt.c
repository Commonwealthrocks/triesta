// fuzz_gpt.c
// last updated: 16/12/2026
#include "fuzz_common.h"
#include "types.h"
#include "posix/errno.h"
#include "drivers/blkdev.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
struct ram_disk
{
    const u8 *data_;
    u64 sects_;
};
static int ram_read(void *ctx, u64 lba, u32 cnt, u8 *buf, bool is_contig)
{
    (void)is_contig;
    struct ram_disk *rd = (struct ram_disk *)ctx;
    if (!rd || !buf || lba + (u64)cnt < lba || lba + (u64)cnt > rd->sects_)
        return -err_inval;
    memcpy(buf, rd->data_ + (usize)(lba * 512ULL), (usize)cnt * 512U);
    return 0;
}
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    fz_tick("fuzz_gpt", size);
    if (size < 512 || size > (512 * 1024))
        return 0;
    static bool is_init = false;
    if (!is_init)
    {
        blk__init();
        is_init = true;
    }
    struct ram_disk rd;
    rd.data_ = data;
    rd.sects_ = (u64)(size / 512U);
    int raw = blk__register(4, "fuzz0", "fuzz", rd.sects_, 512, ram_read, 0, 0, &rd);
    if (raw >= 0)
    {
        u8 sec[512];
        for (int i = 0; i < BLKDEV_MAX; i++)
        {
            const struct blk_dev *bd = blk__fetch_dev(i);
            if (bd && bd->is_part_ && bd->parent_drive_ == raw)
                (void)blk__read_sects(i, 0, 1, sec, false);
        }
        blk__unregister(raw);
    }
    return 0;
}

// end