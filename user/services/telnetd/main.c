// main.c
// last updated: 01/12/2026
#include "telnetd.h"
int main(int argc, char **argv)
{
    int port = TELNET_DEFAULT_PORT;
    if (argc > 1)
    {
        if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "/?") == 0)
        {
            printf("Usage: telnetd [port]\n");
            printf("TriestaOS Remote Terminal Daemon (RFC 854)\n");
            return 0;
        }
        int parsed_port = atoi(argv[1]);
        if (parsed_port > 0 && parsed_port <= 65535)
            port = parsed_port;
    }
    // run with root credentials so auth can read password hashes
    setuser(0, "root");
    pledge("stdio rpath wpath inet unix proc config", NULL);
    return telnet__server_run(port);
}

// end