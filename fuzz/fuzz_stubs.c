// fuzz_stubs.c
// last updated: 16/12/2026
#include "types.h"
#include "core/task.h"
#include "drivers/bcache.h"
#include "drivers/netdev.h"
#include "mm/pmm.h"
#include "posix/errno.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct task *fz_cur_task__ = NULL;
volatile u64 timer_ticks__ = 1000ULL;
static u64 stub_rng_state__ = 0x54524945535441ULL;
static const struct net_dev stub_netdev__ = {
    .is_used_ = true,
    .name_ = "fuzz0",
    .desc_ = "fuzz netdev",
    .mac_ = {0x52, 0x54, 0x00, 0x12, 0x34, 0x56}};
struct task **smp__fetch_cur_task_ptr(void)
{
    return &fz_cur_task__;
}
void panic(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "fuzz_panic: ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    abort();
}
void *malloc_kern(usize size)
{
    return malloc(size ? size : 1U);
}
void mfree_kern(void *ptr)
{
    free(ptr);
}
void csprng__fetch_bytes(void *out_buf, usize len)
{
    u8 *p = (u8 *)out_buf;
    for (usize i = 0; i < len; i++)
    {
        stub_rng_state__ = stub_rng_state__ * 6364136223846793005ULL + 1442695040888963407ULL;
        p[i] = (u8)(stub_rng_state__ >> 32);
    }
}
void csprng__add_entropy_u64(u64 val)
{
    stub_rng_state__ ^= val;
}
const struct net_dev *netdev__fetch_active(void)
{
    return &stub_netdev__;
}
int netdev__fetch_mac(u8 *out_mac)
{
    static const u8 mac[6] = {0x52, 0x54, 0x00, 0x12, 0x34, 0x56};
    memcpy(out_mac, mac, 6);
    return 0;
}
int netdev__send_pkt(const void *frame, u16 len)
{
    (void)frame;
    (void)len;
    return 0;
}
int netdev__poll_pkt(void *out_buf, usize out_cap)
{
    (void)out_buf;
    (void)out_cap;
    return 0;
}
void pit__sleep_ms(u32 ms)
{
    (void)ms;
}
u64 pit__calib_wait_ms(u32 ms)
{
    (void)ms;
    return 0ULL;
}
void tsc__delay_ms(u64 ms)
{
    (void)ms;
}
void tsc__delay_us(u64 us)
{
    (void)us;
}
u64 tsc__fetch_us(void)
{
    return 0ULL;
}
void task__yield(void)
{
}
void task__block(void)
{
}
void task__unblock_all(void)
{
}
void *pmm__malloc_page(void)
{
    void *p = NULL;
    if (posix_memalign(&p, 4096, 4096) != 0)
        return NULL;
    memset(p, 0, 4096);
    return p;
}
void *pmm__malloc_page_raw(void)
{
    return pmm__malloc_page();
}
u32 pmm__dec_ref(u64 phys_addr)
{
    (void)phys_addr;
    return 0U;
}
u32 pmm__fetch_ref(u64 phys_addr)
{
    (void)phys_addr;
    return 1U;
}
static u8 *fz_disk__ = NULL;
static usize fz_disk_sz__ = 0;
void fuzz__set_disk(u8 *buf, usize sz)
{
    fz_disk__ = buf;
    fz_disk_sz__ = sz;
}
int bcache__read_sects(int drive, u64 lba, u8 cnt, u8 *buf)
{
    (void)drive;
    if (!fz_disk__ || !buf)
        return -err_io;
    if (cnt == 0)
        return 0;
    if (lba > (0xFFFFFFFFFFFFFFFFULL / 512ULL))
        return -err_io;
    u64 off = lba * 512ULL;
    u64 len = (u64)cnt * 512ULL;
    if (off + len < off || off + len > (u64)fz_disk_sz__)
        return -err_io;
    memcpy(buf, fz_disk__ + off, (usize)len);
    return 0;
}
int bcache__write_sects(int drive, u64 lba, u8 cnt, const u8 *buf)
{
    (void)drive;
    if (!fz_disk__ || !buf)
        return -err_io;
    if (cnt == 0)
        return 0;
    if (lba > (0xFFFFFFFFFFFFFFFFULL / 512ULL))
        return -err_io;
    u64 off = lba * 512ULL;
    u64 len = (u64)cnt * 512ULL;
    if (off + len < off || off + len > (u64)fz_disk_sz__)
        return -err_io;
    memcpy(fz_disk__ + off, buf, (usize)len);
    return 0;
}
int bcache__read_bytes(int drive, u64 lba, u32 byte_off, u32 len, u8 *buf)
{
    (void)drive;
    if (!fz_disk__ || !buf)
        return -err_io;
    if (lba > (0xFFFFFFFFFFFFFFFFULL / 512ULL))
        return -err_io;
    u64 off = lba * 512ULL + (u64)byte_off;
    if (off < lba * 512ULL || off + (u64)len < off || off + (u64)len > (u64)fz_disk_sz__)
        return -err_io;
    memcpy(buf, fz_disk__ + off, (usize)len);
    return 0;
}
int bcache__write_bytes(int drive, u64 lba, u32 byte_off, u32 len, const u8 *buf)
{
    (void)drive;
    if (!fz_disk__ || !buf)
        return -err_io;
    if (lba > (0xFFFFFFFFFFFFFFFFULL / 512ULL))
        return -err_io;
    u64 off = lba * 512ULL + (u64)byte_off;
    if (off < lba * 512ULL || off + (u64)len < off || off + (u64)len > (u64)fz_disk_sz__)
        return -err_io;
    memcpy(fz_disk__ + off, buf, (usize)len);
    return 0;
}
void bcache__flush_drive(int drive)
{
    (void)drive;
}
u32 vfs__fetch_unix_time(void)
{
    return 1700000000U;
}
bool is_vfs_blk_mounted(int drive)
{
    (void)drive;
    return false;
}
int ata__read_sects(int d, u32 l, u8 c, u8 *b)
{
    (void)d;
    (void)l;
    (void)c;
    (void)b;
    return -err_io;
}
int ata__read_sects_contig(int d, u32 l, u8 c, u8 *b)
{
    (void)d;
    (void)l;
    (void)c;
    (void)b;
    return -err_io;
}
int ata__write_sects(int d, u32 l, u8 c, const u8 *b)
{
    (void)d;
    (void)l;
    (void)c;
    (void)b;
    return -err_io;
}
void ata__flush_cache(int d)
{
    (void)d;
}

// end