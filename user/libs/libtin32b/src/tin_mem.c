// tin_mem.c
// last updated: 20/11/2026
#include <triesta/mem.h>
#include <triesta/raw.h>
#include "tin_abi_req.h"
tin_status tin_mem_map(usize len, u32 prot, u32 flags, tin_handle shm_h, u64 off, void **out_addr)
{
    if (!out_addr)
        return -err_fault;
    *out_addr = (void *)0;
    struct tin_mem_map_req req;
    req.size_ = sizeof(req);
    req.len_ = (u64)len;
    req.prot_ = prot;
    req.flags_ = flags;
    req.shm_h_ = shm_h;
    req.off_ = off;
    req.out_addr_ = out_addr;
    return (tin_status)tin_raw_call1(SYS_TIN_MEM_MAP, (i64)&req);
}
tin_status tin_mem_unmap(void *addr, usize len)
{
    return (tin_status)tin_raw_call2(SYS_TIN_MEM_UNMAP, (i64)addr, (i64)len);
}
tin_status tin_mem_protect(void *addr, usize len, u32 prot)
{
    return (tin_status)tin_raw_call3(SYS_TIN_MEM_PROTECT, (i64)addr, (i64)len, (i64)prot);
}
tin_status tin_shm_create(usize len, tin_handle *out_h)
{
    if (!out_h)
        return -err_fault;
    *out_h = TIN_HANDLE_INVALID;
    return (tin_status)tin_raw_call2(SYS_TIN_SHM_CREATE, (i64)len, (i64)out_h);
}
tin_status tin_shm_seal(tin_handle shm_h)
{
    return (tin_status)tin_raw_call1(SYS_TIN_SHM_SEAL, (i64)shm_h);
}

// end
