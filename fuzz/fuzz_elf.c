// fuzz_elf.c
// last updated: 16/12/2026
#include "fuzz_common.h"
#include "exec/elf_internal.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#define FUZZ_ELF_PAGES 8
#define FUZZ_ELF_BASE (ELF_USER_VADDR_MIN + 0x10000ULL)
#define FUZZ_ELF_SIZE (FUZZ_ELF_PAGES * 4096ULL)
static uint8_t fz_elf_mem__[FUZZ_ELF_SIZE] __attribute__((aligned(4096)));
static u64 fz_elf_ptes__[FUZZ_ELF_PAGES];
u64 *vmm__fetch_pte(u64 *pml4, u64 vaddr)
{
    (void)pml4;
    if (vaddr < FUZZ_ELF_BASE || vaddr >= FUZZ_ELF_BASE + FUZZ_ELF_SIZE)
        return NULL;
    size_t pg = (size_t)((vaddr - FUZZ_ELF_BASE) >> 12);
    fz_elf_ptes__[pg] = ((u64)(uintptr_t)(fz_elf_mem__ + pg * 4096ULL) & PTE_ADDR_MASK) | PAGE_PRESENT | PAGE_USER | PAGE_WRITE | PAGE_SHARED;
    return &fz_elf_ptes__[pg];
}
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    fz_tick("fuzz_elf", size);
    if (size < 64)
        return 0;
    memset(fz_elf_mem__, 0, sizeof(fz_elf_mem__));
    size_t copy_len = (size > sizeof(fz_elf_mem__)) ? sizeof(fz_elf_mem__) : size;
    memcpy(fz_elf_mem__, data, copy_len);
    u64 dummy_pml4 = 1;
    struct loaded_shared_lib lib;
    memset(&lib, 0, sizeof(lib));
    lib.base_vaddr_ = FUZZ_ELF_BASE;
    lib.end_vaddr_ = FUZZ_ELF_BASE + FUZZ_ELF_SIZE;
    u64 needed_offsets[32];
    int num_needed = 0;
    bool has_textrel = false;
    int num_dyn = (int)(copy_len / sizeof(struct elf64_dyn));
    if (num_dyn > 64)
        num_dyn = 64;
    elf__parse_dyn_entries((const struct elf64_dyn *)fz_elf_mem__, num_dyn, &lib, needed_offsets, &num_needed, &has_textrel);
    u64 sym_off = (u64)data[0] * 16ULL;
    u64 str_off = (u64)data[1] * 16ULL;
    u64 hash_off = (u64)data[2] * 16ULL;
    u64 gnu_off = (u64)data[3] * 16ULL;
    u64 rela_off = (u64)data[4] * 16ULL;
    u64 syment = (data[5] & 1U) ? sizeof(struct elf64_sym) : (u64)data[6];
    u64 strsz = (u64)data[7] * 32ULL;
    u64 relasz = (u64)data[8] * 24ULL;
    u64 relaent = (data[9] & 1U) ? sizeof(struct elf64_rela) : (u64)data[10];
    u64 sym_cnt = elf__fetch_sym_count(&dummy_pml4, NULL, 0, FUZZ_ELF_BASE, hash_off, gnu_off);
    if (sym_cnt > 128ULL)
        sym_cnt = 128ULL;
    struct dyn_sym_cache cache;
    memset(&cache, 0, sizeof(cache));
    elf__mk_dynsym_cache(&dummy_pml4, NULL, 0, FUZZ_ELF_BASE, sym_off, syment, str_off, strsz, hash_off, gnu_off, sym_cnt, &cache);
    const struct dyn_sym_cache *caches[1] = {&cache};
    elf__apply_rela_table(&dummy_pml4, FUZZ_ELF_BASE, FUZZ_ELF_BASE + FUZZ_ELF_SIZE, 0ULL, rela_off, relasz, relaent, FUZZ_ELF_BASE + sym_off, syment, FUZZ_ELF_BASE + str_off, strsz, &cache, fz_elf_mem__ + (rela_off % 4096ULL), 4096ULL, &lib, caches, 1, "fuzz");
    struct elf_init_fini_info initfini;
    memset(&initfini, 0, sizeof(initfini));
    elf__fetch_obj_init(&dummy_pml4, FUZZ_ELF_BASE, lib.dt_init_, lib.dt_init_array_, lib.dt_init_arraysz_, &initfini);
    elf__fetch_obj_fini(&dummy_pml4, FUZZ_ELF_BASE, lib.dt_fini_, lib.dt_fini_array_, lib.dt_fini_arraysz_, &initfini);
    mfree_dynsym_cache(&cache);
    return 0;
}

// end
