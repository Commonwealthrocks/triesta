// hash_wrappers.c
// last updated: 17/11/2026
#include "hash/hkdf.h"
#include "hash/hmac_sha256.h"
#include "hash/sha256.h"
#include "hash/sha512.h"
#include <mbedtls/hkdf.h>
#include <mbedtls/md.h>
#include <string.h>
void sha256_init(sha256_ctx *ctx)
{
    if (!ctx)
        return;
    mbedtls_sha256_init(&ctx->ctx_);
    mbedtls_sha256_starts(&ctx->ctx_, 0);
}
void sha256_update(sha256_ctx *ctx, const u8 *data, usize len)
{
    if (!ctx || (!data && len > 0))
        return;
    mbedtls_sha256_update(&ctx->ctx_, data, len);
}
void sha256_final(sha256_ctx *ctx, u8 hash[SHA256_HASH_SIZE])
{
    if (!ctx || !hash)
        return;
    mbedtls_sha256_finish(&ctx->ctx_, hash);
    mbedtls_sha256_free(&ctx->ctx_);
}
void sha256(const u8 *data, usize len, u8 hash[SHA256_HASH_SIZE])
{
    if (!hash)
        return;
    mbedtls_sha256(data, len, hash, 0);
}
void sha512_init(sha512_ctx *ctx)
{
    if (!ctx)
        return;
    mbedtls_sha512_init(&ctx->ctx_);
    mbedtls_sha512_starts(&ctx->ctx_, 0);
}
void sha512_update(sha512_ctx *ctx, const u8 *data, usize len)
{
    if (!ctx || (!data && len > 0))
        return;
    mbedtls_sha512_update(&ctx->ctx_, data, len);
}
void sha512_final(sha512_ctx *ctx, u8 hash[SHA512_HASH_SIZE])
{
    if (!ctx || !hash)
        return;
    mbedtls_sha512_finish(&ctx->ctx_, hash);
    mbedtls_sha512_free(&ctx->ctx_);
}
void sha512(const u8 *data, usize len, u8 hash[SHA512_HASH_SIZE])
{
    if (!hash)
        return;
    mbedtls_sha512(data, len, hash, 0);
}
void hmac_sha256(const u8 *key, usize key_len, const u8 *data, usize data_len, u8 mac[HMAC_SHA256_MAC_SIZE])
{
    const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!md || !mac)
        return;
    mbedtls_md_hmac(md, key, key_len, data, data_len, mac);
}
void hkdf_extract(const u8 *salt, usize salt_len, const u8 *ikm, usize ikm_len, u8 out_prk[HMAC_SHA256_MAC_SIZE])
{
    const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!md || !out_prk)
        return;
    mbedtls_hkdf_extract(md, salt, salt_len, ikm, ikm_len, out_prk);
}
void hkdf_expand(const u8 *prk, usize prk_len, const u8 *info, usize info_len, u8 *out_okm, usize out_len)
{
    const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!md || !prk || !out_okm)
        return;
    mbedtls_hkdf_expand(md, prk, prk_len, info, info_len, out_okm, out_len);
}

// end