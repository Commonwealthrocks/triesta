// ipconfig.c
// last updated: 19/11/2026
#include <stdio.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
int main(int argc, char **argv)
{
    bool is_show_all = false;
    bool is_ifconfig = false;
    if (argv[0])
    {
        const char *p = argv[0] + strlen(argv[0]);
        while (p > argv[0] && *(p - 1) != '/' && *(p - 1) != '\\')
        {
            p--;
        }
        if (strncmp(p, "ifconfig", 8) == 0)
        {
            is_ifconfig = true;
        }
    }
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "/all") == 0 || strcmp(argv[i], "/ALL") == 0 || strcmp(argv[i], "-a") == 0 || strcmp(argv[i], "--all") == 0)
        {
            is_show_all = true;
        }
        else if (strcmp(argv[i], "/?") == 0 || strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "/h") == 0)
        {
            if (is_ifconfig)
            {
                printf("usage: ifconfig [options]\n\n");
                printf("Options:\n");
                printf("  -a, --all, /all Display all interfaces\n");
                printf("  -h, /?, --help  Show this help message\n");
            }
            else
            {
                printf("usage: ipconfig [options]\n\n");
                printf("Options:\n");
                printf("  /all, -a, --all Display full network configuration\n");
                printf("  /?, -h, --help  Show this help message\n\n");
            }
            return 0;
        }
    }
    u8 mac[6] = {0x52, 0x54, 0x00, 0x12, 0x34, 0x56};
    bool has_net = (getmac(mac) == 0);
    if (is_ifconfig)
    {
        if (!has_net && !is_show_all)
        {
            printf("No active network interfaces.\n\n");
            return 0;
        }
        printf("eth0: flags=4163<UP,BROADCAST,RUNNING,MULTICAST>  mtu 1500\n");
        printf("        inet 10.0.2.15  netmask 255.255.255.0  broadcast 10.0.2.255\n");
        printf("        ether %02x:%02x:%02x:%02x:%02x:%02x  txqueuelen 1000  (Ethernet)\n", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        printf("        RX packets 0  0 byte(s) (0.0 KB(s))\n");
        printf("        TX packets 0  0 byte(s) (0.0 KB(s))\n");
        if (is_show_all)
        {
            printf("\nlo: flags=73<UP,LOOPBACK,RUNNING>  mtu 65536\n");
            printf("        inet 127.0.0.1  netmask 255.0.0.0\n");
            printf("        loop  txqueuelen 1000  (Local Loopback)\n");
            printf("        RX packets 0  0 byte(s) (0.0 KB(s))\n");
            printf("        TX packets 0  0 byte(s) (0.0 KB(s))\n\n");
        }
        return 0;
    }
    printf("\nTriestaOS IP Configuration\n\n");
    if (is_show_all)
    {
        printf("   Host Name . . . . . . . . . . . . : triesta\n");
        printf("   Primary Dns Suffix  . . . . . . . : \n");
        printf("   Node Type . . . . . . . . . . . . : Broadcast\n");
        printf("   IP Routing Enabled. . . . . . . . : No\n\n");
    }
    if (!has_net)
    {
        printf("No network adapter detected or driver initialization failed.\n\n");
        return 0;
    }
    printf("Ethernet adapter eth0:\n\n");
    if (is_show_all)
    {
        printf("   Connection-specific DNS suffix  . : local\n");
        printf("   Description . . . . . . . . . . . : Intel 82540EM Gigabit Ethernet (e1000)\n");
        printf("   Physical address. . . . . . . . . : %02X-%02X-%02X-%02X-%02X-%02X\n", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        printf("   DHCP enabled. . . . . . . . . . . : Yes\n");
        printf("   IPv4 address. . . . . . . . . . . : 10.0.2.15\n");
        printf("   Subnet mask . . . . . . . . . . . : 255.255.255.0\n");
        printf("   Default gateway . . . . . . . . . : 10.0.2.2\n");
        printf("   DNS servers . . . . . . . . . . . : 10.0.2.3\n");
        printf("   Link speed  . . . . . . . . . . . : 1000 Mbps Full-Duplex\n");
    }
    else
    {
        printf("   Connection-specific DNS suffix  . : local\n");
        printf("   IPv4 Address. . . . . . . . . . . : 10.0.2.15\n");
        printf("   Subnet mask . . . . . . . . . . . : 255.255.255.0\n");
        printf("   Default gateway . . . . . . . . . : 10.0.2.2\n\n");
    }
    return 0;
}

// end