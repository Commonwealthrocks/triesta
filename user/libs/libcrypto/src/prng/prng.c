// prng.c
// last updated: 17/11/2026
#include "prng/prng.h"
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <string.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>
#define PRNG_RESEED_BYTES (64U * 1024U)
static mbedtls_entropy_context prng_entropy__;
static mbedtls_ctr_drbg_context prng_ctr_drbg__;
static bool is_drbg_ready__ = false;
static int drbg_pid__ = -1;
static usize bytes_since_reseed__ = 0;
static int prng_seed_fresh(void)
{
    struct
    {
        int pid_;
        struct timespec ts_;
        u8 extra_[32];
    } perso;
    if (is_drbg_ready__)
    {
        mbedtls_ctr_drbg_free(&prng_ctr_drbg__);
        mbedtls_entropy_free(&prng_entropy__);
        is_drbg_ready__ = false;
    }
    mbedtls_entropy_init(&prng_entropy__);
    mbedtls_ctr_drbg_init(&prng_ctr_drbg__);
    mbedtls_ctr_drbg_set_reseed_interval(&prng_ctr_drbg__, 256);
    memset(&perso, 0, sizeof(perso));
    perso.pid_ = getpid();
    clock_gettime(CLOCK_MONOTONIC, &perso.ts_);
    if (getentropy(perso.extra_, sizeof(perso.extra_)) != 0)
    {
        explicit_bzero(&perso, sizeof(perso));
        mbedtls_ctr_drbg_free(&prng_ctr_drbg__);
        mbedtls_entropy_free(&prng_entropy__);
        return -err_io;
    }
    int ret = mbedtls_ctr_drbg_seed(&prng_ctr_drbg__, mbedtls_entropy_func, &prng_entropy__, (const u8 *)&perso, sizeof(perso));
    explicit_bzero(&perso, sizeof(perso));
    if (ret != 0)
    {
        mbedtls_ctr_drbg_free(&prng_ctr_drbg__);
        mbedtls_entropy_free(&prng_entropy__);
        return -err_io;
    }
    is_drbg_ready__ = true;
    drbg_pid__ = getpid();
    bytes_since_reseed__ = 0;
    return 0;
}
static int prng_ensure_ready(bool should_reseed)
{
    int cur_pid = getpid();
    if (!is_drbg_ready__ || drbg_pid__ != cur_pid)
        return prng_seed_fresh();
    if (should_reseed || bytes_since_reseed__ >= PRNG_RESEED_BYTES)
    {
        u8 extra[32];
        if (getentropy(extra, sizeof(extra)) != 0)
            return prng_seed_fresh();
        int ret = mbedtls_ctr_drbg_reseed(&prng_ctr_drbg__, extra, sizeof(extra));
        explicit_bzero(extra, sizeof(extra));
        if (ret != 0)
            return -err_io;
        bytes_since_reseed__ = 0;
    }
    return 0;
}
int prng_init(void)
{
    return prng_seed_fresh();
}
void prng_stir(int n)
{
    (void)n;
    (void)prng_ensure_ready(true);
}
int prng_bytes(void *out, usize len)
{
    if (!out)
        return -err_inval;
    if (len == 0)
        return 0;
    if (prng_ensure_ready(false) != 0)
    {
        explicit_bzero(out, len);
        return -err_io;
    }
    u8 *dst = (u8 *)out;
    usize off = 0;
    while (off < len)
    {
        usize chunk = len - off;
        if (chunk > MBEDTLS_CTR_DRBG_MAX_REQUEST)
            chunk = MBEDTLS_CTR_DRBG_MAX_REQUEST;
        if (bytes_since_reseed__ + chunk > PRNG_RESEED_BYTES)
        {
            if (prng_ensure_ready(true) != 0)
            {
                explicit_bzero(out, len);
                return -err_io;
            }
        }
        if (mbedtls_ctr_drbg_random(&prng_ctr_drbg__, dst + off, chunk) != 0)
        {
            explicit_bzero(out, len);
            return -err_io;
        }
        bytes_since_reseed__ += chunk;
        off += chunk;
    }
    return 0;
}
int prng_nonce(void *out, usize len)
{
    if (!out)
        return -err_inval;
    if (len == 0)
        return 0;
    if (prng_ensure_ready(true) != 0)
    {
        explicit_bzero(out, len);
        return -err_io;
    }
    return prng_bytes(out, len);
}

// end