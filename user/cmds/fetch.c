// fetch.c
// last updated: 17/11/2026
#include <arpa/inet.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <tls.h>
#include <triesta_types.h>
#include <unistd.h>
static void print_help(void)
{
    printf("Usage: fetch [-i|--insecure] <url>\n");
    printf("Download content over HTTP or verified TLS (HTTPS).\n");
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
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "/?") == 0)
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
        print_help();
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
        fprintf(stderr, "fetch: unsupported URL scheme (use http:// or https://)\n");
        return 1;
    }
    const char *slash = strchr(p, '/');
    const char *path = slash ? slash : "/";
    usize auth_len = slash ? (usize)(slash - p) : strlen(p);
    if (auth_len == 0 || auth_len >= 256)
    {
        fprintf(stderr, "fetch: invalid host in URL\n");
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
            fprintf(stderr, "fetch: invalid hostname\n");
            return 1;
        }
        memcpy(host, authority, hlen);
        host[hlen] = '\0';
        long parsed_port = strtol(colon + 1, NULL, 10);
        if (parsed_port <= 0 || parsed_port > 65535)
        {
            fprintf(stderr, "fetch: invalid port '%s'\n", colon + 1);
            return 1;
        }
        port = (u16)parsed_port;
    }
    else
        snprintf(host, sizeof(host), "%s", authority);
    int sock = tcp_connect_host(host, port);
    if (sock < 0)
    {
        fprintf(stderr, "fetch: failed to connect to %s:%u\n", host, (u32)port);
        return 1;
    }
    tls_ctx *tls = NULL;
    if (is_tls)
    {
        tls = tls_connect_ex(sock, host, TRIESTA_DEFAULT_CA_BUNDLE, should_verify ? 1 : 0);
        if (!tls)
        {
            fprintf(stderr, "fetch: TLS connection/verification failed for %s\n", host);
            close(sock);
            return 1;
        }
    }
    char req[1024];
    int req_len = snprintf(req, sizeof(req), "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: TriestaOS-fetch/2.0\r\nConnection: close\r\n\r\n", path, authority);
    if (req_len <= 0 || (usize)req_len >= sizeof(req))
    {
        fprintf(stderr, "fetch: HTTP request too large\n");
        if (tls)
            tls_close(tls);
        close(sock);
        return 1;
    }
    i64 sent = is_tls ? tls_send(tls, req, (usize)req_len) : send(sock, req, (usize)req_len, 0);
    if (sent < 0)
    {
        fprintf(stderr, "fetch: failed to send request\n");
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