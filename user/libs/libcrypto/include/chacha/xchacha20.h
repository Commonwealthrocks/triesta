// xchacha20.h
// last updated: 17/11/2026
#pragma once
#include <mbedtls/chacha20.h>
#include <triesta_types.h>
typedef struct xchacha20_ctx
{
    mbedtls_chacha20_context ctx_;
} xchacha20_ctx;
void hchacha20(const u8 key[32], const u8 nonce[16], u8 out_key[32]);
void xchacha20_init(xchacha20_ctx *ctx, const u8 key[32], const u8 nonce[24]);
void chacha20_init(xchacha20_ctx *ctx, const u8 key[32], const u8 nonce[12]);
void xchacha20_crypt(xchacha20_ctx *ctx, const u8 *in, u8 *out, usize len);

// end