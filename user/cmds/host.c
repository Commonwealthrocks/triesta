// host.c
// last updated: 17/11/2026
#include <netdb.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <triesta_types.h>
int main(int argc, char **argv)
{
    if (argc < 2 || strcmp(argv[1], "/?") == 0 || strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)
    {
        printf("Usage: host <domain>\n");
        printf("resolve a domain name to an IPv4 network address.\n\n");
        return (argc < 2) ? 1 : 0;
    }
    struct hostent *host = gethostbyname(argv[1]);
    if (!host)
    {
        printf("host: %s: host not found\n\n", argv[1]);
        return 1;
    }
    u32 ip = *(u32 *)host->h_addr;
    printf("%s has address %u.%u.%u.%u\n", argv[1], ip & 0xFF, (ip >> 8) & 0xFF, (ip >> 16) & 0xFF, (ip >> 24) & 0xFF);
    return 0;
}

// end