// aead.h
// last updated: 17/11/2026
#pragma once
#include <triesta_types.h>
void xchacha20_poly1305_encrypt(const u8 key[32], const u8 nonce[24], const u8 *ad, usize ad_len, const u8 *in, u8 *out, usize in_len, u8 out_mac[16]);
int xchacha20_poly1305_decrypt(const u8 key[32], const u8 nonce[24], const u8 *ad, usize ad_len, const u8 *in, u8 *out, usize in_len, const u8 mac_in[16]);
void chacha20_poly1305_encrypt(const u8 key[32], const u8 nonce[12], const u8 *ad, usize ad_len, const u8 *in, u8 *out, usize in_len, u8 out_mac[16]);
int chacha20_poly1305_decrypt(const u8 key[32], const u8 nonce[12], const u8 *ad, usize ad_len, const u8 *in, u8 *out, usize in_len, const u8 mac_in[16]);

// end