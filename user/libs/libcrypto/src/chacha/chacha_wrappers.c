// chacha_wrappers.c
// last updated: 17/11/2026
#include "chacha/aead.h"
#include "chacha/poly1305.h"
#include "chacha/xchacha20.h"
#include <mbedtls/chachapoly.h>
#include <string.h>
static inline u32 load32_le(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static inline void store32_le(u8 *p, u32 v)
{
    p[0] = (u8)(v & 0xffU);
    p[1] = (u8)((v >> 8) & 0xffU);
    p[2] = (u8)((v >> 16) & 0xffU);
    p[3] = (u8)((v >> 24) & 0xffU);
}
static inline u32 rotl32(u32 v, int n)
{
    return (v << n) | (v >> (32 - n));
}
#define QR(a, b, c, d)                     do                                     {                                      a += b; d ^= a; d = rotl32(d, 16); c += d; b ^= c; b = rotl32(b, 12); a += b; d ^= a; d = rotl32(d, 8);  c += d; b ^= c; b = rotl32(b, 7);  } while (0)
void hchacha20(const u8 key[32], const u8 nonce[16], u8 out_key[32])
{
    u32 s[16];
    s[0] = 0x61707865U;
    s[1] = 0x3320646eU;
    s[2] = 0x79622d32U;
    s[3] = 0x6b206574U;
    for (int i = 0; i < 8; i++)
        s[4 + i] = load32_le(key + (i * 4));
    for (int i = 0; i < 4; i++)
        s[12 + i] = load32_le(nonce + (i * 4));
    for (int i = 0; i < 10; i++)
    {
        QR(s[0], s[4], s[8], s[12]);
        QR(s[1], s[5], s[9], s[13]);
        QR(s[2], s[6], s[10], s[14]);
        QR(s[3], s[7], s[11], s[15]);
        QR(s[0], s[5], s[10], s[15]);
        QR(s[1], s[6], s[11], s[12]);
        QR(s[2], s[7], s[8], s[13]);
        QR(s[3], s[4], s[9], s[14]);
    }
    for (int i = 0; i < 4; i++)
    {
        store32_le(out_key + (i * 4), s[i]);
        store32_le(out_key + 16 + (i * 4), s[12 + i]);
    }
    explicit_bzero(s, sizeof(s));
}
void chacha20_init(xchacha20_ctx *ctx, const u8 key[32], const u8 nonce[12])
{
    if (!ctx || !key || !nonce)
        return;
    mbedtls_chacha20_init(&ctx->ctx_);
    if (mbedtls_chacha20_setkey(&ctx->ctx_, key) != 0 ||
        mbedtls_chacha20_starts(&ctx->ctx_, nonce, 0) != 0)
        mbedtls_chacha20_free(&ctx->ctx_);
}
void xchacha20_init(xchacha20_ctx *ctx, const u8 key[32], const u8 nonce[24])
{
    u8 subkey[32];
    u8 chacha_nonce[12];
    if (!ctx || !key || !nonce)
        return;
    hchacha20(key, nonce, subkey);
    memset(chacha_nonce, 0, 4);
    memcpy(chacha_nonce + 4, nonce + 16, 8);
    chacha20_init(ctx, subkey, chacha_nonce);
    explicit_bzero(subkey, sizeof(subkey));
    explicit_bzero(chacha_nonce, sizeof(chacha_nonce));
}
void xchacha20_crypt(xchacha20_ctx *ctx, const u8 *in, u8 *out, usize len)
{
    if (!ctx || !out || (!in && len > 0))
        return;
    mbedtls_chacha20_update(&ctx->ctx_, len, in, out);
}
void poly1305_init(poly1305_ctx *ctx, const u8 key[32])
{
    if (!ctx || !key)
        return;
    mbedtls_poly1305_init(&ctx->ctx_);
    mbedtls_poly1305_starts(&ctx->ctx_, key);
}
void poly1305_update(poly1305_ctx *ctx, const u8 *m, usize bytes)
{
    if (!ctx || (!m && bytes > 0))
        return;
    mbedtls_poly1305_update(&ctx->ctx_, m, bytes);
}
void poly1305_finish(poly1305_ctx *ctx, u8 mac[16])
{
    if (!ctx || !mac)
        return;
    mbedtls_poly1305_finish(&ctx->ctx_, mac);
    mbedtls_poly1305_free(&ctx->ctx_);
}
void chacha20_poly1305_encrypt(const u8 key[32], const u8 nonce[12], const u8 *ad, usize ad_len, const u8 *in, u8 *out, usize in_len, u8 out_mac[16])
{
    mbedtls_chachapoly_context ctx;
    mbedtls_chachapoly_init(&ctx);
    int rc = -1;
    if (mbedtls_chachapoly_setkey(&ctx, key) == 0)
        rc = mbedtls_chachapoly_encrypt_and_tag(&ctx, in_len, nonce, ad, ad_len, in, out, out_mac);
    if (rc != 0)
    {
        if (out && in_len > 0)
            explicit_bzero(out, in_len);
        if (out_mac)
            explicit_bzero(out_mac, 16);
    }
    mbedtls_chachapoly_free(&ctx);
}
int chacha20_poly1305_decrypt(const u8 key[32], const u8 nonce[12], const u8 *ad, usize ad_len, const u8 *in, u8 *out, usize in_len, const u8 mac_in[16])
{
    mbedtls_chachapoly_context ctx;
    mbedtls_chachapoly_init(&ctx);
    int ret = -err_acces;
    if (mbedtls_chachapoly_setkey(&ctx, key) == 0)
    {
        if (mbedtls_chachapoly_auth_decrypt(&ctx, in_len, nonce, ad, ad_len, mac_in, in, out) == 0)
            ret = 0;
    }
    mbedtls_chachapoly_free(&ctx);
    if (ret != 0 && out && in_len > 0)
        explicit_bzero(out, in_len);
    return ret;
}
void xchacha20_poly1305_encrypt(const u8 key[32], const u8 nonce[24], const u8 *ad, usize ad_len, const u8 *in, u8 *out, usize in_len, u8 out_mac[16])
{
    u8 subkey[32];
    u8 chacha_nonce[12];
    hchacha20(key, nonce, subkey);
    memset(chacha_nonce, 0, 4);
    memcpy(chacha_nonce + 4, nonce + 16, 8);
    chacha20_poly1305_encrypt(subkey, chacha_nonce, ad, ad_len, in, out, in_len, out_mac);
    explicit_bzero(subkey, sizeof(subkey));
    explicit_bzero(chacha_nonce, sizeof(chacha_nonce));
}
int xchacha20_poly1305_decrypt(const u8 key[32], const u8 nonce[24], const u8 *ad, usize ad_len, const u8 *in, u8 *out, usize in_len, const u8 mac_in[16])
{
    u8 subkey[32];
    u8 chacha_nonce[12];
    hchacha20(key, nonce, subkey);
    memset(chacha_nonce, 0, 4);
    memcpy(chacha_nonce + 4, nonce + 16, 8);
    int ret = chacha20_poly1305_decrypt(subkey, chacha_nonce, ad, ad_len, in, out, in_len, mac_in);
    explicit_bzero(subkey, sizeof(subkey));
    explicit_bzero(chacha_nonce, sizeof(chacha_nonce));
    return ret;
}

// end