// prng.h
// last updated: 17/11/2026
#pragma once
#include <triesta_types.h>
// fork-safe Mbed TLS CTR-DRBG backed by kernel getentropy()
int prng_init(void);
void prng_stir(int n);
int prng_bytes(void *out, usize len);
int prng_nonce(void *out, usize len);

// end