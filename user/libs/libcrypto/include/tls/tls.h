// tls.h
// last updated: 17/11/2026
#pragma once
#include <triesta_types.h>
typedef struct tls_ctx tls_ctx;
#define TRIESTA_DEFAULT_CA_BUNDLE "/System/Configuration/certs.pem"
tls_ctx *tls_connect_ex(int sockfd, const char *hostname, const char *ca_file, int verify);
tls_ctx *tls_connect(int sockfd, const char *hostname);
i64 tls_send(tls_ctx *ctx, const void *buf, unsigned long len);
i64 tls_recv(tls_ctx *ctx, void *buf, unsigned long len);
void tls_close(tls_ctx *ctx);

// end