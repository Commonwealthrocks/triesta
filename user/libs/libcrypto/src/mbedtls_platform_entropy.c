// mbedtls_platform_entropy.c
// last updated: 17/11/2026
#include "mbedtls/build_info.h"
#include "mbedtls/entropy.h"
#include "entropy_poll.h"
#include <sys/random.h>
#include <triesta_types.h>
// Mbed TLS hardware entropy callback backed by kernel getentropy()
int mbedtls_hardware_poll(void *data, u8 *output, size_t len, size_t *out_len)
{
    (void)data;
    size_t got = 0;
    if (!output || !out_len)
        return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
    *out_len = 0;
    while (got < len)
    {
        size_t chunk = len - got;
        if (chunk > 256)
            chunk = 256;
        if (getentropy(output + got, chunk) != 0)
            return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
        got += chunk;
    }
    *out_len = got;
    return 0;
}

// end