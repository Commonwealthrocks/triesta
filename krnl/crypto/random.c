// random.c
// last updated: 02/12/2026
#include "random.h"
#include "arch/acpi.h"
#include "arch/cpu.h"
#include "arch/smp.h"
#include "core/io.h"
#include "core/lock.h"
#include "core/serial.h"
#include "dlib/string.h"
#define CHACHA20_KEY_SIZE 32
#define CHACHA20_BLOCK_SIZE 64
#define ENTROPY_RING_SIZE 64
#define RESEED_INTERVAL 65536ULL
#define HW_RCT_LIMIT 4U
extern volatile u64 timer_ticks__;
extern bool virtio_rng__is_ready(void);
extern int virtio_rng__fetch_bytes(u8 *out_buf, u32 len);
static smp_spinlock_t csprng_lock__ = SMP_SPINLOCK_INIT;
static volatile u64 entropy_ring__[ENTROPY_RING_SIZE];
static u32 entropy_ring_idx__ = 0;
static volatile u32 entropy_ring_events__ = 0;
static struct
{
    u32 state_[16];
    u8 keystream_[CHACHA20_BLOCK_SIZE];
    u32 keystream_pos_;
    u64 bytes_generated_;
    u64 last_reseed_tick_;
    u64 call_counter_;
    u64 last_vmgen_[2];
    u8 boot_rtc_[6];
    u64 hw_last_rdrand_;
    u64 hw_last_rdseed_;
    u32 hw_rdrand_rep_;
    u32 hw_rdseed_rep_;
    bool hw_rdrand_dead_;
    bool hw_rdseed_dead_;
    u32 entropy_bits_;
    u32 pool_bytes_added_;
    bool is_init_;
    struct blake2s_ctx pool_;
} csprng__;
static const u32 sha256_k__[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U};
static const u32 blake2s_iv__[8] = {
    0x6A09E667U, 0xBB67AE85U, 0x3C6EF372U, 0xA54FF53AU,
    0x510E527FU, 0x9B05688CU, 0x1F83D9ABU, 0x5BE0CD19U};
