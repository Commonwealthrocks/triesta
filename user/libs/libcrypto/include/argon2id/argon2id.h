// argon2id.h
// last updated: 17/11/2026
#pragma once
#include <argon2.h>
#include <triesta_types.h>
// default OWASP / RFC 9106 params for TriestaOS (64 MiB RAM)
#define ARGON2ID_M_COST      65536
#define ARGON2ID_T_COST      3
#define ARGON2ID_LANES       1
#define ARGON2ID_HASHLEN     32
#define ARGON2ID_SALTLEN     16
#define ARGON2ID_ENCODED_LEN 160
int argon2id_hash(const void *password, usize pwdlen, const void *salt, usize saltlen, void *out);
int argon2id_verify_raw(const void *password, usize pwdlen, const void *salt, usize saltlen, const void *hash);
void argon2id_encode(const u8 *hash, usize hashlen, const u8 *salt, usize saltlen, char *out_buf);
int argon2id_verify_encoded(const char *password, const char *encoded);
int argon2id_hash_phc(const void *password, usize pwdlen, const void *salt, usize saltlen, char *out_encoded, usize encodedlen);

// end