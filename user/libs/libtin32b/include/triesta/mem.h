// mem.h
// last updated: 20/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
#define TIN_PROT_NONE 0U
#define TIN_PROT_READ (1U << 0)
#define TIN_PROT_WRITE (1U << 1)
#define TIN_PROT_EXEC (1U << 2)
#define TIN_MEM_PRIVATE (1U << 0)
#define TIN_MEM_SHARED (1U << 1)
    tin_status tin_mem_map(usize len, u32 prot, u32 flags, tin_handle shm_h, u64 off, void **out_addr);
    tin_status tin_mem_unmap(void *addr, usize len);
    tin_status tin_mem_protect(void *addr, usize len, u32 prot);
    tin_status tin_shm_create(usize len, tin_handle *out_h);
    tin_status tin_shm_seal(tin_handle shm_h);
#ifdef __cplusplus
}
#endif

// end
