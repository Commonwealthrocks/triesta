// elf_dyn_sym.c
// last updated: 27/12/2026
#include "elf_internal.h"
#include "mm/heap.h"
#include "core/serial.h"
#include "dlib/string.h"
static bool elf_dyn_verbose__ = false;
void elf__log(const char *msg, const char *arg, u64 val)
{
    serial__puts("elf_dyn: ");
    serial__puts(msg);
    if (arg)
        serial__puts(arg);
    if (val)
    {
        serial__puts(" (");
        serial__put_hex(val);
        serial__puts(")");
    }
    serial__puts("\n");
}
void elf__dbg(const char *msg, const char *arg, u64 val)
{
    if (!elf_dyn_verbose__)
        return;
    elf__log(msg, arg, val);
}
int elf__read_vmm_virt(u64 *pml4, u64 vaddr, void *out_dst, u64 len)
{
    if (!is_elf_user_range_valid(vaddr, len))
        return -err_fault;
    u8 *d = (u8 *)out_dst;
    while (len > 0)
    {
        u64 page_off = vaddr & 0xFFFULL;
        u64 chunk = 4096ULL - page_off;
        if (chunk > len)
            chunk = len;
        u64 *pte = vmm__fetch_pte(pml4, vaddr);
        if (!pte || !(*pte & PAGE_PRESENT) || !(*pte & PAGE_USER))
            return -err_fault;
        u64 phys = *pte & PTE_ADDR_MASK;
        memcpy(d, (const u8 *)(phys + page_off), chunk);
        d += chunk;
        vaddr += chunk;
        len -= chunk;
    }
    return 0;
}
int elf__write_vmm_virt(u64 *pml4, u64 vaddr, const void *src, u64 len)
{
    if (!is_elf_user_range_valid(vaddr, len))
        return -err_fault;
    const u8 *s = (const u8 *)src;
    while (len > 0)
    {
        u64 page_off = vaddr & 0xFFFULL;
        u64 chunk = 4096ULL - page_off;
        if (chunk > len)
            chunk = len;
        u64 *pte = vmm__fetch_pte(pml4, vaddr);
        if (!pte || !(*pte & PAGE_PRESENT) || !(*pte & PAGE_USER))
            return -err_fault;
        if (!(*pte & PAGE_WRITE) && !(*pte & PAGE_COW))
            return -err_acces;
        u64 phys = *pte & PTE_ADDR_MASK;
        if (!(*pte & PAGE_SHARED) && (*pte & PAGE_COW))
        {
            void *new_page = pmm__malloc_page_raw();
            if (!new_page)
                return -err_nomem;
            memcpy(new_page, (const void *)phys, 4096);
            pmm__dec_ref(phys);
            u64 keep = (*pte & ~(PTE_ADDR_MASK | PAGE_COW)) | PAGE_WRITE;
            *pte = ((u64)new_page & PTE_ADDR_MASK) | keep;
            phys = (u64)new_page;
            __asm__ __volatile__("invlpg (%0)" : : "r"(vaddr & ~0xFFFULL) : "memory");
        }
        memcpy((u8 *)(phys + page_off), s, chunk);
        s += chunk;
        vaddr += chunk;
        len -= chunk;
    }
    return 0;
}
void elf__fetch_user_dyn_str(u64 *pml4, u64 strtab_vaddr, u64 strsz, u64 offset, char *out_buf, int buf_size)
{
    if (!out_buf || buf_size <= 0)
        return;
    out_buf[0] = '\0';
    if (!strtab_vaddr || (strsz && offset >= strsz))
        return;
    if (offset > ELF_USER_VADDR_MAX - strtab_vaddr)
        return;
    if (!is_elf_user_range_valid(strtab_vaddr + offset, 1))
        return;
    int max_c = buf_size - 1;
    if (strsz && offset + (u64)max_c > strsz)
        max_c = (int)(strsz - offset);
    int c = 0;
    while (c < max_c)
    {
        u64 addr = strtab_vaddr + offset + (u64)c;
        if (addr >= ELF_USER_VADDR_MAX)
            break;
        u64 page_rem = 4096ULL - (addr & 0xFFFULL);
        int want = max_c - c;
        if ((u64)want > page_rem)
            want = (int)page_rem;
        if (want > 64)
            want = 64;
        u64 *pte = vmm__fetch_pte(pml4, addr);
        if (!pte || !(*pte & PAGE_PRESENT) || !(*pte & PAGE_USER))
            break;
        const char *src = (const char *)((*pte & PTE_ADDR_MASK) + (addr & 0xFFFULL));
        for (int k = 0; k < want; k++)
        {
            char ch = src[k];
            if (ch == '\0')
            {
                out_buf[c] = '\0';
                return;
            }
            out_buf[c++] = ch;
        }
    }
    out_buf[c] = '\0';
}
const struct cached_lib_page *elf__grp_cached_page(const struct cached_lib_page *pages, int num_pages, u64 page_rel)
{
    int lo = 0;
    int hi = num_pages - 1;
    while (lo <= hi)
    {
        int mid = lo + ((hi - lo) >> 1);
        u64 mv = pages[mid].rel_vaddr_;
        if (mv == page_rel)
            return &pages[mid];
        if (mv < page_rel)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return 0;
}
int elf__read_cached_pages(const struct cached_lib_page *pages, int num_pages, u64 rel_vaddr, void *out_dst, u64 len)
{
    u8 *d = (u8 *)out_dst;
    while (len > 0)
    {
        u64 page_rel = rel_vaddr & ~0xFFFULL;
        u64 page_off = rel_vaddr & 0xFFFULL;
        u64 chunk = 4096ULL - page_off;
        if (chunk > len)
            chunk = len;
        const struct cached_lib_page *cp = elf__grp_cached_page(pages, num_pages, page_rel);
        if (!cp)
            return -err_noent;
        const u8 *base_ptr = 0;
        if (!(cp->flags_ & PAGE_WRITE) && cp->ro_phys_)
            base_ptr = (const u8 *)cp->ro_phys_;
        else if (cp->rw_phys_)
            base_ptr = (const u8 *)cp->rw_phys_;
        if (base_ptr)
            memcpy(d, base_ptr + page_off, chunk);
        else
            memset(d, 0, chunk);
        d += chunk;
        rel_vaddr += chunk;
        len -= chunk;
    }
    return 0;
}
static int read_obj_mem(u64 *pml4, const struct cached_lib_page *pages, int num_pages, u64 base_vaddr, u64 rel_vaddr, void *out_dst, u64 len)
{
    if (pages)
        return elf__read_cached_pages(pages, num_pages, rel_vaddr, out_dst, len);
    if (base_vaddr > ELF_USER_VADDR_MAX || rel_vaddr > ELF_USER_VADDR_MAX - base_vaddr)
        return -err_fault;
    return elf__read_vmm_virt(pml4, base_vaddr + rel_vaddr, out_dst, len);
}
u64 elf__fetch_sym_count(u64 *pml4, const struct cached_lib_page *pages, int num_pages, u64 base, u64 dt_hash, u64 dt_gnu_hash)
{
    if (dt_hash)
    {
        u32 hash_hdr[2] = {0, 0};
        if (read_obj_mem(pml4, pages, num_pages, base, dt_hash, hash_hdr, sizeof(hash_hdr)) == 0)
        {
            if (hash_hdr[1] > 0 && hash_hdr[1] <= ELF_SCAN_LIMIT)
                return (u64)hash_hdr[1];
        }
    }
    if (dt_gnu_hash)
    {
        u32 gh[4] = {0, 0, 0, 0};
        if (read_obj_mem(pml4, pages, num_pages, base, dt_gnu_hash, gh, sizeof(gh)) == 0)
        {
            u32 nbuckets = gh[0];
            u32 symoffset = gh[1];
            u32 bloom_size = gh[2];
            if (nbuckets > 0 && nbuckets <= ELF_SCAN_LIMIT && bloom_size <= ELF_SCAN_LIMIT)
            {
                u64 bloom_bytes = 16ULL + ((u64)bloom_size * 8ULL);
                if (dt_gnu_hash > ~0ULL - bloom_bytes)
                    return 0;
                u64 buckets_rel = dt_gnu_hash + bloom_bytes;
                u64 buckets_bytes = (u64)nbuckets * 4ULL;
                if (buckets_rel > ~0ULL - buckets_bytes)
                    return 0;
                u32 max_sym = 0;
                u32 *buckets = (u32 *)malloc_kern(buckets_bytes);
                if (buckets)
                {
                    if (read_obj_mem(pml4, pages, num_pages, base, buckets_rel, buckets, buckets_bytes) == 0)
                    {
                        for (u32 b = 0; b < nbuckets; b++)
                        {
                            if (buckets[b] > max_sym)
                                max_sym = buckets[b];
                        }
                    }
                    mfree_kern(buckets);
                }
                else
                {
                    for (u32 b = 0; b < nbuckets; b++)
                    {
                        u32 val = 0;
                        if (read_obj_mem(pml4, pages, num_pages, base, buckets_rel + ((u64)b * 4ULL), &val, 4) != 0)
                        {
                            max_sym = 0;
                            break;
                        }
                        if (val > max_sym)
                            max_sym = val;
                    }
                }
                if (max_sym >= symoffset)
                {
                    u64 chains_rel = buckets_rel + buckets_bytes;
                    for (u32 steps = 0; steps < ELF_SCAN_LIMIT; steps++)
                    {
                        u64 chain_off = (u64)(max_sym - symoffset) * 4ULL;
                        if (chains_rel > ~0ULL - chain_off)
                            break;
                        u32 cval = 0;
                        if (read_obj_mem(pml4, pages, num_pages, base, chains_rel + chain_off, &cval, 4) != 0)
                            break;
                        if (cval & 1U)
                            return (u64)max_sym + 1ULL;
                        if (max_sym == 0xFFFFFFFFU)
                            break;
                        max_sym++;
                    }
                }
                else
                {
                    return (u64)symoffset;
                }
            }
        }
    }
    return 0;
}
void mfree_dynsym_cache(struct dyn_sym_cache *cache)
{
    if (!cache)
        return;
    if (cache->syms_)
        mfree_kern(cache->syms_);
    if (cache->strtab_)
        mfree_kern(cache->strtab_);
    if (cache->gnu_hash_)
        mfree_kern(cache->gnu_hash_);
    if (cache->sysv_hash_)
        mfree_kern(cache->sysv_hash_);
    memset(cache, 0, sizeof(*cache));
}
void elf__mk_dynsym_cache(u64 *pml4, const struct cached_lib_page *pages, int num_pages, u64 base_vaddr, u64 dt_symtab, u64 dt_syment, u64 dt_strtab, u64 dt_strsz, u64 dt_hash, u64 dt_gnu_hash, u64 sym_count, struct dyn_sym_cache *out_cache)
{
    memset(out_cache, 0, sizeof(*out_cache));
    u64 syment = dt_syment ? dt_syment : sizeof(struct elf64_sym);
    out_cache->syment_ = syment;
    if (dt_strtab && dt_strsz > 0 && dt_strsz <= MAX_CACHED_LIB_META)
    {
        out_cache->strtab_ = (char *)malloc_kern(dt_strsz + 1ULL);
        if (out_cache->strtab_)
        {
            if (read_obj_mem(pml4, pages, num_pages, base_vaddr, dt_strtab, out_cache->strtab_, dt_strsz) == 0)
            {
                out_cache->strtab_[dt_strsz] = '\0';
                out_cache->strsz_ = dt_strsz;
            }
            else
            {
                mfree_kern(out_cache->strtab_);
                out_cache->strtab_ = 0;
            }
        }
    }
    if (dt_symtab && sym_count > 0 && sym_count <= ELF_SCAN_LIMIT &&
        syment == sizeof(struct elf64_sym))
    {
        u64 sym_bytes = sym_count * sizeof(struct elf64_sym);
        if (sym_bytes <= MAX_CACHED_LIB_META)
        {
            out_cache->syms_ = (struct elf64_sym *)malloc_kern(sym_bytes);
            if (out_cache->syms_)
            {
                if (read_obj_mem(pml4, pages, num_pages, base_vaddr, dt_symtab, out_cache->syms_, sym_bytes) == 0)
                {
                    out_cache->sym_count_ = sym_count;
                }
                else
                {
                    mfree_kern(out_cache->syms_);
                    out_cache->syms_ = 0;
                }
            }
        }
    }
    if (dt_gnu_hash && out_cache->syms_ && out_cache->strtab_)
    {
        u32 gh[4] = {0, 0, 0, 0};
        if (read_obj_mem(pml4, pages, num_pages, base_vaddr, dt_gnu_hash, gh, sizeof(gh)) == 0)
        {
            u32 nbuckets = gh[0];
            u32 symoffset = gh[1];
            u32 bloom_size = gh[2];
            if (nbuckets > 0 && nbuckets <= ELF_SCAN_LIMIT &&
                bloom_size > 0 && bloom_size <= ELF_SCAN_LIMIT)
            {
                u64 total_sz = 16ULL + ((u64)bloom_size * 8ULL) + ((u64)nbuckets * 4ULL);
                if (out_cache->sym_count_ > symoffset)
                    total_sz += (out_cache->sym_count_ - (u64)symoffset) * 4ULL;
                if (total_sz <= MAX_CACHED_LIB_META)
                {
                    out_cache->gnu_hash_ = (u8 *)malloc_kern(total_sz);
                    if (out_cache->gnu_hash_)
                    {
                        if (read_obj_mem(pml4, pages, num_pages, base_vaddr, dt_gnu_hash, out_cache->gnu_hash_, total_sz) == 0)
                        {
                            out_cache->gnu_hash_size_ = total_sz;
                        }
                        else
                        {
                            mfree_kern(out_cache->gnu_hash_);
                            out_cache->gnu_hash_ = 0;
                        }
                    }
                }
            }
        }
    }
    if (dt_hash && !out_cache->gnu_hash_ && out_cache->syms_ && out_cache->strtab_)
    {
        u32 sh[2] = {0, 0};
        if (read_obj_mem(pml4, pages, num_pages, base_vaddr, dt_hash, sh, sizeof(sh)) == 0)
        {
            u32 nbucket = sh[0];
            u32 nchain = sh[1];
            if (nbucket > 0 && nbucket <= ELF_SCAN_LIMIT &&
                nchain > 0 && nchain <= ELF_SCAN_LIMIT)
            {
                u64 total_sz = 8ULL + ((u64)nbucket * 4ULL) + ((u64)nchain * 4ULL);
                if (total_sz <= MAX_CACHED_LIB_META)
                {
                    out_cache->sysv_hash_ = (u8 *)malloc_kern(total_sz);
                    if (out_cache->sysv_hash_)
                    {
                        if (read_obj_mem(pml4, pages, num_pages, base_vaddr, dt_hash, out_cache->sysv_hash_, total_sz) == 0)
                        {
                            out_cache->sysv_hash_size_ = total_sz;
                        }
                        else
                        {
                            mfree_kern(out_cache->sysv_hash_);
                            out_cache->sysv_hash_ = 0;
                        }
                    }
                }
            }
        }
    }
}
static u32 elf_gnu_hash(const char *s)
{
    u32 h = 5381U;
    for (const u8 *p = (const u8 *)s; *p; p++)
        h = (h << 5) + h + *p;
    return h;
}
static u32 elf_sysv_hash(const char *s)
{
    u32 h = 0;
    for (const u8 *p = (const u8 *)s; *p; p++)
    {
        h = (h << 4) + *p;
        u32 g = h & 0xF0000000U;
        if (g)
            h ^= (g >> 24);
        h &= ~g;
    }
    return h;
}
static bool is_elf_match_sym_info(const struct elf64_sym *sym, const struct dyn_sym_cache *cache, u64 base_vaddr, const char *name, u64 *out_addr, u64 *out_val)
{
    if (sym->st_shndx_ == 0 || sym->st_name_ == 0 || sym->st_name_ >= cache->strsz_)
        return false;
    u8 bind = ELF64_ST_BIND(sym->st_info_);
    u8 vis = (u8)(sym->st_other_ & 0x3U);
    if (bind == 0 || vis >= 2)
        return false;
    if (strcmp(cache->strtab_ + sym->st_name_, name) != 0)
        return false;
    if (out_val)
        *out_val = sym->st_value_;
    if (out_addr)
        *out_addr = (sym->st_shndx_ == 0xFFF1U) ? sym->st_value_ : (base_vaddr + sym->st_value_);
    return true;
}
static bool is_elf_sym_in_lib(u64 *pml4, const struct loaded_shared_lib *lib, const struct dyn_sym_cache *cache, const char *name, u64 *out_addr, u64 *out_val)
{
    if (!lib || !name || !name[0])
        return false;
    if (lib->dt_symtab_ == 0 || lib->dt_strtab_ == 0)
        return false;
    if (cache && cache->syms_ && cache->strtab_ && cache->sym_count_ > 0)
    {
        if (cache->gnu_hash_ && cache->gnu_hash_size_ >= 16)
        {
            const u32 *hdr = (const u32 *)cache->gnu_hash_;
            u32 nbuckets = hdr[0];
            u32 symoffset = hdr[1];
            u32 bloom_size = hdr[2];
            u32 bloom_shift = hdr[3];
            u64 buckets_off = 16ULL + ((u64)bloom_size * 8ULL);
            u64 chains_off = buckets_off + ((u64)nbuckets * 4ULL);
            if (nbuckets > 0 && bloom_size > 0 && chains_off <= cache->gnu_hash_size_)
            {
                const u64 *bloom = (const u64 *)(cache->gnu_hash_ + 16);
                const u32 *buckets = (const u32 *)(cache->gnu_hash_ + buckets_off);
                const u32 *chains = (const u32 *)(cache->gnu_hash_ + chains_off);
                u64 chain_limit = (cache->gnu_hash_size_ - chains_off) / 4ULL;
                u32 h1 = elf_gnu_hash(name);
                u32 h2 = (bloom_shift < 32U) ? (h1 >> bloom_shift) : 0U;
                u64 word = bloom[(h1 / 64U) % bloom_size];
                u64 mask = (1ULL << (h1 & 63U)) | (1ULL << (h2 & 63U));
                if ((word & mask) != mask)
                    return false;
                u32 symidx = buckets[h1 % nbuckets];
                if (symidx < symoffset)
                    return false;
                u32 h_cmp = h1 | 1U;
                while (symidx < cache->sym_count_)
                {
                    u64 cidx = (u64)(symidx - symoffset);
                    if (cidx >= chain_limit)
                        break;
                    u32 cval = chains[cidx];
                    if ((cval | 1U) == h_cmp)
                    {
                        if (is_elf_match_sym_info(&cache->syms_[symidx], cache, lib->base_vaddr_, name, out_addr, out_val))
                            return true;
                    }
                    if (cval & 1U)
                        break;
                    symidx++;
                }
                return false;
            }
        }
        if (cache->sysv_hash_ && cache->sysv_hash_size_ >= 8)
        {
            const u32 *hdr = (const u32 *)cache->sysv_hash_;
            u32 nbucket = hdr[0];
            u32 nchain = hdr[1];
            u64 chains_off = 8ULL + ((u64)nbucket * 4ULL);
            if (nbucket > 0 && nchain > 0 &&
                chains_off + ((u64)nchain * 4ULL) <= cache->sysv_hash_size_)
            {
                const u32 *buckets = (const u32 *)(cache->sysv_hash_ + 8);
                const u32 *chains = (const u32 *)(cache->sysv_hash_ + chains_off);
                u32 idx = buckets[elf_sysv_hash(name) % nbucket];
                u32 steps = 0;
                while (idx != 0 && idx < cache->sym_count_ && idx < nchain && steps < nchain)
                {
                    if (is_elf_match_sym_info(&cache->syms_[idx], cache, lib->base_vaddr_, name, out_addr, out_val))
                        return true;
                    idx = chains[idx];
                    steps++;
                }
                return false;
            }
        }
        for (u64 i = 1; i < cache->sym_count_; i++)
        {
            if (is_elf_match_sym_info(&cache->syms_[i], cache, lib->base_vaddr_, name, out_addr, out_val))
                return true;
        }
        return false;
    }
    u64 syment = lib->dt_syment_ ? lib->dt_syment_ : sizeof(struct elf64_sym);
    if (syment != sizeof(struct elf64_sym))
        return false;
    if (lib->base_vaddr_ > ELF_USER_VADDR_MAX || lib->dt_symtab_ > ELF_USER_VADDR_MAX - lib->base_vaddr_ || lib->dt_strtab_ > ELF_USER_VADDR_MAX - lib->base_vaddr_)
        return false;
    u64 sym_vaddr = lib->base_vaddr_ + lib->dt_symtab_;
    u64 str_vaddr = lib->base_vaddr_ + lib->dt_strtab_;
    u64 limit = lib->sym_count_ ? lib->sym_count_ : ELF_SCAN_LIMIT;
    if (limit > ELF_SCAN_LIMIT)
        limit = ELF_SCAN_LIMIT;
    char *sym_name = (char *)malloc_kern(ELF_SYM_NAME_MAX);
    if (!sym_name)
        return false;
    struct elf64_sym sym;
    bool is_found = false;
    for (u64 i = 1; i < limit; i++)
    {
        u64 sym_off = i * syment;
        if (sym_off > ELF_USER_VADDR_MAX - sym_vaddr)
            break;
        if (elf__read_vmm_virt(pml4, sym_vaddr + sym_off, &sym, sizeof(struct elf64_sym)) != 0)
            break;
        if (lib->sym_count_ == 0 && sym.st_name_ == 0 &&
            sym.st_value_ == 0 && sym.st_shndx_ == 0)
            break;
        if (sym.st_shndx_ == 0 || sym.st_name_ == 0)
            continue;
        if (ELF64_ST_BIND(sym.st_info_) == 0 || (sym.st_other_ & 0x3U) >= 2)
            continue;
        if (lib->dt_strsz_ && sym.st_name_ >= lib->dt_strsz_)
            continue;
        elf__fetch_user_dyn_str(pml4, str_vaddr, lib->dt_strsz_, sym.st_name_, sym_name, ELF_SYM_NAME_MAX);
        if (strcmp(sym_name, name) == 0)
        {
            if (out_val)
                *out_val = sym.st_value_;
            if (out_addr)
                *out_addr = (sym.st_shndx_ == 0xFFF1U) ? sym.st_value_ : (lib->base_vaddr_ + sym.st_value_);
            is_found = true;
            break;
        }
    }
    mfree_kern(sym_name);
    return is_found;
}
bool elf__grp_sym_info_across_libs(u64 *pml4, const char *name, const struct loaded_shared_lib *libs, const struct dyn_sym_cache *const *lib_caches, int num_libs, u64 *out_addr, u64 *out_val, int *out_lib_idx)
{
    for (int l = 0; l < num_libs; l++)
    {
        const struct dyn_sym_cache *c = lib_caches ? lib_caches[l] : 0;
        if (is_elf_sym_in_lib(pml4, &libs[l], c, name, out_addr, out_val))
        {
            if (out_lib_idx)
                *out_lib_idx = l;
            return true;
        }
    }
    return false;
}
u64 elf__grp_sym_across_libs(u64 *pml4, const char *name, const struct loaded_shared_lib *libs, const struct dyn_sym_cache *const *lib_caches, int num_libs)
{
    u64 addr = 0;
    if (elf__grp_sym_info_across_libs(pml4, name, libs, lib_caches, num_libs, &addr, 0, 0))
        return addr;
    return 0;
}

// end