// hmac_sha256.h
// last updated: 17/11/2026
#pragma once
#include "sha256.h"
#define HMAC_SHA256_MAC_SIZE SHA256_HASH_SIZE
void hmac_sha256(const u8 *key, usize key_len, const u8 *data, usize data_len, u8 mac[HMAC_SHA256_MAC_SIZE]);

// end