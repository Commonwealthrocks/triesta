// arc4random.c
// last updated: 02/12/2026
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <unistd.h>
#define ARC4_KEY_SZ 32U
#define ARC4_NONCE_SZ 8U
#define ARC4_SEED_SZ (ARC4_KEY_SZ + ARC4_NONCE_SZ)
#define ARC4_BLOCK_SZ 64U
#define ARC4_BUF_SZ 1024U
#define ARC4_RESEED_LIMIT (1600U * 1024U)
static volatile int arc4_lock__ = 0;
static struct
{
    uint32_t state_[16];
    uint8_t buf_[ARC4_BUF_SZ];
    size_t pos_;
    size_t count_;
    pid_t pid_;
    bool ready_;
} arc4_ctx__;
static inline void arc4__lock(void)
{
    while (__atomic_test_and_set(&arc4_lock__, __ATOMIC_ACQUIRE))
        __asm__ __volatile__("pause");
}
static inline void arc4__unlock(void)
{
    __atomic_clear(&arc4_lock__, __ATOMIC_RELEASE);
}
static inline uint32_t arc4__rotl32(uint32_t v, int n)
{
    return (v << n) | (v >> (32 - n));
}
static inline uint32_t arc4__le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
#define ARC4_QR(a, b, c, d)      \
    do                           \
    {                            \
        a += b;                  \
        d ^= a;                  \
        d = arc4__rotl32(d, 16); \
        c += d;                  \
        b ^= c;                  \
        b = arc4__rotl32(b, 12); \
        a += b;                  \
        d ^= a;                  \
        d = arc4__rotl32(d, 8);  \
        c += d;                  \
        b ^= c;                  \
        b = arc4__rotl32(b, 7);  \
    } while (0)
static void arc4__chacha_block(const uint32_t in[16], uint8_t out[64])
{
    uint32_t x[16];
    for (int i = 0; i < 16; i++)
        x[i] = in[i];
    for (int i = 0; i < 10; i++)
    {
        ARC4_QR(x[0], x[4], x[8], x[12]);
        ARC4_QR(x[1], x[5], x[9], x[13]);
        ARC4_QR(x[2], x[6], x[10], x[14]);
        ARC4_QR(x[3], x[7], x[11], x[15]);
        ARC4_QR(x[0], x[5], x[10], x[15]);
        ARC4_QR(x[1], x[6], x[11], x[12]);
        ARC4_QR(x[2], x[7], x[8], x[13]);
        ARC4_QR(x[3], x[4], x[9], x[14]);
    }
    for (int i = 0; i < 16; i++)
    {
        uint32_t v = x[i] + in[i];
        out[i * 4 + 0] = (uint8_t)(v);
        out[i * 4 + 1] = (uint8_t)(v >> 8);
        out[i * 4 + 2] = (uint8_t)(v >> 16);
        out[i * 4 + 3] = (uint8_t)(v >> 24);
    }
    explicit_bzero(x, sizeof(x));
}
static void arc4__rekey(const uint8_t *seed)
{
    uint8_t next_seed[ARC4_SEED_SZ];
    if (seed)
    {
        memcpy(next_seed, seed, ARC4_SEED_SZ);
    }
    else
    {
        uint8_t blk[ARC4_BLOCK_SZ];
        arc4__chacha_block(arc4_ctx__.state_, blk);
        memcpy(next_seed, blk, ARC4_SEED_SZ);
        explicit_bzero(blk, sizeof(blk));
    }
    arc4_ctx__.state_[0] = 0x61707865U;
    arc4_ctx__.state_[1] = 0x3320646EU;
    arc4_ctx__.state_[2] = 0x79622D32U;
    arc4_ctx__.state_[3] = 0x6B206574U;
    for (int i = 0; i < 8; i++)
        arc4_ctx__.state_[4 + i] = arc4__le32(&next_seed[i * 4]);
    arc4_ctx__.state_[12] = 0;
    arc4_ctx__.state_[13] = 0;
    arc4_ctx__.state_[14] = arc4__le32(&next_seed[32]);
    arc4_ctx__.state_[15] = arc4__le32(&next_seed[36]);
    explicit_bzero(next_seed, sizeof(next_seed));
}
static void arc4__refill(void)
{
    for (size_t off = 0; off < ARC4_BUF_SZ; off += ARC4_BLOCK_SZ)
    {
        arc4__chacha_block(arc4_ctx__.state_, arc4_ctx__.buf_ + off);
        if (++arc4_ctx__.state_[12] == 0)
            arc4_ctx__.state_[13]++;
    }
    arc4__rekey(NULL);
    arc4_ctx__.pos_ = 0;
}
static void arc4__stir_locked(void)
{
    uint8_t seed[ARC4_SEED_SZ];
    if (getentropy(seed, sizeof(seed)) != 0)
        getrandom(seed, sizeof(seed), 0);
    if (arc4_ctx__.ready_)
    {
        uint8_t blk[ARC4_BLOCK_SZ];
        arc4__chacha_block(arc4_ctx__.state_, blk);
        for (size_t i = 0; i < sizeof(seed); i++)
            seed[i] ^= blk[i];
        explicit_bzero(blk, sizeof(blk));
    }
    arc4__rekey(seed);
    explicit_bzero(seed, sizeof(seed));
    arc4__refill();
    arc4_ctx__.count_ = ARC4_RESEED_LIMIT;
    arc4_ctx__.pid_ = getpid();
    arc4_ctx__.ready_ = true;
}
void arc4random_buf(void *buf, size_t nbytes)
{
    if (!buf || nbytes == 0)
        return;
    uint8_t *dst = (uint8_t *)buf;
    pid_t cur_pid = getpid();
    arc4__lock();
    if (!arc4_ctx__.ready_ || arc4_ctx__.pid_ != cur_pid || arc4_ctx__.count_ < nbytes)
        arc4__stir_locked();
    while (nbytes > 0)
    {
        if (arc4_ctx__.pos_ >= ARC4_BUF_SZ)
            arc4__refill();
        size_t avail = ARC4_BUF_SZ - arc4_ctx__.pos_;
        size_t take = (nbytes < avail) ? nbytes : avail;
        memcpy(dst, arc4_ctx__.buf_ + arc4_ctx__.pos_, take);
        explicit_bzero(arc4_ctx__.buf_ + arc4_ctx__.pos_, take);
        arc4_ctx__.pos_ += take;
        dst += take;
        nbytes -= take;
        if (arc4_ctx__.count_ > take)
            arc4_ctx__.count_ -= take;
        else
            arc4_ctx__.count_ = 0;
    }
    arc4__unlock();
}
uint32_t arc4random(void)
{
    uint32_t val = 0;
    arc4random_buf(&val, sizeof(val));
    return val;
}
uint32_t arc4random_uniform(uint32_t upper_bound)
{
    if (upper_bound < 2U)
        return 0;
    uint32_t min = (0U - upper_bound) % upper_bound;
    for (;;)
    {
        uint32_t r = arc4random();
        if (r >= min)
            return r % upper_bound;
    }
}

// end