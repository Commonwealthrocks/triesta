// triesta.c
// last updated: 24/11/2026
#include <netdb.h>
#include <sys/socket.h>
#include <triesta.h>
#include <triesta_types.h>
int tin_file_read_all(const char *path, void **out_buf, size_t *out_size)
{
    if (!path || !out_buf || !out_size)
        return -1;
    *out_buf = NULL;
    *out_size = 0;
    struct stat st;
    if (stat(path, &st) != 0)
        return -1;
    usize sz = (usize)st.st_size;
    int fd = open(path, 0);
    if (fd < 0)
        return -1;
    char *buf = malloc(sz + 1);
    if (!buf)
    {
        close(fd);
        return -1;
    }
    usize total = 0;
    while (total < sz)
    {
        int r = read(fd, buf + total, (int)(sz - total));
        if (r <= 0)
            break;
        total += (usize)r;
    }
    buf[total] = '\0';
    close(fd);
    *out_buf = buf;
    *out_size = (size_t)total;
    return 0;
}
int tin_file_write_all(const char *path, const void *data, size_t size)
{
    if (!path || (!data && size > 0))
        return -1;
    int fd = open(path, 0x0001 | 0x0040 | 0x0200, 0644);
    if (fd < 0)
        return -1;
    usize written = 0;
    const char *p = (const char *)data;
    while (written < size)
    {
        int w = write(fd, p + written, (int)(size - written));
        if (w <= 0)
            break;
        written += (usize)w;
    }
    close(fd);
    return (written == size) ? 0 : -1;
}
int tin_file_append(const char *path, const void *data, size_t size)
{
    if (!path || (!data && size > 0))
        return -1;
    int fd = open(path, 0x0001 | 0x0040 | 0x0400, 0644);
    if (fd < 0)
        return -1;
    usize written = 0;
    const char *p = (const char *)data;
    while (written < size)
    {
        int w = write(fd, p + written, (int)(size - written));
        if (w <= 0)
            break;
        written += (usize)w;
    }
    close(fd);
    return (written == size) ? 0 : -1;
}
int tin_legacy_path_resolve(const char *in_path, char *out_canonical, size_t max_len)
{
    if (!in_path || !out_canonical || max_len < 2)
        return -1;
    char temp[256];
    usize i = 0;
    usize o = 0;
    char drv_id[12] = {0};
    if (((in_path[0] >= 'a' && in_path[0] <= 'z') || (in_path[0] >= 'A' && in_path[0] <= 'Z')) && in_path[1] == ':')
    {
        char d = (in_path[0] >= 'A' && in_path[0] <= 'Z') ? (char)(in_path[0] + 32) : in_path[0];
        if (d != 'c')
        {
            drv_id[0] = d;
            drv_id[1] = '\0';
        }
        i = 2;
    }
    else if (in_path[0] == '_' && in_path[1] >= '2' && in_path[1] <= '9')
    {
        usize k = 1;
        while (in_path[k] >= '0' && in_path[k] <= '9' && k < 8)
            k++;
        if (((in_path[k] >= 'a' && in_path[k] <= 'z') || (in_path[k] >= 'A' && in_path[k] <= 'Z')) && in_path[k + 1] == ':')
        {
            for (usize j = 0; j < k; j++)
                drv_id[j] = in_path[j];
            drv_id[k] = (in_path[k] >= 'A' && in_path[k] <= 'Z') ? (char)(in_path[k] + 32) : in_path[k];
            drv_id[k + 1] = '\0';
            i = k + 2;
        }
    }
    if (drv_id[0])
    {
        int n = snprintf(temp, sizeof(temp), "/System/Drives/%s", drv_id);
        if (n > 0 && (usize)n < sizeof(temp))
            o = (usize)n;
        if (in_path[i] != '/' && in_path[i] != '\\' && o < sizeof(temp) - 1)
            temp[o++] = '/';
    }
    while (in_path[i] && o < sizeof(temp) - 1)
    {
        char c = in_path[i++];
        if (c == '\\')
            c = '/';
        if (c == '/' && o > 0 && temp[o - 1] == '/')
            continue;
        temp[o++] = c;
    }
    temp[o] = '\0';
    if (temp[0] == '/')
    {
        strncpy(out_canonical, temp, max_len - 1);
        out_canonical[max_len - 1] = '\0';
        return 0;
    }
    char cwd[256] = {0};
    getcwd(cwd, sizeof(cwd));
    if (!cwd[0])
        strcpy(cwd, "/");
    usize cwd_len = strlen(cwd);
    if (cwd[cwd_len - 1] == '/')
        snprintf(out_canonical, max_len, "%s%s", cwd, temp);
    else
        snprintf(out_canonical, max_len, "%s/%s", cwd, temp);
    return 0;
}
int tin_sandbox_apply(int profile_id, const char **allowed_paths, int path_count)
{
    if (allowed_paths && path_count > 0)
    {
        for (int i = 0; i < path_count; i++)
        {
            if (allowed_paths[i])
                unveil(allowed_paths[i], "rwcx");
        }
        unveil(NULL, NULL);
    }
    switch (profile_id)
    {
    case TIN_PROFILE_ISOLATED:
        return pledge("stdio", NULL);
    case TIN_PROFILE_TEXT_PROCESSOR:
        return pledge("stdio rpath", NULL);
    case TIN_PROFILE_FILE_EDITOR:
        return pledge("stdio rpath wpath cpath", NULL);
    case TIN_PROFILE_NETWORK_CLIENT:
        return pledge("stdio rpath inet unix", NULL);
    case TIN_PROFILE_NETWORK_SERVER:
        return pledge("stdio rpath inet unix proc", NULL);
    default:
        return pledge("stdio rpath wpath cpath inet unix proc config", NULL);
    }
}
int tin_tcp_connect_stream(const char *host_or_ip, u16 port)
{
    if (!host_or_ip)
        return -1;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    u32 ip = 0;
    if (tin_net_dns_resolve(host_or_ip, &ip) == 0 && ip != 0)
        sa.sin_addr.s_addr = htonl(ip);
    else
        sa.sin_addr.s_addr = inet_addr(host_or_ip);
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0)
        return -1;
    if (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0)
    {
        close(s);
        return -1;
    }
    return s;
}
int tin_tcp_send_all(int fd, const void *buf, size_t len)
{
    if (fd < 0 || (!buf && len > 0))
        return -1;
    const char *p = (const char *)buf;
    usize total = 0;
    while (total < len)
    {
        int sent = write(fd, p + total, (int)(len - total));
        if (sent <= 0)
            break;
        total += (usize)sent;
    }
    return (total == len) ? 0 : -1;
}

// end