// fuzz_stubs.c
// last updated: 28/11/2026
#include "types.h"
#include "core/task.h"
#include "drivers/netdev.h"
#include "mm/pmm.h"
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
int netdev__poll_pkt(void *out_buf)
{
    (void)out_buf;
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

// end