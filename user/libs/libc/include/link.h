// link.h
// last updated: 17/11/2026
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <elf.h>
struct dl_phdr_info
{
    Elf64_Addr dlpi_addr;
    const char *dlpi_name;
    const Elf64_Phdr *dlpi_phdr;
    Elf64_Half dlpi_phnum;
    unsigned long long dlpi_adds;
    unsigned long long dlpi_subs;
    size_t dlpi_tls_modid;
    void *dlpi_tls_data;
};
#ifdef __cplusplus
extern "C"
{
#endif
    int dl_iterate_phdr(int (*callback)(struct dl_phdr_info *info, size_t size, void *data), void *data);
#ifdef __cplusplus
}
#endif

// end