// poly1305.h
// last updated: 17/11/2026
#pragma once
#include <mbedtls/poly1305.h>
#include <triesta_types.h>
typedef struct poly1305_ctx
{
    mbedtls_poly1305_context ctx_;
} poly1305_ctx;
void poly1305_init(poly1305_ctx *ctx, const u8 key[32]);
void poly1305_update(poly1305_ctx *ctx, const u8 *m, usize bytes);
void poly1305_finish(poly1305_ctx *ctx, u8 mac[16]);

// end