static const u8 blake2s_sigma__[10][16] = {
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
    {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
    {11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4},
    {7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
    {9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13},
    {2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
    {12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11},
    {13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
    {6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5},
    {10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0}};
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
void sha256__init(struct sha256_ctx *ctx)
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
void sha256__update(struct sha256_ctx *ctx, const void *data, u32 len)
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
void sha256__final(struct sha256_ctx *ctx, u8 out_digest[32])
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
#define BLAKE2S_G(r, i, a, b, c, d)                     \
    do                                                  \
    {                                                   \
        a = a + b + m[blake2s_sigma__[r][2 * (i)]];     \
        d = rotr32(d ^ a, 16);                          \
        c = c + d;                                      \
        b = rotr32(b ^ c, 12);                          \
        a = a + b + m[blake2s_sigma__[r][2 * (i) + 1]]; \
        d = rotr32(d ^ a, 8);                           \
        c = c + d;                                      \
        b = rotr32(b ^ c, 7);                           \
    } while (0)
static void blake2s__compress(struct blake2s_ctx *ctx, const u8 block[64], u32 inc, bool is_last)
{
    u32 m[16];
    u32 v[16];
    ctx->t_[0] += inc;
    if (ctx->t_[0] < inc)
        ctx->t_[1]++;
    for (int i = 0; i < 16; i++)
        m[i] = fetch_u32_le(block + i * 4);
    for (int i = 0; i < 8; i++)
    {
        v[i] = ctx->h_[i];
        v[i + 8] = blake2s_iv__[i];
    }
    v[12] ^= ctx->t_[0];
    v[13] ^= ctx->t_[1];
    if (is_last)
        v[14] = ~v[14];
    for (int r = 0; r < 10; r++)
    {
        BLAKE2S_G(r, 0, v[0], v[4], v[8], v[12]);
        BLAKE2S_G(r, 1, v[1], v[5], v[9], v[13]);
        BLAKE2S_G(r, 2, v[2], v[6], v[10], v[14]);
        BLAKE2S_G(r, 3, v[3], v[7], v[11], v[15]);
        BLAKE2S_G(r, 4, v[0], v[5], v[10], v[15]);
        BLAKE2S_G(r, 5, v[1], v[6], v[11], v[12]);
        BLAKE2S_G(r, 6, v[2], v[7], v[8], v[13]);
        BLAKE2S_G(r, 7, v[3], v[4], v[9], v[14]);
    }
    for (int i = 0; i < 8; i++)
        ctx->h_[i] ^= v[i] ^ v[i + 8];
    memzero_sec(m, sizeof(m));
    memzero_sec(v, sizeof(v));
}
void blake2s256__init(struct blake2s_ctx *ctx)
{
    for (int i = 0; i < 8; i++)
        ctx->h_[i] = blake2s_iv__[i];
    ctx->h_[0] ^= 0x01010020U;
    ctx->t_[0] = 0;
    ctx->t_[1] = 0;
    ctx->buf_len_ = 0;
    memset(ctx->buf_, 0, sizeof(ctx->buf_));
}
void blake2s256__update(struct blake2s_ctx *ctx, const void *data, u32 len)
{
    const u8 *p = (const u8 *)data;
    while (len > 0)
    {
        if (ctx->buf_len_ == 64U)
        {
            blake2s__compress(ctx, ctx->buf_, 64U, false);
            ctx->buf_len_ = 0;
        }
        u32 take = 64U - ctx->buf_len_;
        if (len < take)
            take = len;
        for (u32 i = 0; i < take; i++)
            ctx->buf_[ctx->buf_len_ + i] = p[i];
        ctx->buf_len_ += take;
        p += take;
        len -= take;
    }
}
void blake2s256__final(struct blake2s_ctx *ctx, u8 out_digest[32])
{
    for (u32 i = ctx->buf_len_; i < 64U; i++)
        ctx->buf_[i] = 0;
    blake2s__compress(ctx, ctx->buf_, ctx->buf_len_, true);
    for (int i = 0; i < 8; i++)
    {
        out_digest[i * 4 + 0] = (u8)(ctx->h_[i]);
        out_digest[i * 4 + 1] = (u8)(ctx->h_[i] >> 8);
        out_digest[i * 4 + 2] = (u8)(ctx->h_[i] >> 16);
        out_digest[i * 4 + 3] = (u8)(ctx->h_[i] >> 24);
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
static bool hw_rct_check__(u64 val, u64 *last, u32 *rep, bool *dead)
{
    if (val == 0ULL || val == ~0ULL || val == *last)
    {
        (*rep)++;
        if (*rep >= HW_RCT_LIMIT)
            *dead = true;
        return false;
    }
    *last = val;
    *rep = 0;
    return true;
}
static bool is_rdrand64(u64 *out_val)
{
    if (csprng__.hw_rdrand_dead_ || !has_cpu_rdrand())
        return false;
    for (int i = 0; i < 10; i++)
    {
        u8 ok;
        u64 val;
        __asm__ __volatile__(".byte 0x48, 0x0f, 0xc7, 0xf0\n\tsetc %1" : "=a"(val), "=r"(ok));
        if (ok)
        {
            if (!hw_rct_check__(val, &csprng__.hw_last_rdrand_, &csprng__.hw_rdrand_rep_, &csprng__.hw_rdrand_dead_))
                return false;
            *out_val = val;
            return true;
        }
    }
    return false;
}
static bool is_rdseed64(u64 *out_val)
{
    if (csprng__.hw_rdseed_dead_ || !has_cpu_rdseed())
        return false;
    for (int i = 0; i < 16; i++)
    {
        u8 ok;
        u64 val;
        __asm__ __volatile__(".byte 0x48, 0x0f, 0xc7, 0xf8\n\tsetc %1" : "=a"(val), "=r"(ok));
        if (ok)
        {
            if (!hw_rct_check__(val, &csprng__.hw_last_rdseed_, &csprng__.hw_rdseed_rep_, &csprng__.hw_rdseed_dead_))
                return false;
            *out_val = val;
            return true;
        }
    }
    return false;
}
static bool is_vmgenid(u64 out_id[2])
{
    u64 phys = acpi__fetch_vmgenid_phys();
    if (!phys || phys >= 0x100000000ULL)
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
static void collect_jitter__(struct blake2s_ctx *pool, int samples)
{
    u8 scratch[64];
    for (int i = 0; i < 64; i++)
        scratch[i] = (u8)(i * 37U + 13U);
    u64 prev = fetch_rdtsc();
    for (int s = 0; s < samples; s++)
    {
        u64 acc = prev;
        for (int k = 0; k < 16; k++)
        {
            u32 idx = (u32)(acc & 63U);
            scratch[idx] = (u8)(scratch[idx] + scratch[(idx + 17U) & 63U] + (u8)s);
            acc = (acc * 6364136223846793005ULL + 1442695040888963407ULL) ^ scratch[idx];
        }
        u64 now = fetch_rdtsc();
        u64 delta = now - prev;
        prev = now;
        u64 pair[2] = {delta, acc};
        blake2s256__update(pool, pair, sizeof(pair));
    }
    memzero_sec(scratch, sizeof(scratch));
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
static void credit_entropy__(u32 bits)
{
    if (csprng__.entropy_bits_ + bits > 256U)
        csprng__.entropy_bits_ = 256U;
    else
        csprng__.entropy_bits_ += bits;
}
// locked ->
static void reseed_csprng__(bool is_full_collect)
{
    u8 old_key[32];
    for (int i = 0; i < 8; i++)
    {
        u32 w = csprng__.state_[4 + i];
        old_key[i * 4 + 0] = (u8)(w);
        old_key[i * 4 + 1] = (u8)(w >> 8);
        old_key[i * 4 + 2] = (u8)(w >> 16);
        old_key[i * 4 + 3] = (u8)(w >> 24);
    }
    u64 vmgen[2];
    if (is_vmgenid(vmgen))
    {
        if (vmgen[0] != csprng__.last_vmgen_[0] || vmgen[1] != csprng__.last_vmgen_[1])
        {
            csprng__.last_vmgen_[0] = vmgen[0];
            csprng__.last_vmgen_[1] = vmgen[1];
            is_full_collect = true;
        }
        blake2s256__update(&csprng__.pool_, vmgen, sizeof(vmgen));
    }
    int rounds = is_full_collect ? 8 : 2;
    bool got_hw_rng = false;
    for (int i = 0; i < rounds; i++)
    {
        u64 tsc = fetch_rdtsc();
        u16 pit = fetch_pit_ch0();
        u64 hw_seed = 0, hw_rand = 0;
        bool has_seed = is_rdseed64(&hw_seed);
        bool has_rand = is_rdrand64(&hw_rand);
        blake2s256__update(&csprng__.pool_, &tsc, sizeof(tsc));
        blake2s256__update(&csprng__.pool_, &pit, sizeof(pit));
        if (has_seed)
        {
            blake2s256__update(&csprng__.pool_, &hw_seed, sizeof(hw_seed));
            credit_entropy__(64U);
            got_hw_rng = true;
        }
        if (has_rand)
        {
            blake2s256__update(&csprng__.pool_, &hw_rand, sizeof(hw_rand));
            credit_entropy__(32U);
            got_hw_rng = true;
        }
        memzero_sec(&hw_seed, sizeof(hw_seed));
        memzero_sec(&hw_rand, sizeof(hw_rand));
    }
    if (!got_hw_rng || is_full_collect)
    {
        collect_jitter__(&csprng__.pool_, got_hw_rng ? 8 : 48);
        if (!got_hw_rng)
            credit_entropy__(32U);
    }
    u64 sp = 0;
    __asm__ __volatile__("mov %%rsp, %0" : "=r"(sp));
    u64 ticks_snap = timer_ticks__;
    int cpu = smp__fetch_cpu_id();
    blake2s256__update(&csprng__.pool_, &sp, sizeof(sp));
    blake2s256__update(&csprng__.pool_, &ticks_snap, sizeof(ticks_snap));
    blake2s256__update(&csprng__.pool_, &cpu, sizeof(cpu));
    if (is_full_collect)
        blake2s256__update(&csprng__.pool_, csprng__.boot_rtc_, sizeof(csprng__.boot_rtc_));
    u64 ring_snap[ENTROPY_RING_SIZE];
    for (int i = 0; i < ENTROPY_RING_SIZE; i++)
        ring_snap[i] = __atomic_exchange_n(&entropy_ring__[i], 0ULL, __ATOMIC_RELAXED);
    u32 ev = __atomic_exchange_n(&entropy_ring_events__, 0U, __ATOMIC_RELAXED);
    blake2s256__update(&csprng__.pool_, ring_snap, sizeof(ring_snap));
    if (ev > 0)
        credit_entropy__(ev > 64U ? 64U : ev);
    struct blake2s_ctx pool_copy = csprng__.pool_;
    u8 pool_digest[32];
    blake2s256__final(&pool_copy, pool_digest);
    // ratchet input pool for backtracking resistance
    blake2s256__init(&csprng__.pool_);
    const char rtag[] = "TRIESTA-POOL-RATCHET-V3";
    blake2s256__update(&csprng__.pool_, rtag, sizeof(rtag) - 1U);
    blake2s256__update(&csprng__.pool_, pool_digest, sizeof(pool_digest));
    csprng__.pool_bytes_added_ = 0;
    struct blake2s_ctx kdf;
    blake2s256__init(&kdf);
    const char ktag[] = "TRIESTA-CSPRNG-V3";
    csprng__.call_counter_++;
    blake2s256__update(&kdf, ktag, sizeof(ktag) - 1U);
    blake2s256__update(&kdf, old_key, sizeof(old_key));
    blake2s256__update(&kdf, pool_digest, sizeof(pool_digest));
    blake2s256__update(&kdf, &csprng__.call_counter_, sizeof(csprng__.call_counter_));
    u8 new_key[32];
    blake2s256__final(&kdf, new_key);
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
    memzero_sec(pool_digest, sizeof(pool_digest));
    memzero_sec(old_key, sizeof(old_key));
    memzero_sec(new_key, sizeof(new_key));
}
// locked ->
static void init_csprng__(void)
{
    memset(&csprng__, 0, sizeof(csprng__));
    blake2s256__init(&csprng__.pool_);
    const char tag[] = "TRIESTA-ENTROPY-POOL-V3";
    blake2s256__update(&csprng__.pool_, tag, sizeof(tag) - 1U);
    fetch_rtc_bytes(csprng__.boot_rtc_);
    blake2s256__update(&csprng__.pool_, csprng__.boot_rtc_, sizeof(csprng__.boot_rtc_));
    reseed_csprng__(true);
}
void csprng__init(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&csprng_lock__, &flags);
    init_csprng__();
    spin_unlock_irqrestore(&csprng_lock__, flags);
    serial__puts("kernel: cryptographic PRNG initialized (BLAKE2s-256 + ChaCha20)\n");
}
void csprng__reseed_now(void)
{
    u8 vrng_buf[32];
    int vgot = virtio_rng__is_ready() ? virtio_rng__fetch_bytes(vrng_buf, sizeof(vrng_buf)) : 0;
    irq_flags_t flags;
    spin_lock_irqsave(&csprng_lock__, &flags);
    if (!csprng__.is_init_)
        init_csprng__();
    if (vgot > 0)
    {
        blake2s256__update(&csprng__.pool_, vrng_buf, (u32)vgot);
        credit_entropy__((u32)vgot * 8U);
    }
    reseed_csprng__(true);
    spin_unlock_irqrestore(&csprng_lock__, flags);
    memzero_sec(vrng_buf, sizeof(vrng_buf));
}
void csprng__add_entropy_u64(u64 sample)
{
    u32 idx = __atomic_fetch_add(&entropy_ring_idx__, 1U, __ATOMIC_RELAXED) % ENTROPY_RING_SIZE;
    u64 mix = (sample * 0x9E3779B97F4A7C15ULL) ^ fetch_rdtsc();
    __atomic_fetch_xor(&entropy_ring__[idx], mix, __ATOMIC_RELAXED);
    __atomic_fetch_add(&entropy_ring_events__, 1U, __ATOMIC_RELAXED);
}
void csprng__add_entropy(const void *data, u32 len)
{
    if (!data || len == 0)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&csprng_lock__, &flags);
    if (!csprng__.is_init_)
        init_csprng__();
    u64 tsc = fetch_rdtsc();
    blake2s256__update(&csprng__.pool_, &tsc, sizeof(tsc));
    blake2s256__update(&csprng__.pool_, data, len);
    csprng__.pool_bytes_added_ += len;
    if (csprng__.pool_bytes_added_ >= 256U && (timer_ticks__ - csprng__.last_reseed_tick_) >= 50ULL)
        reseed_csprng__(false);
    spin_unlock_irqrestore(&csprng_lock__, flags);
}
u32 csprng__fetch_entropy_bits(void)
{
    return csprng__.entropy_bits_;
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
    csprng__.state_[12] = 0;
    if (++csprng__.state_[13] == 0 && ++csprng__.state_[14] == 0)
        csprng__.state_[15]++;
    memzero_sec(new_key, sizeof(new_key));
    memzero_sec(csprng__.keystream_, sizeof(csprng__.keystream_));
    csprng__.keystream_pos_ = CHACHA20_BLOCK_SIZE;
    spin_unlock_irqrestore(&csprng_lock__, flags);
}

// end