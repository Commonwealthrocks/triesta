// random.c
// last updated: 18/11/2026
#include "random.h"
#include "arch/acpi.h"
#include "arch/smp.h"
#include "core/io.h"
#include "core/lock.h"
#include "core/serial.h"
#include "dlib/string.h"
#define CHACHA20_KEY_SIZE 32
#define CHACHA20_BLOCK_SIZE 64
#define ENTROPY_POOL_SIZE 128
#define ENTROPY_RING_SIZE 64
#define RESEED_INTERVAL 65536ULL
extern volatile u64 timer_ticks__;
static smp_spinlock_t csprng_lock__ = SMP_SPINLOCK_INIT;
static volatile u64 entropy_ring__[ENTROPY_RING_SIZE];
static u32 entropy_ring_idx__ = 0;
static struct
{
    u32 state_[16];
    u8 keystream_[CHACHA20_BLOCK_SIZE];
    u32 keystream_pos_;
    u64 bytes_generated_;
    u64 last_reseed_tick_;
    u64 call_counter_;
    u64 last_vmgen_[2];
    bool is_init_;
    u8 pool_[ENTROPY_POOL_SIZE];
    u32 pool_pos_;
} csprng__;
struct sha256_ctx
{
    u32 state_[8];
    u64 bitlen_;
    u8 buf_[64];
    u32 buf_len_;
};
static const u32 sha256_k__[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U};
static void memzero_sec(void *ptr, u32 len)
{
    volatile u8 *v = (volatile u8 *)ptr;
    while (len--)
        *v++ = 0;
    __asm__ __volatile__("" : : "r"(ptr) : "memory");
}
static inline u32 fetch_u32_le(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static inline u32 fetch_u32_be(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
}
static inline u32 rotr32(u32 v, int n)
{
    return (v >> n) | (v << (32 - n));
}
static inline u32 rotl32(u32 v, int n)
{
    return (v << n) | (v >> (32 - n));
}
static void sha256__transform(struct sha256_ctx *ctx, const u8 block[64])
{
    u32 w[64];
    for (int i = 0; i < 16; i++)
        w[i] = fetch_u32_be(block + i * 4);
    for (int i = 16; i < 64; i++)
    {
        u32 s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        u32 s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    u32 a = ctx->state_[0], b = ctx->state_[1], c = ctx->state_[2], d = ctx->state_[3];
    u32 e = ctx->state_[4], f = ctx->state_[5], g = ctx->state_[6], h = ctx->state_[7];
    for (int i = 0; i < 64; i++)
    {
        u32 big_s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        u32 ch = (e & f) ^ ((~e) & g);
        u32 temp1 = h + big_s1 + ch + sha256_k__[i] + w[i];
        u32 big_s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        u32 maj = (a & b) ^ (a & c) ^ (b & c);
        u32 temp2 = big_s0 + maj;
        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }
    ctx->state_[0] += a;
    ctx->state_[1] += b;
    ctx->state_[2] += c;
    ctx->state_[3] += d;
    ctx->state_[4] += e;
    ctx->state_[5] += f;
    ctx->state_[6] += g;
    ctx->state_[7] += h;
    memzero_sec(w, sizeof(w));
}
static void sha256__init(struct sha256_ctx *ctx)
{
    ctx->state_[0] = 0x6a09e667U;
    ctx->state_[1] = 0xbb67ae85U;
    ctx->state_[2] = 0x3c6ef372U;
    ctx->state_[3] = 0xa54ff53aU;
    ctx->state_[4] = 0x510e527fU;
    ctx->state_[5] = 0x9b05688cU;
    ctx->state_[6] = 0x1f83d9abU;
    ctx->state_[7] = 0x5be0cd19U;
    ctx->bitlen_ = 0;
    ctx->buf_len_ = 0;
}
static void sha256__update(struct sha256_ctx *ctx, const void *data, u32 len)
{
    const u8 *p = (const u8 *)data;
    ctx->bitlen_ += (u64)len * 8ULL;
    while (len > 0)
    {
        u32 take = 64U - ctx->buf_len_;
        if (len < take)
            take = len;
        for (u32 i = 0; i < take; i++)
            ctx->buf_[ctx->buf_len_ + i] = p[i];
        ctx->buf_len_ += take;
        p += take;
        len -= take;
        if (ctx->buf_len_ == 64U)
        {
            sha256__transform(ctx, ctx->buf_);
            ctx->buf_len_ = 0;
        }
    }
}
static void sha256__final(struct sha256_ctx *ctx, u8 out_digest[32])
{
    ctx->buf_[ctx->buf_len_++] = 0x80;
    if (ctx->buf_len_ > 56U)
    {
        while (ctx->buf_len_ < 64U)
            ctx->buf_[ctx->buf_len_++] = 0;
        sha256__transform(ctx, ctx->buf_);
        ctx->buf_len_ = 0;
    }
    while (ctx->buf_len_ < 56U)
        ctx->buf_[ctx->buf_len_++] = 0;
    u64 bl = ctx->bitlen_;
    for (int i = 0; i < 8; i++)
        ctx->buf_[56 + i] = (u8)(bl >> ((7 - i) * 8));
    sha256__transform(ctx, ctx->buf_);
    for (int i = 0; i < 8; i++)
    {
        out_digest[i * 4 + 0] = (u8)(ctx->state_[i] >> 24);
        out_digest[i * 4 + 1] = (u8)(ctx->state_[i] >> 16);
        out_digest[i * 4 + 2] = (u8)(ctx->state_[i] >> 8);
        out_digest[i * 4 + 3] = (u8)(ctx->state_[i]);
    }
    memzero_sec(ctx, sizeof(*ctx));
}
static u8 fetch_cmos_reg(u8 reg)
{
    for (int spin = 0; spin < 10000; spin++)
    {
        outb(0x70, 0x0A);
        if ((inb(0x71) & 0x80U) == 0)
            break;
    }
    outb(0x70, (u8)(reg & 0x7FU));
    return inb(0x71);
}
static inline u64 fetch_rdtsc(void)
{
    u32 lo, hi;
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return ((u64)hi << 32) | lo;
}
static inline u16 fetch_pit_ch0(void)
{
    outb(0x43, 0x00);
    u16 lo = inb(0x40);
    u16 hi = inb(0x40);
    return (u16)(lo | (hi << 8));
}
static bool is_rdrand64(u64 *out_val)
{
    u32 ecx;
    __asm__ __volatile__("movl $1, %%eax\n\tcpuid" : "=c"(ecx) : : "eax", "ebx", "edx");
    if (!(ecx & (1U << 30)))
        return false;
    for (int i = 0; i < 10; i++)
    {
        u8 ok;
        u64 val;
        __asm__ __volatile__(".byte 0x48, 0x0f, 0xc7, 0xf0\n\tsetc %1" : "=a"(val), "=r"(ok));
        if (ok)
        {
            *out_val = val;
            return true;
        }
    }
    return false;
}
static bool is_rdseed64(u64 *out_val)
{
    u32 max_leaf = 0, ebx = 0, ecx = 0, edx = 0;
    __asm__ __volatile__("cpuid" : "=a"(max_leaf), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0));
    if (max_leaf < 7)
        return false;
    u32 eax7 = 7;
    __asm__ __volatile__("cpuid" : "=a"(eax7), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(7), "c"(0));
    if (!(ebx & (1U << 18)))
        return false;
    for (int i = 0; i < 16; i++)
    {
        u8 ok;
        u64 val;
        __asm__ __volatile__(".byte 0x48, 0x0f, 0xc7, 0xf8\n\tsetc %1" : "=a"(val), "=r"(ok));
        if (ok)
        {
            *out_val = val;
            return true;
        }
    }
    return false;
}
static bool is_vmgenid(u64 out_id[2])
{
    u64 phys = acpi__fetch_vmgenid_phys();
    if (!phys)
    {
        out_id[0] = 0;
        out_id[1] = 0;
        return false;
    }
    volatile const u64 *vg = (volatile const u64 *)phys;
    out_id[0] = vg[0];
    out_id[1] = vg[1];
    return true;
}
#define CHACHA_QR(a, b, c, d) \
    do                        \
    {                         \
        a += b;               \
        d ^= a;               \
        d = rotl32(d, 16);    \
        c += d;               \
        b ^= c;               \
        b = rotl32(b, 12);    \
        a += b;               \
        d ^= a;               \
        d = rotl32(d, 8);     \
        c += d;               \
        b ^= c;               \
        b = rotl32(b, 7);     \
    } while (0)
static void chacha20_block(const u32 in[16], u8 out_block[64])
{
    u32 x[16];
    for (int i = 0; i < 16; i++)
        x[i] = in[i];
    for (int i = 0; i < 10; i++)
    {
        CHACHA_QR(x[0], x[4], x[8], x[12]);
        CHACHA_QR(x[1], x[5], x[9], x[13]);
        CHACHA_QR(x[2], x[6], x[10], x[14]);
        CHACHA_QR(x[3], x[7], x[11], x[15]);
        CHACHA_QR(x[0], x[5], x[10], x[15]);
        CHACHA_QR(x[1], x[6], x[11], x[12]);
        CHACHA_QR(x[2], x[7], x[8], x[13]);
        CHACHA_QR(x[3], x[4], x[9], x[14]);
    }
    for (int i = 0; i < 16; i++)
    {
        u32 val = x[i] + in[i];
        out_block[i * 4 + 0] = (u8)(val);
        out_block[i * 4 + 1] = (u8)(val >> 8);
        out_block[i * 4 + 2] = (u8)(val >> 16);
        out_block[i * 4 + 3] = (u8)(val >> 24);
    }
    memzero_sec(x, sizeof(x));
}
static void fetch_rtc_bytes(u8 out_rtc[6])
{
    out_rtc[0] = fetch_cmos_reg(0x00);
    out_rtc[1] = fetch_cmos_reg(0x02);
    out_rtc[2] = fetch_cmos_reg(0x04);
    out_rtc[3] = fetch_cmos_reg(0x07);
    out_rtc[4] = fetch_cmos_reg(0x08);
    out_rtc[5] = fetch_cmos_reg(0x09);
}
// locked ->
static void reseed_csprng__(bool is_full_collect)
{
    extern volatile u64 timer_ticks__;
    struct sha256_ctx h;
    u8 new_key[32];
    u8 old_key[32];
    for (int i = 0; i < 8; i++)
    {
        u32 w = csprng__.state_[4 + i];
        old_key[i * 4 + 0] = (u8)(w);
        old_key[i * 4 + 1] = (u8)(w >> 8);
        old_key[i * 4 + 2] = (u8)(w >> 16);
        old_key[i * 4 + 3] = (u8)(w >> 24);
    }
    sha256__init(&h);
    const char tag[] = "TRIESTA-CSPRNG-V2";
    sha256__update(&h, tag, sizeof(tag) - 1U);
    sha256__update(&h, old_key, sizeof(old_key));
    csprng__.call_counter_++;
    sha256__update(&h, &csprng__.call_counter_, sizeof(csprng__.call_counter_));
    u64 vmgen[2];
    if (is_vmgenid(vmgen))
    {
        if (vmgen[0] != csprng__.last_vmgen_[0] || vmgen[1] != csprng__.last_vmgen_[1])
        {
            csprng__.last_vmgen_[0] = vmgen[0];
            csprng__.last_vmgen_[1] = vmgen[1];
            is_full_collect = true;
        }
        sha256__update(&h, vmgen, sizeof(vmgen));
    }
    int rounds = is_full_collect ? 16 : 2;
    for (int i = 0; i < rounds; i++)
    {
        u64 tsc = fetch_rdtsc();
        u16 pit = fetch_pit_ch0();
        u64 hw_seed = 0, hw_rand = 0;
        bool has_seed = is_rdseed64(&hw_seed);
        bool has_rand = is_rdrand64(&hw_rand);
        sha256__update(&h, &tsc, sizeof(tsc));
        sha256__update(&h, &pit, sizeof(pit));
        if (has_seed)
            sha256__update(&h, &hw_seed, sizeof(hw_seed));
        if (has_rand)
            sha256__update(&h, &hw_rand, sizeof(hw_rand));
        memzero_sec(&hw_seed, sizeof(hw_seed));
        memzero_sec(&hw_rand, sizeof(hw_rand));
    }
    u64 sp = 0;
    __asm__ __volatile__("mov %%rsp, %0" : "=r"(sp));
    u64 ticks_snap = timer_ticks__;
    int cpu = smp__fetch_cpu_id();
    sha256__update(&h, &sp, sizeof(sp));
    sha256__update(&h, &ticks_snap, sizeof(ticks_snap));
    sha256__update(&h, &cpu, sizeof(cpu));
    if (is_full_collect)
    {
        u8 rtc[6];
        fetch_rtc_bytes(rtc);
        sha256__update(&h, rtc, sizeof(rtc));
        memzero_sec(rtc, sizeof(rtc));
    }
    u64 ring_snap[ENTROPY_RING_SIZE];
    for (int i = 0; i < ENTROPY_RING_SIZE; i++)
        ring_snap[i] = entropy_ring__[i];
    sha256__update(&h, ring_snap, sizeof(ring_snap));
    sha256__update(&h, csprng__.pool_, ENTROPY_POOL_SIZE);
    sha256__final(&h, new_key);
    // i've written ChaCha's rotations so many times by now i
    // am still unsure why it took me this long to nail it down
    // with the CSPRNG API
    csprng__.state_[0] = 0x61707865U;
    csprng__.state_[1] = 0x3320646EU;
    csprng__.state_[2] = 0x79622D32U;
    csprng__.state_[3] = 0x6B206574U;
    for (int i = 0; i < 8; i++)
        csprng__.state_[4 + i] = fetch_u32_le(&new_key[i * 4]);
    csprng__.state_[12] = 0;
    if (++csprng__.state_[13] == 0)
    {
        if (++csprng__.state_[14] == 0)
            csprng__.state_[15]++;
    }
    csprng__.keystream_pos_ = CHACHA20_BLOCK_SIZE;
    csprng__.last_reseed_tick_ = timer_ticks__;
    csprng__.is_init_ = true;
    memzero_sec(ring_snap, sizeof(ring_snap));
    memzero_sec(old_key, sizeof(old_key));
    memzero_sec(new_key, sizeof(new_key));
}
// locked ->
static void init_csprng__(void)
{
    memset(&csprng__, 0, sizeof(csprng__));
    extern int e1000__fetch_mac(u8 * mac_out);
    u8 mac[6] = {0};
    if (e1000__fetch_mac(mac))
    {
        for (int i = 0; i < 6; i++)
            csprng__.pool_[i] = mac[i];
    }
    for (int i = 0; i < ENTROPY_POOL_SIZE; i += 8)
    {
        u64 tsc = fetch_rdtsc();
        u16 pit = fetch_pit_ch0();
        u64 hw = 0;
        bool has_hw = is_rdseed64(&hw) || is_rdrand64(&hw);
        u64 v = tsc ^ ((u64)pit << 16) ^ ((u64)i * 0x9E3779B97F4A7C15ULL);
        if (has_hw)
            v ^= hw;
        for (int b = 0; b < 8; b++)
            csprng__.pool_[i + b] ^= (u8)(v >> (b * 8));
        memzero_sec(&hw, sizeof(hw));
    }
    reseed_csprng__(true);
}
void csprng__init(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&csprng_lock__, &flags);
    init_csprng__();
    spin_unlock_irqrestore(&csprng_lock__, flags);
    serial__puts("kernel: cryptographic PRNG initialized\n");
}
void csprng__add_entropy_u64(u64 sample)
{
    u32 idx = __atomic_fetch_add(&entropy_ring_idx__, 1U, __ATOMIC_RELAXED) % ENTROPY_RING_SIZE;
    u64 mix = sample ^ fetch_rdtsc();
    __atomic_fetch_xor(&entropy_ring__[idx], mix, __ATOMIC_RELAXED);
}
void csprng__add_entropy(const void *data, u32 len)
{
    if (!data || len == 0)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&csprng_lock__, &flags);
    const u8 *p = (const u8 *)data;
    u64 tsc = fetch_rdtsc();
    for (u32 i = 0; i < len; i++)
    {
        csprng__.pool_[csprng__.pool_pos_] ^= p[i] ^ (u8)(tsc >> ((i % 8) * 8));
        csprng__.pool_pos_ = (csprng__.pool_pos_ + 1U) % ENTROPY_POOL_SIZE;
    }
    spin_unlock_irqrestore(&csprng_lock__, flags);
}
void csprng__fetch_bytes(void *buf, u64 len)
{
    if (!buf || len == 0)
        return;
    u8 *out = (u8 *)buf;
    irq_flags_t flags;
    spin_lock_irqsave(&csprng_lock__, &flags);
    if (!csprng__.is_init_)
        init_csprng__();
    else if ((timer_ticks__ - csprng__.last_reseed_tick_) >= 250ULL)
        reseed_csprng__(false);
    u64 produced = 0;
    while (produced < len)
    {
        if (csprng__.keystream_pos_ >= CHACHA20_BLOCK_SIZE)
        {
            chacha20_block(csprng__.state_, csprng__.keystream_);
            csprng__.state_[12]++;
            if (csprng__.state_[12] == 0 && ++csprng__.state_[13] == 0)
                csprng__.state_[14]++;
            csprng__.keystream_pos_ = 0;
        }
        u32 avail = CHACHA20_BLOCK_SIZE - csprng__.keystream_pos_;
        u64 needed = len - produced;
        u32 take = (needed < avail) ? (u32)needed : avail;
        for (u32 i = 0; i < take; i++)
            out[produced + i] = csprng__.keystream_[csprng__.keystream_pos_ + i];
        produced += take;
        csprng__.keystream_pos_ += take;
        csprng__.bytes_generated_ += take;
        if (csprng__.bytes_generated_ >= RESEED_INTERVAL)
        {
            csprng__.bytes_generated_ = 0;
            reseed_csprng__(true);
        }
    }
    u8 new_key[CHACHA20_KEY_SIZE];
    for (int i = 0; i < CHACHA20_KEY_SIZE; i++)
    {
        if (csprng__.keystream_pos_ >= CHACHA20_BLOCK_SIZE)
        {
            chacha20_block(csprng__.state_, csprng__.keystream_);
            csprng__.state_[12]++;
            if (csprng__.state_[12] == 0 && ++csprng__.state_[13] == 0)
                csprng__.state_[14]++;
            csprng__.keystream_pos_ = 0;
        }
        new_key[i] = csprng__.keystream_[csprng__.keystream_pos_++];
    }
    for (int i = 0; i < 8; i++)
        csprng__.state_[4 + i] = fetch_u32_le(&new_key[i * 4]);
    memzero_sec(new_key, sizeof(new_key));
    memzero_sec(csprng__.keystream_, sizeof(csprng__.keystream_));
    csprng__.keystream_pos_ = CHACHA20_BLOCK_SIZE;
    spin_unlock_irqrestore(&csprng_lock__, flags);
}

// end