// argon2id.c
// last updated: 17/11/2026
#include "argon2id/argon2id.h"
#include "mbedtls/constant_time.h"
#include <argon2.h>
#include <stdio.h>
#include <string.h>
static const char b64_alphabet__[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
// RFC 9106 unpadded PHC base64 encoder
static usize phc_b64_encode(char *dst, usize dst_len, const u8 *src, usize src_len)
{
    if (src_len > 65536U)
        return (usize)-1;
    usize olen = (src_len / 3U) * 4U;
    if (src_len % 3 == 1)
        olen += 2;
    else if (src_len % 3 == 2)
        olen += 3;
    if (!dst || dst_len <= olen)
        return (usize)-1;
    usize di = 0;
    u32 acc = 0;
    u32 acc_len = 0;
    for (usize i = 0; i < src_len; i++)
    {
        acc = (acc << 8) | src[i];
        acc_len += 8;
        while (acc_len >= 6)
        {
            acc_len -= 6;
            dst[di++] = b64_alphabet__[(acc >> acc_len) & 0x3F];
        }
    }
    if (acc_len > 0)
        dst[di++] = b64_alphabet__[(acc << (6 - acc_len)) & 0x3F];
    dst[di] = '\0';
    return di;
}
int argon2id_hash(const void *password, usize pwdlen, const void *salt, usize saltlen, void *out)
{
    if (!password || !salt || !out)
        return -err_inval;
    int rc = argon2id_hash_raw(ARGON2ID_T_COST, ARGON2ID_M_COST, ARGON2ID_LANES, password, pwdlen, salt, saltlen, out, ARGON2ID_HASHLEN);
    return (rc == ARGON2_OK) ? 0 : -err_inval;
}
int argon2id_verify_raw(const void *password, usize pwdlen, const void *salt, usize saltlen, const void *hash)
{
    u8 candidate[ARGON2ID_HASHLEN];
    if (!password || !salt || !hash)
        return -err_inval;
    if (argon2id_hash(password, pwdlen, salt, saltlen, candidate) != 0)
    {
        explicit_bzero(candidate, sizeof(candidate));
        return -err_inval;
    }
    int diff = mbedtls_ct_memcmp(candidate, hash, ARGON2ID_HASHLEN);
    explicit_bzero(candidate, sizeof(candidate));
    return (diff == 0) ? 0 : -err_acces;
}
void argon2id_encode(const u8 *hash, usize hashlen, const u8 *salt, usize saltlen, char *out_buf)
{
    char salt_b64[64];
    char hash_b64[96];
    if (!hash || !salt || !out_buf)
    {
        if (out_buf)
            out_buf[0] = '\0';
        return;
    }
    if (phc_b64_encode(salt_b64, sizeof(salt_b64), salt, saltlen) == (usize)-1 || phc_b64_encode(hash_b64, sizeof(hash_b64), hash, hashlen) == (usize)-1)
    {
        explicit_bzero(salt_b64, sizeof(salt_b64));
        explicit_bzero(hash_b64, sizeof(hash_b64));
        out_buf[0] = '\0';
        return;
    }
    snprintf(out_buf, ARGON2ID_ENCODED_LEN, "$argon2id$v=%d$m=%u,t=%u,p=%u$%s$%s", ARGON2_VERSION_NUMBER, (u32)ARGON2ID_M_COST, (u32)ARGON2ID_T_COST, (u32)ARGON2ID_LANES, salt_b64, hash_b64);
    explicit_bzero(salt_b64, sizeof(salt_b64));
    explicit_bzero(hash_b64, sizeof(hash_b64));
}
int argon2id_verify_encoded(const char *password, const char *encoded)
{
    if (!password || !encoded)
        return -err_inval;
    int rc = argon2id_verify(encoded, password, strlen(password));
    return (rc == ARGON2_OK) ? 0 : -err_acces;
}
int argon2id_hash_phc(const void *password, usize pwdlen, const void *salt, usize saltlen, char *out_encoded, usize encodedlen)
{
    if (!password || !salt || !out_encoded)
        return -err_inval;
    int rc = argon2id_hash_encoded(ARGON2ID_T_COST, ARGON2ID_M_COST, ARGON2ID_LANES, password, pwdlen, salt, saltlen, ARGON2ID_HASHLEN, out_encoded, encodedlen);
    return (rc == ARGON2_OK) ? 0 : -err_inval;
}

// end