// hkdf.h
// last updated: 17/11/2026
#pragma once
#include "hmac_sha256.h"
void hkdf_extract(const u8 *salt, usize salt_len, const u8 *ikm, usize ikm_len, u8 out_prk[HMAC_SHA256_MAC_SIZE]);
void hkdf_expand(const u8 *prk, usize prk_len, const u8 *info, usize info_len, u8 *out_okm, usize out_len);

// end