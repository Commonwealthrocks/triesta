// blkdev.h
// last updated: 20/11/2026
#pragma once
#include "types.h"
#define BLKDEV_MAX 32
typedef int (*blk_rw_fn)(void *ctx, u64 lba, u32 cnt, u8 *buf, bool is_contig);
typedef int (*blk_wr_fn)(void *ctx, u64 lba, u32 cnt, const u8 *buf);
typedef void (*blk_flush_fn)(void *ctx);
struct blk_dev
{
    bool is_used_;
    bool is_part_;
    char name_[16];
    char ctrl_[16];
    u64 total_sects_;
    u32 sect_sz_;
    blk_rw_fn read_fn_;
    blk_wr_fn write_fn_;
    blk_flush_fn flush_fn_;
    void *ctx_;
};
void blk__init(void);
int blk__register(int slot, const char *name, const char *ctrl, u64 total_sects, u32 sect_sz, blk_rw_fn read_fn, blk_wr_fn write_fn, blk_flush_fn flush_fn, void *ctx);
const struct blk_dev *blk__fetch_dev(int drive);
int blk__read_sects(int drive, u64 lba, u8 cnt, u8 *buf, bool is_contig);
int blk__write_sects(int drive, u64 lba, u8 cnt, const u8 *buf);
int blk__rescan(int raw_drive);
void blk__flush(int drive);

// end