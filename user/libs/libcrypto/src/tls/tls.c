// tls.c
// last updated: 17/11/2026
#include "tls/tls.h"
#include <errno.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
struct tls_ctx
{
    int sockfd_;
    bool is_handshake_done_;
    mbedtls_entropy_context entropy_;
    mbedtls_ctr_drbg_context ctr_drbg_;
    mbedtls_x509_crt cacert_;
    mbedtls_ssl_config conf_;
    mbedtls_ssl_context ssl_;
};
static int bio_send_cb(void *ctx, const u8 *buf, size_t len)
{
    int fd = *(int *)ctx;
    i64 ret = send(fd, buf, (unsigned long)len, MSG_NOSIGNAL);
    if (ret < 0)
    {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            return MBEDTLS_ERR_SSL_WANT_WRITE;
        return -1;
    }
    return (int)ret;
}
static int bio_recv_cb(void *ctx, u8 *buf, size_t len)
{
    int fd = *(int *)ctx;
    i64 ret = recv(fd, buf, (unsigned long)len, 0);
    if (ret < 0)
    {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            return MBEDTLS_ERR_SSL_WANT_READ;
        return -1;
    }
    return (int)ret;
}
tls_ctx *tls_connect_ex(int sockfd, const char *hostname, const char *ca_file, int verify)
{
    if (sockfd < 0 || !hostname || !hostname[0])
        return NULL;
    tls_ctx *ctx = (tls_ctx *)calloc(1, sizeof(tls_ctx));
    if (!ctx)
        return NULL;
    ctx->sockfd_ = sockfd;
    mbedtls_entropy_init(&ctx->entropy_);
    mbedtls_ctr_drbg_init(&ctx->ctr_drbg_);
    mbedtls_x509_crt_init(&ctx->cacert_);
    mbedtls_ssl_config_init(&ctx->conf_);
    mbedtls_ssl_init(&ctx->ssl_);
    const char *pers = "triesta_tls_client";
    int ret = mbedtls_ctr_drbg_seed(&ctx->ctr_drbg_, mbedtls_entropy_func, &ctx->entropy_, (const u8 *)pers, strlen(pers));
    if (ret != 0)
    {
        fprintf(stderr, "tls: CTR-DRBG seed failed (-0x%04x)\n", (u32)(-ret));
        goto fail;
    }
    ret = mbedtls_ssl_config_defaults(&ctx->conf_, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0)
    {
        fprintf(stderr, "tls: config defaults failed (-0x%04x)\n", (u32)(-ret));
        goto fail;
    }
    mbedtls_ssl_conf_min_tls_version(&ctx->conf_, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_max_tls_version(&ctx->conf_, MBEDTLS_SSL_VERSION_TLS1_3);
    mbedtls_ssl_conf_rng(&ctx->conf_, mbedtls_ctr_drbg_random, &ctx->ctr_drbg_);
    if (verify)
    {
        const char *bundle = ca_file ? ca_file : TRIESTA_DEFAULT_CA_BUNDLE;
        ret = mbedtls_x509_crt_parse_file(&ctx->cacert_, bundle);
        if (ret != 0)
        {
            fprintf(stderr, "tls: failed to load CA bundle '%s' (%d)\n", bundle, ret);
            goto fail;
        }
        mbedtls_ssl_conf_ca_chain(&ctx->conf_, &ctx->cacert_, NULL);
        mbedtls_ssl_conf_authmode(&ctx->conf_, MBEDTLS_SSL_VERIFY_REQUIRED);
    }
    else
        mbedtls_ssl_conf_authmode(&ctx->conf_, MBEDTLS_SSL_VERIFY_NONE);
    ret = mbedtls_ssl_setup(&ctx->ssl_, &ctx->conf_);
    if (ret != 0)
    {
        fprintf(stderr, "tls: ssl_setup failed (-0x%04x)\n", (u32)(-ret));
        goto fail;
    }
    ret = mbedtls_ssl_set_hostname(&ctx->ssl_, hostname);
    if (ret != 0)
    {
        fprintf(stderr, "tls: set_hostname failed (-0x%04x)\n", (u32)(-ret));
        goto fail;
    }
    mbedtls_ssl_set_bio(&ctx->ssl_, &ctx->sockfd_, bio_send_cb, bio_recv_cb, NULL);
    while ((ret = mbedtls_ssl_handshake(&ctx->ssl_)) != 0)
    {
        if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE)
        {
            if (ret == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED)
            {
                char vrfy_buf[512];
                u32 flags = mbedtls_ssl_get_verify_result(&ctx->ssl_);
                mbedtls_x509_crt_verify_info(vrfy_buf, sizeof(vrfy_buf), "  ! ", flags);
                fprintf(stderr, "tls: certificate verification failed:\n%s\n", vrfy_buf);
            }
            else
                fprintf(stderr, "tls: handshake failed (-0x%04x)\n", (u32)(-ret));
            goto fail;
        }
    }
    ctx->is_handshake_done_ = true;
    return ctx;
fail:
    tls_close(ctx);
    return NULL;
}
tls_ctx *tls_connect(int sockfd, const char *hostname)
{
    return tls_connect_ex(sockfd, hostname, TRIESTA_DEFAULT_CA_BUNDLE, 1);
}
i64 tls_send(tls_ctx *ctx, const void *buf, unsigned long len)
{
    if (!ctx || !ctx->is_handshake_done_ || (!buf && len > 0))
        return -err_inval;
    const u8 *p = (const u8 *)buf;
    usize sent = 0;
    while (sent < (usize)len)
    {
        int ret = mbedtls_ssl_write(&ctx->ssl_, p + sent, (usize)len - sent);
        if (ret > 0)
            sent += (usize)ret;
        else if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE)
            continue;
        else
            return -err_io;
    }
    return (i64)sent;
}
i64 tls_recv(tls_ctx *ctx, void *buf, unsigned long len)
{
    if (!ctx || !ctx->is_handshake_done_ || !buf || len == 0)
        return -err_inval;
    for (;;)
    {
        int ret = mbedtls_ssl_read(&ctx->ssl_, (u8 *)buf, (usize)len);
        if (ret > 0)
            return (i64)ret;
        if (ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)
            return 0;
        if (ret == 0 || ret == MBEDTLS_ERR_SSL_CONN_EOF)
            return -err_connaborted;
        if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE)
            continue;
        return -err_io;
    }
}
void tls_close(tls_ctx *ctx)
{
    if (!ctx)
        return;
    if (ctx->is_handshake_done_)
        mbedtls_ssl_close_notify(&ctx->ssl_);
    mbedtls_ssl_free(&ctx->ssl_);
    mbedtls_ssl_config_free(&ctx->conf_);
    mbedtls_x509_crt_free(&ctx->cacert_);
    mbedtls_ctr_drbg_free(&ctx->ctr_drbg_);
    mbedtls_entropy_free(&ctx->entropy_);
    explicit_bzero(ctx, sizeof(*ctx));
    free(ctx);
}

// end