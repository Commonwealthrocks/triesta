// server.c
// last updated: 26/12/2026
#include "telnetd.h"
#include <sys/wait.h>
int telnet__server_run(int port)
{
    int listen_sock = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_sock < 0)
    {
        printf("telnetd: failed to create TCP socket\n");
        return 1;
    }
    fcntl(listen_sock, F_SETFD, FD_CLOEXEC);
    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = 0;
    server_addr.sin_port = htons((u16)port);
    if (bind(listen_sock, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0)
    {
        printf("telnetd: failed to bind to port %d\n", port);
        close(listen_sock);
        return 1;
    }
    if (listen(listen_sock, 32) < 0)
    {
        printf("telnetd: listen failed on port %d\n", port);
        close(listen_sock);
        return 1;
    }
    printf("telnetd: service active, listening on port %d\n", port);
    int active_workers = 0;
    for (;;)
    {
        int wst = 0;
        while (waitpid(-1, &wst, WNOHANG) > 0)
        {
            if (active_workers > 0)
                active_workers--;
        }
        struct sockaddr_in client_addr;
        socklen_t client_len = sizeof(client_addr);
        memset(&client_addr, 0, sizeof(client_addr));
        int client_sock = accept(listen_sock, (struct sockaddr *)&client_addr, &client_len);
        if (client_sock < 0)
        {
            usleep(100000);
            continue;
        }
        fcntl(client_sock, F_SETFD, FD_CLOEXEC);
        while (waitpid(-1, &wst, WNOHANG) > 0)
        {
            if (active_workers > 0)
                active_workers--;
        }
        if (active_workers >= TELNET_MAX_CLIENTS)
        {
            telnet__send_str(client_sock, "Too many active sessions.\r\n");
            close(client_sock);
            continue;
        }
        int worker_pid = fork();
        if (worker_pid < 0)
        {
            close(client_sock);
            usleep(50000);
            continue;
        }
        if (worker_pid > 0)
        {
            active_workers++;
            close(client_sock);
            continue;
        }
        close(listen_sock);
        u32 ip = client_addr.sin_addr.s_addr;
        u16 cport = ntohs(client_addr.sin_port);
        printf("telnetd: connection from %d.%d.%d.%d:%d\n", ip & 0xFF, (ip >> 8) & 0xFF, (ip >> 16) & 0xFF, (ip >> 24) & 0xFF, cport);
        telnet__init_session(client_sock);
        char username[64] = {0};
        int uid = -1;
        bool is_authed = false;
        for (int attempt = 0; attempt < 3; attempt++)
        {
            int ar = telnet__auth(client_sock, username, sizeof(username), &uid);
            if (ar == 0)
            {
                is_authed = true;
                break;
            }
            if (ar == -err_io || ar == -err_timedout)
                break;
        }
        if (is_authed)
        {
            printf("telnetd: user '%s' (UID %d) authenticated from "
                   "%d.%d.%d.%d\n",
                   username, uid, ip & 0xFF, (ip >> 8) & 0xFF, (ip >> 16) & 0xFF, (ip >> 24) & 0xFF);
            telnet__run_session(client_sock, username, uid);
            printf("telnetd: session for '%s' closed\n", username);
        }
        else
        {
            telnet__send_str(client_sock, "Access denied. Disconnecting.\r\n");
            printf("telnetd: authentication failed for client "
                   "%d.%d.%d.%d\n",
                   ip & 0xFF, (ip >> 8) & 0xFF, (ip >> 16) & 0xFF, (ip >> 24) & 0xFF);
        }
        close(client_sock);
        _exit(0);
    }
    close(listen_sock);
    return 0;
}

// end