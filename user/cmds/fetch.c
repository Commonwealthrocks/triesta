// fetch.c
// last updated: 26/12/2026
#include <arpa/inet.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <tls.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {"fetch [options] <url>"};
    static const struct cmd_opt_doc opts[] = {
        {"-i, --insecure", "disable TLS certificate verification"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"fetch", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static int tcp_connect_host(const char *host, u16 port)
{
    u32 ip_net = inet_addr(host);
    if (ip_net == (u32)-1)
    {
        struct hostent *he = gethostbyname(host);
        if (!he || !he->h_addr_list || !he->h_addr_list[0])
            return -err_noent;
        memcpy(&ip_net, he->h_addr_list[0], sizeof(ip_net));
    }
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0)
        return -err_io;
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = ip_net;
    if (connect(sock, (struct sockaddr *)&addr, sizeof(addr)) != 0)
    {
        close(sock);
        return -err_io;
    }
    return sock;
}
int main(int argc, char **argv)
{
    const char *url = NULL;
    bool should_verify = true;
    for (int i = 1; i < argc; i++)
    {
        if (is_help_flag(argv[i]))
        {
            print_help();
            return 0;
        }
        if (strcmp(argv[i], "-i") == 0 || strcmp(argv[i], "--insecure") == 0)
            should_verify = false;
        else
            url = argv[i];
    }
    if (!url)
    {
        cmd__usage_err("fetch", "missing URL operand");
        return 1;
    }
    bool is_tls = false;
    const char *p = NULL;
    u16 port = 80;
    if (strncmp(url, "https://", 8) == 0)
    {
        is_tls = true;
        port = 443;
        p = url + 8;
    }
    else if (strncmp(url, "http://", 7) == 0)
    {
        is_tls = false;
        port = 80;
        p = url + 7;
    }
    else
    {
        cmd__err("fetch", "unsupported URL scheme (use http:// or https://)");
        return 1;
    }
    const char *slash = strchr(p, '/');
    const char *path = slash ? slash : "/";
    usize auth_len = slash ? (usize)(slash - p) : strlen(p);
    if (auth_len == 0 || auth_len >= 256)
    {
        cmd__err("fetch", "invalid host in URL");
        return 1;
    }
    char authority[256];
    memcpy(authority, p, auth_len);
    authority[auth_len] = '\0';
    char host[256];
    char *colon = strchr(authority, ':');
    if (colon)
    {
        usize hlen = (usize)(colon - authority);
        if (hlen == 0 || hlen >= sizeof(host))
        {
            cmd__err("fetch", "invalid hostname");
            return 1;
        }
        memcpy(host, authority, hlen);
        host[hlen] = '\0';
        long parsed_port = strtol(colon + 1, NULL, 10);
        if (parsed_port <= 0 || parsed_port > 65535)
        {
            cmd__err("fetch", "invalid port '%s'", colon + 1);
            return 1;
        }
        port = (u16)parsed_port;
    }
    else
        snprintf(host, sizeof(host), "%s", authority);
    int sock = tcp_connect_host(host, port);
    if (sock < 0)
    {
        cmd__err("fetch", "failed to connect to %s:%u", host, (u32)port);
        return 1;
    }
    tls_ctx *tls = NULL;
    if (is_tls)
    {
        tls = tls_connect_ex(sock, host, TRIESTA_DEFAULT_CA_BUNDLE, should_verify ? 1 : 0);
        if (!tls)
        {
            cmd__err("fetch", "TLS connection or verification failed for %s", host);
            close(sock);
            return 1;
        }
    }
    usize req_cap = strlen(path) + strlen(authority) + 128;
    char *req = (char *)malloc(req_cap);
    if (!req)
    {
        cmd__err("fetch", "out of memory");
        if (tls)
            tls_close(tls);
        close(sock);
        return 1;
    }
    int req_len = snprintf(req, req_cap, "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: TriestaOS-fetch/2.0\r\nConnection: close\r\n\r\n", path, authority);
    if (req_len <= 0 || (usize)req_len >= req_cap)
    {
        free(req);
        cmd__err("fetch", "HTTP request too large");
        if (tls)
            tls_close(tls);
        close(sock);
        return 1;
    }
    i64 sent = is_tls ? tls_send(tls, req, (usize)req_len) : send(sock, req, (usize)req_len, 0);
    free(req);
    if (sent < 0)
    {
        cmd__err("fetch", "failed to send request");
        if (tls)
            tls_close(tls);
        close(sock);
        return 1;
    }
    char buf[4096];
    for (;;)
    {
        i64 n = is_tls ? tls_recv(tls, buf, sizeof(buf) - 1) : recv(sock, buf, sizeof(buf) - 1, 0);
        if (n <= 0)
            break;
        buf[n] = '\0';
        fwrite(buf, 1, (usize)n, stdout);
    }
    fflush(stdout);
    if (tls)
        tls_close(tls);
    close(sock);
    return 0;
}

// end