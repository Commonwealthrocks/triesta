// triesta.c
// last updated: 27/11/2026
#include "uv.h"
#include "internal.h"
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
void uv_loadavg(double avg[3])
{
    avg[0] = 0.0;
    avg[1] = 0.0;
    avg[2] = 0.0;
}
int uv_exepath(char *buffer, size_t *size)
{
    if (!buffer || !size || *size == 0)
        return UV_EINVAL;
    const char *prog = getprogname();
    char resolved[PATH_MAX];
    const char *src = prog ? prog : "/System/Commands/cmake";
    if (strchr(src, '/') && realpath(src, resolved))
        src = resolved;
    size_t len = strlen(src);
    if (len >= *size)
        len = *size - 1;
    memcpy(buffer, src, len);
    buffer[len] = '\0';
    *size = len;
    return 0;
}
uint64_t uv_get_total_memory(void)
{
    unsigned int info[3] = {0, 0, 0};
    sysinfo(info);
    return (uint64_t)info[1] * 1024ULL * 1024ULL;
}
uint64_t uv_get_free_memory(void)
{
    unsigned int info[3] = {0, 0, 0};
    sysinfo(info);
    return (uint64_t)info[2] * 1024ULL * 1024ULL;
}
uint64_t uv_get_constrained_memory(void)
{
    return uv__get_rlimit_max_memory();
}
uint64_t uv_get_available_memory(void)
{
    return uv_get_free_memory();
}
int uv_resident_set_memory(size_t *rss)
{
    if (!rss)
        return UV_EINVAL;
    *rss = 0;
    return 0;
}
int uv_uptime(double *uptime_out)
{
    if (!uptime_out)
        return UV_EINVAL;
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return UV__ERR(errno);
    *uptime_out = (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
    return 0;
}
int uv_cpu_info(uv_cpu_info_t **cpu_infos, int *count)
{
    if (!cpu_infos || !count)
        return UV_EINVAL;
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    int ncpu = (n > 0 && n < 1024) ? (int)n : 1;
    *cpu_infos = uv__calloc((size_t)ncpu, sizeof(**cpu_infos));
    if (!*cpu_infos)
        return UV_ENOMEM;
    for (int i = 0; i < ncpu; i++)
    {
        (*cpu_infos)[i].model = uv__strdup("x86_64");
        (*cpu_infos)[i].speed = 1000;
    }
    *count = ncpu;
    return 0;
}
int uv_interface_addresses(uv_interface_address_t **addresses, int *count)
{
    if (!addresses || !count)
        return UV_EINVAL;
    *addresses = NULL;
    *count = 0;
    return 0;
}

// end