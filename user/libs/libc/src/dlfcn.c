// dlfcn.c
// last updated: 27/12/2026
#include <dlfcn.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "tcb.h"
extern void __libc_cxa_finalize_range(uintptr_t start, uintptr_t end);
#define DL_MAX_OBJS 256
#define DL_MAX_DEPS 128
#define DL_PAGE_SIZE 4096ULL
#define DT_GNU_HASH_TAG 0x6ffffef5LL
#define ELF64_ST_BIND(i) ((u8)((i) >> 4))
#define ELF64_ST_VISIBILITY(o) ((u8)((o) & 0x3U))
#define ELF64_R_SYM(i) ((u32)((i) >> 32))
#define ELF64_R_TYPE(i) ((u32)((i) & 0xFFFFFFFFU))
#define STB_LOCAL 0
#define STB_WEAK 2
#define R_X86_64_NONE 0
#define R_X86_64_64 1
#define R_X86_64_PC32 2
#define R_X86_64_PLT32 4
#define R_X86_64_COPY 5
#define R_X86_64_GLOB_DAT 6
#define R_X86_64_JUMP_SLOT 7
#define R_X86_64_RELATIVE 8
#define R_X86_64_32 10
#define R_X86_64_32S 11
#define R_X86_64_DTPMOD64 16
#define R_X86_64_DTPOFF64 17
#define R_X86_64_TPOFF64 18
struct triesta_dl_obj_aux
{
    u64 addr_;
    u64 name_ptr_;
    u64 phdr_;
    u64 phnum_;
};
struct dl_obj
{
    bool in_use_;
    bool is_boot_pinned_;
    bool is_nodelete_;
    bool is_global_;
    bool is_init_done_;
    bool is_fini_done_;
    u32 refcount_;
    u32 load_seq_;
    u64 st_dev_;
    u64 st_ino_;
    char name_[256];
    char soname_[256];
    char dir_[256];
    char rpath_[512];
    char runpath_[512];
    u64 dt_soname_;
    u64 dt_rpath_;
    u64 dt_runpath_;
    bool has_soname_;
    bool has_rpath_;
    bool has_runpath_;
    u64 base_bias_;
    void *map_base_;
    usize map_span_;
    const Elf64_Phdr *phdrs_;
    Elf64_Phdr *owned_phdrs_;
    u16 phnum_;
    const Elf64_Dyn *dynamic_;
    const Elf64_Sym *symtab_;
    const char *strtab_;
    u64 strsz_;
    u64 syment_;
    const u32 *sysv_hash_;
    const u32 *gnu_hash_;
    u64 sym_count_;
    const Elf64_Rela *rela_;
    u64 relasz_;
    u64 relaent_;
    const Elf64_Rela *jmprel_;
    u64 pltrelsz_;
    u64 init_fn_;
    u64 fini_fn_;
    const u64 *init_array_;
    u64 init_arraysz_;
    const u64 *fini_array_;
    u64 fini_arraysz_;
    u64 needed_offs_[DL_MAX_DEPS];
    int num_needed_offs_;
    struct dl_obj *deps_[DL_MAX_DEPS];
    int num_deps_;
    u64 tls_mod_id_;
    u32 tls_gen_;
    u64 tls_img_vaddr_;
    usize tls_filesz_;
    usize tls_memsz_;
    usize tls_align_;
};
static const struct triesta_dl_obj_aux *boot_dl_objs__ = NULL;
static const Elf64_Phdr *boot_exec_phdr__ = NULL;
static u16 boot_exec_phnum__ = 0;
static bool boot_seeded__ = false;
static bool is_aux_secure__ = false;
static struct dl_obj dl_objs__[DL_MAX_OBJS];
static int dl_main_handle_sentinel__ = 0;
static u32 next_load_seq__ = 1;
static u32 next_tls_gen__ = 1;
static unsigned long long dl_adds__ = 0;
static unsigned long long dl_subs__ = 0;
static pthread_mutex_t dl_lock__ = PTHREAD_MUTEX_INITIALIZER;
static char main_exe_path__[256] = {0};
static char fallback_dlerror__[128] = {0};
static bool fallback_has_dlerror__ = false;
static void dl__set_error(const char *msg, const char *detail)
{
    struct __triesta_tcb *tcb = __libc_cur_tcb();
    char *dst = tcb ? tcb->dlerror_buf_ : fallback_dlerror__;
    usize cap = sizeof(fallback_dlerror__);
    if (detail && detail[0])
        snprintf(dst, cap, "%s: %s", msg, detail);
    else
        snprintf(dst, cap, "%s", msg);
    if (tcb)
        tcb->has_dlerror_ = true;
    else
        fallback_has_dlerror__ = true;
}
static void copy_dir_of(const char *path, char *out_dir, usize cap)
{
    if (!out_dir || cap < 2)
        return;
    if (!path || !path[0])
    {
        out_dir[0] = '/';
        out_dir[1] = '\0';
        return;
    }
    const char *s = strrchr(path, '/');
    if (!s || s == path)
    {
        out_dir[0] = '/';
        out_dir[1] = '\0';
        return;
    }
    usize len = (usize)(s - path);
    if (len >= cap)
        len = cap - 1;
    memcpy(out_dir, path, len);
    out_dir[len] = '\0';
}
static const char *path_base(const char *path)
{
    if (!path)
        return "";
    const char *s = strrchr(path, '/');
    return s ? (s + 1) : path;
}
static u32 dl_gnu_hash(const char *s)
{
    u32 h = 5381U;
    for (const u8 *p = (const u8 *)s; *p; p++)
        h = (h << 5) + h + *p;
    return h;
}
static u32 dl_sysv_hash(const char *s)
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
static bool is_dl_range_in_span(const struct dl_obj *obj, u64 addr, u64 len)
{
    if (!obj || obj->is_boot_pinned_ || !obj->map_base_ || obj->map_span_ == 0)
        return true;
    u64 start = (u64)(uintptr_t)obj->map_base_;
    u64 end = start + (u64)obj->map_span_;
    if (end <= start || addr < start || addr >= end)
        return false;
    if (len > end - addr)
        return false;
    return true;
}
static const char *dl_str_at(const struct dl_obj *obj, u64 off)
{
    if (!obj || !obj->strtab_)
        return NULL;
    if (obj->strsz_ > 0)
    {
        if (off >= obj->strsz_)
            return NULL;
        const char *s = obj->strtab_ + off;
        if (!obj->is_boot_pinned_ && !memchr(s, '\0', (usize)(obj->strsz_ - off)))
            return NULL;
        return s;
    }
    if (!obj->is_boot_pinned_)
        return NULL;
    return obj->strtab_ + off;
}
static u64 compute_sym_count(const struct dl_obj *obj)
{
    if (obj->sysv_hash_)
    {
        if (!is_dl_range_in_span(obj, (u64)(uintptr_t)obj->sysv_hash_, 8ULL))
            return 0;
        u32 nb = obj->sysv_hash_[0];
        u32 nc = obj->sysv_hash_[1];
        u64 hbytes = 8ULL + ((u64)nb + (u64)nc) * 4ULL;
        if (!is_dl_range_in_span(obj, (u64)(uintptr_t)obj->sysv_hash_, hbytes))
            return 0;
        return (u64)nc;
    }
    if (obj->gnu_hash_)
    {
        u32 nbuckets = obj->gnu_hash_[0];
        u32 symoffset = obj->gnu_hash_[1];
        u32 bloom_size = obj->gnu_hash_[2];
        u64 span_start = (u64)(uintptr_t)obj->map_base_;
        u64 span_end = span_start + (u64)obj->map_span_;
        bool bounded = (!obj->is_boot_pinned_ && obj->map_base_ && obj->map_span_ > 0 && span_end > span_start);
        u64 gaddr = (u64)(uintptr_t)obj->gnu_hash_;
        if (bounded && (gaddr < span_start || gaddr + 16 > span_end))
            return 0;
        u64 hdr_bytes = 16ULL + ((u64)bloom_size * 8ULL) + ((u64)nbuckets * 4ULL);
        if (bounded && hdr_bytes > span_end - gaddr)
            return 0;
        const u32 *buckets = (const u32 *)((const u8 *)obj->gnu_hash_ + 16 + ((u64)bloom_size * 8ULL));
        const u32 *chains = buckets + nbuckets;
        u32 max_sym = 0;
        for (u32 b = 0; b < nbuckets; b++)
        {
            if (buckets[b] > max_sym)
                max_sym = buckets[b];
        }
        if (max_sym < symoffset)
            return (u64)symoffset;
        u64 max_steps = bounded ? ((span_end - (u64)(uintptr_t)chains) / sizeof(u32)) : 65536ULL;
        while ((u64)(max_sym - symoffset) < max_steps)
        {
            u32 cval = chains[max_sym - symoffset];
            if (cval & 1U)
                return (u64)max_sym + 1ULL;
            max_sym++;
        }
        return bounded ? (u64)symoffset : ((u64)max_sym + 1ULL);
    }
    if (obj->symtab_ && obj->strtab_ && obj->strsz_ > 0 &&
        (uintptr_t)obj->strtab_ > (uintptr_t)obj->symtab_)
    {
        u64 syment = obj->syment_ ? obj->syment_ : sizeof(Elf64_Sym);
        return ((u64)(uintptr_t)obj->strtab_ - (u64)(uintptr_t)obj->symtab_) / syment;
    }
    return 0;
}
static void parse_object_dynamic(struct dl_obj *obj)
{
    const Elf64_Dyn *dyn = NULL;
    u64 dyn_sz = 0;
    obj->tls_img_vaddr_ = 0;
    obj->tls_filesz_ = 0;
    obj->tls_memsz_ = 0;
    obj->tls_align_ = 16;
    for (u16 i = 0; i < obj->phnum_; i++)
    {
        if (obj->phdrs_[i].p_type == PT_TLS && obj->phdrs_[i].p_memsz > 0 &&
            obj->phdrs_[i].p_memsz <= 16ULL * 1024ULL * 1024ULL)
        {
            u64 taddr = obj->base_bias_ + obj->phdrs_[i].p_vaddr;
            if (obj->phdrs_[i].p_filesz == 0 || is_dl_range_in_span(obj, taddr, obj->phdrs_[i].p_filesz))
            {
                obj->tls_img_vaddr_ = taddr;
                obj->tls_filesz_ = (usize)obj->phdrs_[i].p_filesz;
                obj->tls_memsz_ = (usize)obj->phdrs_[i].p_memsz;
                usize al = (usize)obj->phdrs_[i].p_align;
                if (al < 16 || al > 4096 || (al & (al - 1)) != 0)
                    al = 16;
                obj->tls_align_ = al;
            }
        }
        if (obj->phdrs_[i].p_type == PT_DYNAMIC && obj->phdrs_[i].p_memsz >= sizeof(Elf64_Dyn))
        {
            u64 daddr = obj->base_bias_ + obj->phdrs_[i].p_vaddr;
            if (!is_dl_range_in_span(obj, daddr, obj->phdrs_[i].p_memsz))
                return;
            dyn = (const Elf64_Dyn *)(uintptr_t)daddr;
            dyn_sz = obj->phdrs_[i].p_memsz;
        }
    }
    obj->dynamic_ = dyn;
    if (!dyn)
        return;
    obj->syment_ = sizeof(Elf64_Sym);
    obj->relaent_ = sizeof(Elf64_Rela);
    obj->num_needed_offs_ = 0;
    u64 max_dyn = dyn_sz / sizeof(Elf64_Dyn);
    for (u64 i = 0; i < max_dyn && dyn[i].d_tag != DT_NULL; i++)
    {
        Elf64_Sxword tag = dyn[i].d_tag;
        u64 val = dyn[i].d_un.d_val;
        if (tag == DT_STRTAB)
            obj->strtab_ = (const char *)(uintptr_t)(obj->base_bias_ + val);
        else if (tag == DT_STRSZ)
            obj->strsz_ = val;
        else if (tag == DT_SYMTAB)
            obj->symtab_ = (const Elf64_Sym *)(uintptr_t)(obj->base_bias_ + val);
        else if (tag == DT_SYMENT && val >= sizeof(Elf64_Sym))
            obj->syment_ = val;
        else if (tag == DT_HASH)
            obj->sysv_hash_ = (const u32 *)(uintptr_t)(obj->base_bias_ + val);
        else if (tag == DT_GNU_HASH_TAG)
            obj->gnu_hash_ = (const u32 *)(uintptr_t)(obj->base_bias_ + val);
        else if (tag == DT_RELA)
            obj->rela_ = (const Elf64_Rela *)(uintptr_t)(obj->base_bias_ + val);
        else if (tag == DT_RELASZ)
            obj->relasz_ = val;
        else if (tag == DT_RELAENT && val >= sizeof(Elf64_Rela))
            obj->relaent_ = val;
        else if (tag == DT_JMPREL)
            obj->jmprel_ = (const Elf64_Rela *)(uintptr_t)(obj->base_bias_ + val);
        else if (tag == DT_PLTRELSZ)
            obj->pltrelsz_ = val;
        else if (tag == DT_INIT)
            obj->init_fn_ = obj->base_bias_ + val;
        else if (tag == DT_FINI)
            obj->fini_fn_ = obj->base_bias_ + val;
        else if (tag == DT_INIT_ARRAY)
            obj->init_array_ = (const u64 *)(uintptr_t)(obj->base_bias_ + val);
        else if (tag == DT_INIT_ARRAYSZ)
            obj->init_arraysz_ = val;
        else if (tag == DT_FINI_ARRAY)
            obj->fini_array_ = (const u64 *)(uintptr_t)(obj->base_bias_ + val);
        else if (tag == DT_FINI_ARRAYSZ)
            obj->fini_arraysz_ = val;
        else if (tag == DT_SONAME)
        {
            obj->dt_soname_ = val;
            obj->has_soname_ = true;
        }
        else if (tag == DT_RPATH)
        {
            obj->dt_rpath_ = val;
            obj->has_rpath_ = true;
        }
        else if (tag == DT_RUNPATH)
        {
            obj->dt_runpath_ = val;
            obj->has_runpath_ = true;
        }
        else if (tag == DT_NEEDED && obj->num_needed_offs_ < DL_MAX_DEPS)
            obj->needed_offs_[obj->num_needed_offs_++] = val;
    }
    if (!obj->is_boot_pinned_)
    {
        if (obj->strtab_ && (!obj->strsz_ || !is_dl_range_in_span(obj, (u64)(uintptr_t)obj->strtab_, obj->strsz_)))
        {
            obj->strtab_ = NULL;
            obj->strsz_ = 0;
        }
        if (obj->symtab_ && !is_dl_range_in_span(obj, (u64)(uintptr_t)obj->symtab_, obj->syment_))
            obj->symtab_ = NULL;
        if (obj->sysv_hash_ && !is_dl_range_in_span(obj, (u64)(uintptr_t)obj->sysv_hash_, 8ULL))
            obj->sysv_hash_ = NULL;
        if (obj->gnu_hash_ && !is_dl_range_in_span(obj, (u64)(uintptr_t)obj->gnu_hash_, 16ULL))
            obj->gnu_hash_ = NULL;
        if (obj->rela_ && !is_dl_range_in_span(obj, (u64)(uintptr_t)obj->rela_, obj->relasz_))
        {
            obj->rela_ = NULL;
            obj->relasz_ = 0;
        }
        if (obj->jmprel_ && !is_dl_range_in_span(obj, (u64)(uintptr_t)obj->jmprel_, obj->pltrelsz_))
        {
            obj->jmprel_ = NULL;
            obj->pltrelsz_ = 0;
        }
        if (obj->init_fn_ && !is_dl_range_in_span(obj, obj->init_fn_, 1ULL))
            obj->init_fn_ = 0;
        if (obj->fini_fn_ && !is_dl_range_in_span(obj, obj->fini_fn_, 1ULL))
            obj->fini_fn_ = 0;
        if (obj->init_array_ && !is_dl_range_in_span(obj, (u64)(uintptr_t)obj->init_array_, obj->init_arraysz_))
        {
            obj->init_array_ = NULL;
            obj->init_arraysz_ = 0;
        }
        if (obj->fini_array_ && !is_dl_range_in_span(obj, (u64)(uintptr_t)obj->fini_array_, obj->fini_arraysz_))
        {
            obj->fini_array_ = NULL;
            obj->fini_arraysz_ = 0;
        }
    }
    if (obj->strtab_)
    {
        const char *sn = obj->has_soname_ ? dl_str_at(obj, obj->dt_soname_) : NULL;
        if (sn)
            snprintf(obj->soname_, sizeof(obj->soname_), "%s", sn);
        const char *rp = obj->has_rpath_ ? dl_str_at(obj, obj->dt_rpath_) : NULL;
        if (rp)
            snprintf(obj->rpath_, sizeof(obj->rpath_), "%s", rp);
        const char *rnp = obj->has_runpath_ ? dl_str_at(obj, obj->dt_runpath_) : NULL;
        if (rnp)
            snprintf(obj->runpath_, sizeof(obj->runpath_), "%s", rnp);
    }
    obj->sym_count_ = compute_sym_count(obj);
    if (!obj->is_boot_pinned_ && obj->symtab_ && obj->sym_count_ > 0)
    {
        u64 sym_span_end = (u64)(uintptr_t)obj->map_base_ + (u64)obj->map_span_;
        u64 max_syms = (sym_span_end - (u64)(uintptr_t)obj->symtab_) / obj->syment_;
        if (obj->sym_count_ > max_syms)
            obj->sym_count_ = max_syms;
    }
}
static struct dl_obj *alloc_dl_slot(void)
{
    for (int i = 0; i < DL_MAX_OBJS; i++)
    {
        if (!dl_objs__[i].in_use_)
        {
            memset(&dl_objs__[i], 0, sizeof(dl_objs__[i]));
            dl_objs__[i].in_use_ = true;
            dl_objs__[i].load_seq_ = next_load_seq__++;
            dl_objs__[i].tls_mod_id_ = (u64)(i + 1);
            __atomic_store_n(&dl_objs__[i].tls_gen_, next_tls_gen__++, __ATOMIC_RELEASE);
            return &dl_objs__[i];
        }
    }
    return NULL;
}
static void seed_boot_objects_locked(void)
{
    if (boot_seeded__)
        return;
    boot_seeded__ = true;
    ssize_t exe_len = readlink("/proc/self/exe", main_exe_path__, sizeof(main_exe_path__) - 1);
    if (exe_len > 0)
        main_exe_path__[exe_len] = '\0';
    else
        main_exe_path__[0] = '\0';
    if (boot_dl_objs__)
    {
        for (int i = 0; boot_dl_objs__[i].phdr_ != 0; i++)
        {
            struct dl_obj *obj = alloc_dl_slot();
            if (!obj)
                break;
            obj->is_boot_pinned_ = true;
            obj->is_global_ = true;
            obj->is_init_done_ = true;
            obj->refcount_ = 1;
            obj->base_bias_ = boot_dl_objs__[i].addr_;
            obj->phdrs_ = (const Elf64_Phdr *)(uintptr_t)boot_dl_objs__[i].phdr_;
            obj->phnum_ = (u16)boot_dl_objs__[i].phnum_;
            const char *nm = boot_dl_objs__[i].name_ptr_ ? (const char *)(uintptr_t)boot_dl_objs__[i].name_ptr_ : "";
            snprintf(obj->name_, sizeof(obj->name_), "%s", nm);
            const char *dir_src = (nm[0] != '\0') ? nm : main_exe_path__;
            copy_dir_of(dir_src, obj->dir_, sizeof(obj->dir_));
            parse_object_dynamic(obj);
        }
        return;
    }
    if (boot_exec_phdr__ && boot_exec_phnum__ > 0)
    {
        struct dl_obj *obj = alloc_dl_slot();
        if (obj)
        {
            obj->is_boot_pinned_ = true;
            obj->is_global_ = true;
            obj->is_init_done_ = true;
            obj->refcount_ = 1;
            obj->base_bias_ = 0;
            obj->phdrs_ = boot_exec_phdr__;
            obj->phnum_ = boot_exec_phnum__;
            snprintf(obj->name_, sizeof(obj->name_), "%s", "main");
            copy_dir_of(main_exe_path__, obj->dir_, sizeof(obj->dir_));
            parse_object_dynamic(obj);
        }
    }
}
void __libc_set_dl_objs(const void *objs)
{
    boot_dl_objs__ = (const struct triesta_dl_obj_aux *)objs;
}
void __libc_set_exec_phdrs(const void *phdr, u16 phnum)
{
    boot_exec_phdr__ = (const Elf64_Phdr *)phdr;
    boot_exec_phnum__ = phnum;
}
void __libc_set_secure(bool is_secure)
{
    is_aux_secure__ = is_secure;
}
static const Elf64_Sym *sym_at(const struct dl_obj *obj, u32 idx)
{
    if (!obj->symtab_ || (obj->sym_count_ && idx >= obj->sym_count_))
        return NULL;
    u64 syment = obj->syment_ ? obj->syment_ : sizeof(Elf64_Sym);
    return (const Elf64_Sym *)(const void *)((const u8 *)obj->symtab_ + ((u64)idx * syment));
}
static bool is_match_sym_info(const struct dl_obj *obj, const Elf64_Sym *sym, const char *name, u64 *out_addr, u64 *out_val)
{
    if (!sym || sym->st_shndx == 0 || sym->st_name == 0)
        return false;
    u8 bind = ELF64_ST_BIND(sym->st_info);
    u8 vis = ELF64_ST_VISIBILITY(sym->st_other);
    if (bind == STB_LOCAL || vis >= 2)
        return false;
    const char *sname = dl_str_at(obj, sym->st_name);
    if (!sname || strcmp(sname, name) != 0)
        return false;
    if (out_val)
        *out_val = sym->st_value;
    if (out_addr)
        *out_addr = (sym->st_shndx == 0xFFF1U) ? sym->st_value : (obj->base_bias_ + sym->st_value);
    return true;
}
static bool is_sym_in_obj(const struct dl_obj *obj, const char *name, u64 *out_addr, u64 *out_val)
{
    if (!obj || !obj->symtab_ || !obj->strtab_ || !name || !name[0])
        return false;
    if (obj->gnu_hash_)
    {
        u32 nbuckets = obj->gnu_hash_[0];
        u32 symoffset = obj->gnu_hash_[1];
        u32 bloom_size = obj->gnu_hash_[2];
        u32 bloom_shift = obj->gnu_hash_[3];
        u64 gh_hdr = 16ULL + ((u64)bloom_size * 8ULL) + ((u64)nbuckets * 4ULL);
        if (nbuckets > 0 && bloom_size > 0 &&
            is_dl_range_in_span(obj, (u64)(uintptr_t)obj->gnu_hash_, gh_hdr))
        {
            const u64 *bloom = (const u64 *)(const void *)((const u8 *)obj->gnu_hash_ + 16);
            const u32 *buckets = (const u32 *)(const void *)(bloom + bloom_size);
            const u32 *chains = buckets + nbuckets;
            u32 h1 = dl_gnu_hash(name);
            u32 h2 = (bloom_shift < 32U) ? (h1 >> bloom_shift) : 0U;
            u64 word = bloom[(h1 / 64U) % bloom_size];
            u64 mask = (1ULL << (h1 & 63U)) | (1ULL << (h2 & 63U));
            if ((word & mask) != mask)
                return false;
            u32 symidx = buckets[h1 % nbuckets];
            if (symidx < symoffset)
                return false;
            u32 h_cmp = h1 | 1U;
            while (symidx < obj->sym_count_)
            {
                u64 coff = (u64)(symidx - symoffset) * 4ULL;
                if (!is_dl_range_in_span(obj, (u64)(uintptr_t)chains + coff, 4ULL))
                    break;
                u32 cval = chains[symidx - symoffset];
                if ((cval | 1U) == h_cmp)
                {
                    const Elf64_Sym *sym = sym_at(obj, symidx);
                    if (is_match_sym_info(obj, sym, name, out_addr, out_val))
                        return true;
                }
                if (cval & 1U)
                    break;
                symidx++;
            }
            return false;
        }
    }
    if (obj->sysv_hash_)
    {
        u32 nbucket = obj->sysv_hash_[0];
        u32 nchain = obj->sysv_hash_[1];
        u64 sh_bytes = 8ULL + ((u64)nbucket + (u64)nchain) * 4ULL;
        if (nbucket > 0 && nchain > 0 &&
            is_dl_range_in_span(obj, (u64)(uintptr_t)obj->sysv_hash_, sh_bytes))
        {
            const u32 *buckets = obj->sysv_hash_ + 2;
            const u32 *chains = buckets + nbucket;
            u32 idx = buckets[dl_sysv_hash(name) % nbucket];
            u32 steps = 0;
            while (idx != 0 && idx < nchain && steps < nchain)
            {
                const Elf64_Sym *sym = sym_at(obj, idx);
                if (is_match_sym_info(obj, sym, name, out_addr, out_val))
                    return true;
                idx = chains[idx];
                steps++;
            }
            return false;
        }
    }
    for (u64 idx = 1; idx < obj->sym_count_; idx++)
    {
        const Elf64_Sym *sym = sym_at(obj, (u32)idx);
        if (is_match_sym_info(obj, sym, name, out_addr, out_val))
            return true;
    }
    return false;
}
static u64 lookup_sym_in_obj(const struct dl_obj *obj, const char *name)
{
    u64 addr = 0;
    return is_sym_in_obj(obj, name, &addr, NULL) ? addr : 0;
}
static bool is_global_sym_ordered(const char *name, u64 *out_addr, u64 *out_val, u64 *out_mod_id)
{
    const struct dl_obj *ordered[DL_MAX_OBJS];
    int cnt = 0;
    for (int i = 0; i < DL_MAX_OBJS; i++)
    {
        if (dl_objs__[i].in_use_ && dl_objs__[i].is_global_)
            ordered[cnt++] = &dl_objs__[i];
    }
    for (int i = 1; i < cnt; i++)
    {
        const struct dl_obj *key = ordered[i];
        int j = i - 1;
        while (j >= 0 && ordered[j]->load_seq_ > key->load_seq_)
        {
            ordered[j + 1] = ordered[j];
            j--;
        }
        ordered[j + 1] = key;
    }
    for (int i = 0; i < cnt; i++)
    {
        if (is_sym_in_obj(ordered[i], name, out_addr, out_val))
        {
            if (out_mod_id)
                *out_mod_id = ordered[i]->tls_mod_id_;
            return true;
        }
    }
    return false;
}
static u64 lookup_global_ordered(const char *name)
{
    u64 addr = 0;
    return is_global_sym_ordered(name, &addr, NULL, NULL) ? addr : 0;
}
static bool is_reloc_sym_info(const struct dl_obj *obj, const char *name, u64 *out_addr, u64 *out_val, u64 *out_mod_id)
{
    if (is_global_sym_ordered(name, out_addr, out_val, out_mod_id))
        return true;
    const struct dl_obj *bfs[DL_MAX_OBJS];
    int head = 0;
    int tail = 0;
    bfs[tail++] = obj;
    while (head < tail)
    {
        const struct dl_obj *cur = bfs[head++];
        if (is_sym_in_obj(cur, name, out_addr, out_val))
        {
            if (out_mod_id)
                *out_mod_id = cur->tls_mod_id_;
            return true;
        }
        for (int i = 0; i < cur->num_deps_; i++)
        {
            const struct dl_obj *dep = cur->deps_[i];
            if (!dep || !dep->in_use_)
                continue;
            bool seen = false;
            for (int k = 0; k < tail; k++)
            {
                if (bfs[k] == dep)
                {
                    seen = true;
                    break;
                }
            }
            if (!seen && tail < DL_MAX_OBJS)
                bfs[tail++] = dep;
        }
    }
    return false;
}
static int apply_rela_table(const struct dl_obj *obj, const Elf64_Rela *relas, u64 total_sz, u64 ent_sz)
{
    if (!relas || total_sz == 0)
        return 0;
    if (ent_sz < sizeof(Elf64_Rela))
        ent_sz = sizeof(Elf64_Rela);
    u64 span_start = (u64)(uintptr_t)obj->map_base_;
    u64 span_end = span_start + (u64)obj->map_span_;
    bool check_bounds = (!obj->is_boot_pinned_ && obj->map_base_ && obj->map_span_ > 0 && span_end > span_start);
    u64 count = total_sz / ent_sz;
    for (u64 i = 0; i < count; i++)
    {
        const Elf64_Rela *r = (const Elf64_Rela *)(const void *)((const u8 *)relas + (i * ent_sz));
        u32 type = ELF64_R_TYPE(r->r_info);
        u32 sym_idx = ELF64_R_SYM(r->r_info);
        if (type == R_X86_64_NONE)
            continue;
        if (r->r_offset > UINT64_MAX - obj->base_bias_)
        {
            dl__set_error("dlopen: relocation overflow", obj->name_);
            return -1;
        }
        u64 dest = obj->base_bias_ + r->r_offset;
        if (type == R_X86_64_RELATIVE)
        {
            if (check_bounds && (dest < span_start || dest > span_end - sizeof(u64)))
            {
                dl__set_error("dlopen: relocation out of bounds", obj->name_);
                return -1;
            }
            *(u64 *)(uintptr_t)dest = obj->base_bias_ + (u64)r->r_addend;
            continue;
        }
        if (type == R_X86_64_DTPMOD64 && sym_idx == 0)
        {
            if (check_bounds && (dest < span_start || dest > span_end - sizeof(u64)))
            {
                dl__set_error("dlopen: relocation out of bounds", obj->name_);
                return -1;
            }
            *(u64 *)(uintptr_t)dest = obj->tls_mod_id_ ? obj->tls_mod_id_ : 1ULL;
            continue;
        }
        const Elf64_Sym *sym = sym_idx ? sym_at(obj, sym_idx) : NULL;
        u8 bind = sym ? ELF64_ST_BIND(sym->st_info) : 0;
        u8 vis = sym ? ELF64_ST_VISIBILITY(sym->st_other) : 0;
        u64 sym_addr = 0;
        u64 def_val = sym ? sym->st_value : 0ULL;
        u64 def_mod_id = obj->tls_mod_id_ ? obj->tls_mod_id_ : 1ULL;
        bool is_resolved = false;
        if (sym && type != R_X86_64_COPY && sym->st_shndx != 0 && (bind == STB_LOCAL || vis >= 2 || sym->st_name == 0))
        {
            sym_addr = (sym->st_shndx == 0xFFF1U) ? sym->st_value : (obj->base_bias_ + sym->st_value);
            def_val = sym->st_value;
            def_mod_id = obj->tls_mod_id_ ? obj->tls_mod_id_ : 1ULL;
            is_resolved = true;
        }
        else if (sym && sym->st_name)
        {
            const char *sname = dl_str_at(obj, sym->st_name);
            if (!sname)
            {
                dl__set_error("dlopen: invalid symbol string", obj->name_);
                return -1;
            }
            is_resolved = is_reloc_sym_info(obj, sname, &sym_addr, &def_val, &def_mod_id);
            if (!is_resolved && type != R_X86_64_COPY && sym->st_shndx != 0)
            {
                sym_addr = (sym->st_shndx == 0xFFF1U) ? sym->st_value : (obj->base_bias_ + sym->st_value);
                def_val = sym->st_value;
                def_mod_id = obj->tls_mod_id_ ? obj->tls_mod_id_ : 1ULL;
                is_resolved = true;
            }
            if (!is_resolved && sname[0] && bind != STB_WEAK)
            {
                dl__set_error("dlopen: unresolved symbol", sname);
                return -1;
            }
        }
        if (type == R_X86_64_DTPMOD64)
        {
            if (check_bounds && (dest < span_start || dest > span_end - sizeof(u64)))
            {
                dl__set_error("dlopen: relocation out of bounds", obj->name_);
                return -1;
            }
            *(u64 *)(uintptr_t)dest = def_mod_id;
            continue;
        }
        if (type == R_X86_64_COPY)
        {
            u64 csz = (sym && sym->st_size) ? sym->st_size : 8;
            if (check_bounds && (csz > obj->map_span_ || dest < span_start || dest > span_end - csz))
            {
                dl__set_error("dlopen: copy relocation out of bounds", obj->name_);
                return -1;
            }
            if (sym_addr)
                memcpy((void *)(uintptr_t)dest, (const void *)(uintptr_t)sym_addr, (usize)csz);
        }
        else if (is_resolved || sym_addr || bind == STB_WEAK)
        {
            u64 wsz = (type == R_X86_64_PC32 || type == R_X86_64_PLT32 || type == R_X86_64_32 || type == R_X86_64_32S) ? 4ULL : 8ULL;
            if (check_bounds && (dest < span_start || dest > span_end - wsz))
            {
                dl__set_error("dlopen: relocation out of bounds", obj->name_);
                return -1;
            }
            i64 s_plus_a = (i64)sym_addr + r->r_addend;
            if (type == R_X86_64_GLOB_DAT || type == R_X86_64_JUMP_SLOT || type == R_X86_64_64)
                *(u64 *)(uintptr_t)dest = (u64)s_plus_a;
            else if (type == R_X86_64_PC32 || type == R_X86_64_PLT32)
                *(i32 *)(uintptr_t)dest = (i32)(s_plus_a - (i64)dest);
            else if (type == R_X86_64_32)
                *(u32 *)(uintptr_t)dest = (u32)s_plus_a;
            else if (type == R_X86_64_32S)
                *(i32 *)(uintptr_t)dest = (i32)s_plus_a;
            else if (type == R_X86_64_DTPOFF64)
                *(u64 *)(uintptr_t)dest = (u64)((i64)def_val + r->r_addend);
            else if (type == R_X86_64_TPOFF64)
            {
                usize tls_blk = 0;
                usize pt_align = 1;
                __libc_pt_tls_info(NULL, NULL, &tls_blk, &pt_align);
                if (pt_align == 0 || pt_align > 4096UL || (pt_align & (pt_align - 1UL)) != 0)
                    pt_align = 16;
                usize aligned_tls = (tls_blk + pt_align - 1UL) & ~(pt_align - 1UL);
                *(u64 *)(uintptr_t)dest = (u64)((i64)def_val + r->r_addend - (i64)aligned_tls);
            }
        }
    }
    return 0;
}
static bool dl_expand_origin(const char *seg, usize seg_len, const char *origin, bool allow_origin, char *out_dir, usize cap)
{
    usize out_len = 0;
    for (usize i = 0; i < seg_len;)
    {
        if (seg[i] == '$')
        {
            usize tok_len = 0;
            if (i + 7 <= seg_len && strncmp(seg + i, "$ORIGIN", 7) == 0 &&
                (i + 7 == seg_len || seg[i + 7] == '/' || seg[i + 7] == ':'))
                tok_len = 7;
            else if (i + 9 <= seg_len && strncmp(seg + i, "${ORIGIN}", 9) == 0)
                tok_len = 9;
            if (tok_len > 0)
            {
                if (!allow_origin || !origin || !origin[0])
                    return false;
                usize olen = strlen(origin);
                if (out_len + olen >= cap)
                    return false;
                memcpy(out_dir + out_len, origin, olen);
                out_len += olen;
                i += tok_len;
                continue;
            }
        }
        if (out_len + 1 >= cap)
            return false;
        out_dir[out_len++] = seg[i++];
    }
    out_dir[out_len] = '\0';
    return true;
}
static int dl_try_open_in_list(const char *list, const char *origin, bool allow_origin, bool is_secure, const char *lib_name, char *out_path, usize cap)
{
    if (!list || !list[0])
        return -1;
    const char *p = list;
    while (*p)
    {
        const char *colon = strchr(p, ':');
        usize seg_len = colon ? (usize)(colon - p) : strlen(p);
        char dir_buf[300];
        bool ok = false;
        if (seg_len == 0)
        {
            if (!is_secure)
            {
                dir_buf[0] = '.';
                dir_buf[1] = '\0';
                ok = true;
            }
        }
        else
        {
            ok = dl_expand_origin(p, seg_len, origin, allow_origin, dir_buf, sizeof(dir_buf));
        }
        if (ok && is_secure && (dir_buf[0] != '/' || strstr(dir_buf, "..") != NULL))
            ok = false;
        if (ok && dir_buf[0])
        {
            usize dlen = strlen(dir_buf);
            if (dlen > 0 && dir_buf[dlen - 1] == '/')
                snprintf(out_path, cap, "%s%s", dir_buf, lib_name);
            else
                snprintf(out_path, cap, "%s/%s", dir_buf, lib_name);
            int fd = open(out_path, O_RDONLY);
            if (fd >= 0)
                return fd;
        }
        if (!colon)
            break;
        p = colon + 1;
    }
    return -1;
}
static int open_so_file(const char *lib_name, const struct dl_obj *requester, char *out_path, usize cap)
{
    if (!lib_name || !lib_name[0] || !out_path || cap < 300)
        return -1;
    if (strchr(lib_name, '/') != NULL)
    {
        int fd = open(lib_name, O_RDONLY);
        if (fd >= 0)
            snprintf(out_path, cap, "%s", lib_name);
        return fd;
    }
    if (strlen(lib_name) >= 200 || strstr(lib_name, "..") != NULL)
        return -1;
    bool is_priv = is_aux_secure__ || (getuid() != geteuid()) || (getgid() != getegid());
    bool allow_origin = !is_priv;
    if (requester && requester->rpath_[0] && !requester->runpath_[0])
    {
        int fd = dl_try_open_in_list(requester->rpath_, requester->dir_, allow_origin, is_priv, lib_name, out_path, cap);
        if (fd >= 0)
            return fd;
    }
    const struct dl_obj *main_obj = dl_objs__[0].in_use_ ? &dl_objs__[0] : NULL;
    if (main_obj && main_obj != requester && main_obj->rpath_[0] && !main_obj->runpath_[0])
    {
        int fd = dl_try_open_in_list(main_obj->rpath_, main_obj->dir_, allow_origin, is_priv, lib_name, out_path, cap);
        if (fd >= 0)
            return fd;
    }
    const char *ld_path = is_priv ? NULL : getenv("LD_LIBRARY_PATH");
    if (ld_path && ld_path[0])
    {
        int fd = dl_try_open_in_list(ld_path, NULL, false, is_priv, lib_name, out_path, cap);
        if (fd >= 0)
            return fd;
    }
    if (requester && requester->runpath_[0])
    {
        int fd = dl_try_open_in_list(requester->runpath_, requester->dir_, allow_origin, is_priv, lib_name, out_path, cap);
        if (fd >= 0)
            return fd;
    }
    static const char *const prefixes__[] = {
        "/System/Libraries/",
        "/System/POSIX/Lib/",
        "/System/Commands/"};
    for (int i = 0; i < 3; i++)
    {
        snprintf(out_path, cap, "%s%s", prefixes__[i], lib_name);
        int fd = open(out_path, O_RDONLY);
        if (fd >= 0)
            return fd;
    }
    struct tin_dirent entries[256];
    int count = triesta_readdir("/System/Libraries", entries, 256);
    for (int i = 0; i < count; i++)
    {
        if (!entries[i].is_dir)
            continue;
        if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0)
            continue;
        snprintf(out_path, cap, "/System/Libraries/%s/%s", entries[i].name, lib_name);
        int fd = open(out_path, O_RDONLY);
        if (fd >= 0)
            return fd;
        snprintf(out_path, cap, "/System/Libraries/%s/lib/%s", entries[i].name, lib_name);
        fd = open(out_path, O_RDONLY);
        if (fd >= 0)
            return fd;
    }
    return -1;
}
static struct dl_obj *find_loaded_by_identity(const char *path_or_name, bool has_stat, const struct stat *st)
{
    const char *base = path_base(path_or_name);
    for (int i = 0; i < DL_MAX_OBJS; i++)
    {
        struct dl_obj *o = &dl_objs__[i];
        if (!o->in_use_)
            continue;
        if (has_stat && o->st_ino_ != 0 && o->st_dev_ == (u64)st->st_dev && o->st_ino_ == (u64)st->st_ino)
            return o;
        if (strcmp(o->name_, path_or_name) == 0 || strcmp(path_base(o->name_), base) == 0)
            return o;
        if (o->soname_[0] && (strcmp(o->soname_, path_or_name) == 0 || strcmp(o->soname_, base) == 0))
            return o;
    }
    return NULL;
}
static int read_exact_at(int fd, u64 off, void *buf, usize len)
{
    if (lseek(fd, (long)off, SEEK_SET) < 0)
        return -1;
    u8 *p = (u8 *)buf;
    usize got = 0;
    while (got < len)
    {
        ssize_t n = read(fd, p + got, len - got);
        if (n <= 0)
            return -1;
        got += (usize)n;
    }
    return 0;
}
static void free_unpinned_obj_slot(struct dl_obj *obj)
{
    if (!obj || !obj->in_use_ || obj->is_boot_pinned_)
        return;
    if (obj->map_base_ && obj->map_span_)
        munmap(obj->map_base_, obj->map_span_);
    if (obj->owned_phdrs_)
        free(obj->owned_phdrs_);
    memset(obj, 0, sizeof(*obj));
}
static void decref_obj_locked(struct dl_obj *obj, struct dl_obj **fini_queue, int *fini_count, int fini_cap)
{
    if (!obj || !obj->in_use_ || obj->is_boot_pinned_ || obj->is_nodelete_)
        return;
    if (obj->refcount_ > 1)
    {
        obj->refcount_--;
        return;
    }
    obj->refcount_ = 0;
    if (fini_queue && *fini_count < fini_cap)
        fini_queue[(*fini_count)++] = obj;
    for (int i = 0; i < obj->num_deps_; i++)
        decref_obj_locked(obj->deps_[i], fini_queue, fini_count, fini_cap);
}
static int apply_segment_protections(const struct dl_obj *obj)
{
    if (!obj->map_base_ || obj->map_span_ == 0)
        return 0;
    usize num_pages = obj->map_span_ / DL_PAGE_SIZE;
    u8 *page_perms = (u8 *)calloc(num_pages, 1);
    if (!page_perms)
        return -1;
    u64 span_start = (u64)(uintptr_t)obj->map_base_;
    for (u16 i = 0; i < obj->phnum_; i++)
    {
        const Elf64_Phdr *ph = &obj->phdrs_[i];
        if (ph->p_type != PT_LOAD || ph->p_memsz == 0)
            continue;
        u64 seg_start = (obj->base_bias_ + ph->p_vaddr) & ~(DL_PAGE_SIZE - 1ULL);
        u64 seg_end = (obj->base_bias_ + ph->p_vaddr + ph->p_memsz + DL_PAGE_SIZE - 1ULL) & ~(DL_PAGE_SIZE - 1ULL);
        u8 pf = 0;
        if (ph->p_flags & PF_R)
            pf |= PROT_READ;
        if (ph->p_flags & PF_W)
            pf |= PROT_WRITE;
        if (ph->p_flags & PF_X)
            pf |= PROT_EXEC;
        for (u64 p = seg_start; p < seg_end; p += DL_PAGE_SIZE)
        {
            if (p >= span_start && p < span_start + obj->map_span_)
            {
                usize idx = (usize)((p - span_start) / DL_PAGE_SIZE);
                page_perms[idx] |= pf;
            }
        }
    }
    for (u16 i = 0; i < obj->phnum_; i++)
    {
        const Elf64_Phdr *ph = &obj->phdrs_[i];
        if (ph->p_type != PT_GNU_RELRO || ph->p_memsz == 0)
            continue;
        if (ph->p_vaddr > UINT64_MAX - ph->p_memsz)
            continue;
        u64 raw_start = obj->base_bias_ + ph->p_vaddr;
        u64 raw_end = raw_start + ph->p_memsz;
        if (raw_end < raw_start)
            continue;
        u64 r_start = (raw_start + DL_PAGE_SIZE - 1ULL) & ~(DL_PAGE_SIZE - 1ULL);
        if ((raw_start & (DL_PAGE_SIZE - 1ULL)) == 0)
            r_start = raw_start;
        u64 r_end = raw_end & ~(DL_PAGE_SIZE - 1ULL);
        for (u64 p = r_start; p < r_end; p += DL_PAGE_SIZE)
        {
            if (p >= span_start && p < span_start + obj->map_span_)
            {
                usize idx = (usize)((p - span_start) / DL_PAGE_SIZE);
                page_perms[idx] &= (u8)~PROT_WRITE;
            }
        }
    }
    int res = 0;
    for (usize idx = 0; idx < num_pages; idx++)
    {
        int prot = PROT_READ;
        if (page_perms[idx] & PROT_WRITE)
            prot |= PROT_WRITE;
        else if (page_perms[idx] & PROT_EXEC)
            prot |= PROT_EXEC;
        if (mprotect((void *)(uintptr_t)(span_start + ((u64)idx * DL_PAGE_SIZE)), DL_PAGE_SIZE, prot) != 0)
        {
            res = -1;
            break;
        }
    }
    free(page_perms);
    return res;
}
static int dl__load_locked(const char *lib_name, const struct dl_obj *requester, int flags, struct dl_obj **out_obj, struct dl_obj **init_queue, int *init_count, int init_cap, struct dl_obj **new_queue, int *new_count, int new_cap, struct dl_obj **bumped_queue, int *bumped_count, int bumped_cap)
{
    bool want_global = (flags & RTLD_GLOBAL) != 0;
    bool want_nodelete = (flags & RTLD_NODELETE) != 0;
    bool is_noload = (flags & RTLD_NOLOAD) != 0;
    struct dl_obj *existing = find_loaded_by_identity(lib_name, false, NULL);
    if (existing)
    {
        if (!is_noload)
        {
            existing->refcount_++;
            if (bumped_queue && bumped_count && *bumped_count < bumped_cap)
                bumped_queue[(*bumped_count)++] = existing;
        }
        if (want_global)
            existing->is_global_ = true;
        if (want_nodelete)
            existing->is_nodelete_ = true;
        *out_obj = existing;
        return 0;
    }
    if (is_noload)
    {
        struct stat nst;
        if (stat(lib_name, &nst) == 0)
        {
            existing = find_loaded_by_identity(lib_name, true, &nst);
            if (existing)
            {
                if (want_global)
                    existing->is_global_ = true;
                if (want_nodelete)
                    existing->is_nodelete_ = true;
                *out_obj = existing;
                return 0;
            }
        }
        return -1;
    }
    char found_path[300];
    int fd = open_so_file(lib_name, requester, found_path, sizeof(found_path));
    if (fd < 0)
    {
        dl__set_error("dlopen: cannot open shared object", lib_name);
        return -1;
    }
    struct stat st;
    memset(&st, 0, sizeof(st));
    bool has_stat = (fstat(fd, &st) == 0);
    if (has_stat)
    {
        existing = find_loaded_by_identity(found_path, true, &st);
        if (existing)
        {
            close(fd);
            existing->refcount_++;
            if (bumped_queue && bumped_count && *bumped_count < bumped_cap)
                bumped_queue[(*bumped_count)++] = existing;
            if (want_global)
                existing->is_global_ = true;
            if (want_nodelete)
                existing->is_nodelete_ = true;
            *out_obj = existing;
            return 0;
        }
    }
    Elf64_Ehdr ehdr;
    if (read_exact_at(fd, 0, &ehdr, sizeof(ehdr)) != 0 ||
        ehdr.e_ident[0] != 0x7F || ehdr.e_ident[1] != 'E' ||
        ehdr.e_ident[2] != 'L' || ehdr.e_ident[3] != 'F' ||
        ehdr.e_ident[4] != 2 || ehdr.e_type != ET_DYN ||
        ehdr.e_machine != EM_X86_64 || ehdr.e_phnum == 0 || ehdr.e_phnum > 64)
    {
        close(fd);
        dl__set_error("dlopen: invalid ELF shared object", found_path);
        return -1;
    }
    usize phbytes = (usize)ehdr.e_phnum * sizeof(Elf64_Phdr);
    Elf64_Phdr *phdrs = (Elf64_Phdr *)malloc(phbytes);
    if (!phdrs || read_exact_at(fd, ehdr.e_phoff, phdrs, phbytes) != 0)
    {
        free(phdrs);
        close(fd);
        dl__set_error("dlopen: failed reading program headers", found_path);
        return -1;
    }
    u64 min_vaddr = UINT64_MAX;
    u64 max_vaddr = 0;
    for (u16 i = 0; i < ehdr.e_phnum; i++)
    {
        if (phdrs[i].p_type != PT_LOAD || phdrs[i].p_memsz == 0)
            continue;
        if (phdrs[i].p_filesz > phdrs[i].p_memsz ||
            phdrs[i].p_vaddr > UINT64_MAX - phdrs[i].p_memsz ||
            phdrs[i].p_vaddr + phdrs[i].p_memsz > UINT64_MAX - DL_PAGE_SIZE)
        {
            free(phdrs);
            close(fd);
            dl__set_error("dlopen: invalid PT_LOAD bounds", found_path);
            return -1;
        }
        u64 seg_lo = phdrs[i].p_vaddr & ~(DL_PAGE_SIZE - 1ULL);
        u64 seg_hi = (phdrs[i].p_vaddr + phdrs[i].p_memsz + DL_PAGE_SIZE - 1ULL) & ~(DL_PAGE_SIZE - 1ULL);
        if (seg_lo < min_vaddr)
            min_vaddr = seg_lo;
        if (seg_hi > max_vaddr)
            max_vaddr = seg_hi;
    }
    if (min_vaddr == UINT64_MAX || max_vaddr <= min_vaddr || (max_vaddr - min_vaddr) > 0x40000000ULL)
    {
        free(phdrs);
        close(fd);
        dl__set_error("dlopen: invalid PT_LOAD span", found_path);
        return -1;
    }
    usize span = (usize)(max_vaddr - min_vaddr);
    void *map_base = mmap(NULL, span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (map_base == MAP_FAILED)
    {
        free(phdrs);
        close(fd);
        dl__set_error("dlopen: mmap failed", found_path);
        return -1;
    }
    u64 base_bias = (u64)(uintptr_t)map_base - min_vaddr;
    for (u16 i = 0; i < ehdr.e_phnum; i++)
    {
        if (phdrs[i].p_type != PT_LOAD || phdrs[i].p_filesz == 0)
            continue;
        void *dst = (void *)(uintptr_t)(base_bias + phdrs[i].p_vaddr);
        if (read_exact_at(fd, phdrs[i].p_offset, dst, (usize)phdrs[i].p_filesz) != 0)
        {
            munmap(map_base, span);
            free(phdrs);
            close(fd);
            dl__set_error("dlopen: segment read failed", found_path);
            return -1;
        }
    }
    close(fd);
    struct dl_obj *obj = alloc_dl_slot();
    if (!obj)
    {
        munmap(map_base, span);
        free(phdrs);
        dl__set_error("dlopen: object table full", found_path);
        return -1;
    }
    obj->is_global_ = want_global;
    obj->is_nodelete_ = want_nodelete;
    obj->refcount_ = 1;
    obj->st_dev_ = has_stat ? (u64)st.st_dev : 0;
    obj->st_ino_ = has_stat ? (u64)st.st_ino : 0;
    snprintf(obj->name_, sizeof(obj->name_), "%s", found_path);
    copy_dir_of(found_path, obj->dir_, sizeof(obj->dir_));
    obj->base_bias_ = base_bias;
    obj->map_base_ = map_base;
    obj->map_span_ = span;
    obj->phdrs_ = phdrs;
    obj->owned_phdrs_ = phdrs;
    obj->phnum_ = ehdr.e_phnum;
    parse_object_dynamic(obj);
    dl_adds__++;
    if (new_queue && *new_count < new_cap)
        new_queue[(*new_count)++] = obj;
    for (int i = 0; i < obj->num_needed_offs_; i++)
    {
        const char *dep_name = dl_str_at(obj, obj->needed_offs_[i]);
        if (!dep_name || !dep_name[0])
            continue;
        struct dl_obj *dep = NULL;
        if (dl__load_locked(dep_name, obj, flags, &dep, init_queue, init_count, init_cap, new_queue, new_count, new_cap, bumped_queue, bumped_count, bumped_cap) != 0)
            return -1;
        if (obj->num_deps_ < DL_MAX_DEPS)
            obj->deps_[obj->num_deps_++] = dep;
    }
    if (apply_rela_table(obj, obj->rela_, obj->relasz_, obj->relaent_) != 0 ||
        apply_rela_table(obj, obj->jmprel_, obj->pltrelsz_, sizeof(Elf64_Rela)) != 0)
        return -1;
    if (apply_segment_protections(obj) != 0)
    {
        dl__set_error("dlopen: mprotect W^X setup failed", found_path);
        return -1;
    }
    if (init_queue && *init_count < init_cap)
        init_queue[(*init_count)++] = obj;
    *out_obj = obj;
    return 0;
}
static void run_obj_inits(struct dl_obj *obj)
{
    if (!obj || obj->is_init_done_)
        return;
    obj->is_init_done_ = true;
    if (obj->init_fn_)
        ((void (*)(void))(uintptr_t)obj->init_fn_)();
    if (obj->init_array_ && obj->init_arraysz_ > 0)
    {
        u64 cnt = obj->init_arraysz_ / sizeof(u64);
        for (u64 i = 0; i < cnt; i++)
        {
            u64 fn = obj->init_array_[i];
            if (fn && fn != (u64)-1LL)
                ((void (*)(void))(uintptr_t)fn)();
        }
    }
}
static void run_obj_finis(struct dl_obj *obj)
{
    if (!obj || obj->is_fini_done_)
        return;
    obj->is_fini_done_ = true;
    if (obj->fini_array_ && obj->fini_arraysz_ > 0)
    {
        u64 cnt = obj->fini_arraysz_ / sizeof(u64);
        for (u64 i = cnt; i > 0; i--)
        {
            u64 fn = obj->fini_array_[i - 1];
            if (fn && fn != (u64)-1LL)
                ((void (*)(void))(uintptr_t)fn)();
        }
    }
    if (obj->fini_fn_)
        ((void (*)(void))(uintptr_t)obj->fini_fn_)();
}
int dl_iterate_phdr(int (*callback)(struct dl_phdr_info *info, size_t size, void *data), void *data)
{
    if (!callback)
        return 0;
    pthread_mutex_lock(&dl_lock__);
    seed_boot_objects_locked();
    struct dl_phdr_info items[DL_MAX_OBJS];
    int count = 0;
    unsigned long long adds = dl_adds__;
    unsigned long long subs = dl_subs__;
    for (int i = 0; i < DL_MAX_OBJS && count < DL_MAX_OBJS; i++)
    {
        struct dl_obj *o = &dl_objs__[i];
        if (!o->in_use_ || !o->phdrs_)
            continue;
        items[count].dlpi_addr = (Elf64_Addr)o->base_bias_;
        items[count].dlpi_name = o->name_;
        items[count].dlpi_phdr = o->phdrs_;
        items[count].dlpi_phnum = o->phnum_;
        items[count].dlpi_adds = adds;
        items[count].dlpi_subs = subs;
        items[count].dlpi_tls_modid = (size_t)o->tls_mod_id_;
        items[count].dlpi_tls_data = NULL;
        count++;
    }
    pthread_mutex_unlock(&dl_lock__);
    for (int i = 0; i < count; i++)
    {
        int ret = callback(&items[i], sizeof(items[i]), data);
        if (ret != 0)
            return ret;
    }
    return 0;
}
struct dl_tls_index
{
    u64 ti_module_;
    u64 ti_offset_;
};
void __libc_free_tls_dtv(struct __triesta_tcb *tcb)
{
    if (!tcb)
        return;
    if (tcb->tls_dtv_)
    {
        for (u32 i = 0; i < tcb->tls_dtv_cap_; i++)
        {
            if (tcb->tls_dtv_raw_ && tcb->tls_dtv_raw_[i])
                free(tcb->tls_dtv_raw_[i]);
        }
        free(tcb->tls_dtv_);
        free(tcb->tls_dtv_raw_);
        free(tcb->tls_dtv_gen_);
        tcb->tls_dtv_ = NULL;
        tcb->tls_dtv_raw_ = NULL;
        tcb->tls_dtv_gen_ = NULL;
        tcb->tls_dtv_cap_ = 0;
    }
    if (tcb->tls_retired_)
    {
        for (u32 i = 0; i < tcb->tls_retired_cnt_; i++)
            free(tcb->tls_retired_[i]);
        free(tcb->tls_retired_);
        tcb->tls_retired_ = NULL;
        tcb->tls_retired_cnt_ = 0;
        tcb->tls_retired_cap_ = 0;
    }
}
void *__tls_get_addr(struct dl_tls_index *ti)
{
    if (!ti || ti->ti_module_ == 0ULL)
        return NULL;
    if (ti->ti_module_ == 1ULL)
    {
        u64 fs_base = 0;
        __asm__ __volatile__("mov %%fs:0, %0" : "=r"(fs_base));
        usize pt_memsz = 0;
        usize pt_align = 1;
        __libc_pt_tls_info(NULL, NULL, &pt_memsz, &pt_align);
        if (pt_align == 0 || pt_align > 4096UL || (pt_align & (pt_align - 1UL)) != 0)
            pt_align = 16;
        usize aligned_tls = (pt_memsz + pt_align - 1UL) & ~(pt_align - 1UL);
        return (void *)(uintptr_t)(fs_base - (u64)aligned_tls + ti->ti_offset_);
    }
    if (ti->ti_module_ > (u64)DL_MAX_OBJS)
        return NULL;
    u32 slot = (u32)(ti->ti_module_ - 1ULL);
    struct __triesta_tcb *tcb = __libc_cur_tcb();
    if (!tcb)
        return NULL;
    u32 cur_gen = __atomic_load_n(&dl_objs__[slot].tls_gen_, __ATOMIC_ACQUIRE);
    if (cur_gen != 0U && slot < tcb->tls_dtv_cap_ &&
        tcb->tls_dtv_[slot] && tcb->tls_dtv_gen_[slot] == cur_gen)
        return (void *)((u8 *)tcb->tls_dtv_[slot] + ti->ti_offset_);
    pthread_mutex_lock(&dl_lock__);
    seed_boot_objects_locked();
    struct dl_obj *obj = &dl_objs__[slot];
    if (!obj->in_use_ || obj->tls_memsz_ == 0)
    {
        pthread_mutex_unlock(&dl_lock__);
        return NULL;
    }
    u32 gen = __atomic_load_n(&obj->tls_gen_, __ATOMIC_ACQUIRE);
    u64 img = obj->tls_img_vaddr_;
    usize fsz = obj->tls_filesz_;
    usize msz = obj->tls_memsz_;
    usize al = obj->tls_align_;
    pthread_mutex_unlock(&dl_lock__);
    if (slot >= tcb->tls_dtv_cap_)
    {
        u32 ncap = tcb->tls_dtv_cap_ ? tcb->tls_dtv_cap_ : 16U;
        while (ncap <= slot)
            ncap *= 2U;
        if (ncap > (u32)DL_MAX_OBJS)
            ncap = (u32)DL_MAX_OBJS;
        void **ndtv = (void **)calloc(ncap, sizeof(void *));
        void **nraw = (void **)calloc(ncap, sizeof(void *));
        u32 *ngen = (u32 *)calloc(ncap, sizeof(u32));
        if (!ndtv || !nraw || !ngen)
        {
            free(ndtv);
            free(nraw);
            free(ngen);
            return NULL;
        }
        if (tcb->tls_dtv_cap_ > 0)
        {
            memcpy(ndtv, tcb->tls_dtv_, (usize)tcb->tls_dtv_cap_ * sizeof(void *));
            memcpy(nraw, tcb->tls_dtv_raw_, (usize)tcb->tls_dtv_cap_ * sizeof(void *));
            memcpy(ngen, tcb->tls_dtv_gen_, (usize)tcb->tls_dtv_cap_ * sizeof(u32));
            free(tcb->tls_dtv_);
            free(tcb->tls_dtv_raw_);
            free(tcb->tls_dtv_gen_);
        }
        tcb->tls_dtv_ = ndtv;
        tcb->tls_dtv_raw_ = nraw;
        tcb->tls_dtv_gen_ = ngen;
        tcb->tls_dtv_cap_ = ncap;
    }
    if (tcb->tls_dtv_raw_[slot])
    {
        if (tcb->tls_retired_cnt_ >= tcb->tls_retired_cap_)
        {
            u32 nrcap = tcb->tls_retired_cap_ ? (tcb->tls_retired_cap_ * 2U) : 16U;
            void **nr = (void **)realloc(tcb->tls_retired_, (usize)nrcap * sizeof(void *));
            if (nr)
            {
                tcb->tls_retired_ = nr;
                tcb->tls_retired_cap_ = nrcap;
            }
        }
        if (tcb->tls_retired_ && tcb->tls_retired_cnt_ < tcb->tls_retired_cap_)
            tcb->tls_retired_[tcb->tls_retired_cnt_++] = tcb->tls_dtv_raw_[slot];
        tcb->tls_dtv_raw_[slot] = NULL;
        tcb->tls_dtv_[slot] = NULL;
        tcb->tls_dtv_gen_[slot] = 0;
    }
    if (al < 16)
        al = 16;
    void *raw = calloc(1, msz + al);
    if (!raw)
        return NULL;
    uintptr_t aligned = ((uintptr_t)raw + (al - 1U)) & ~(uintptr_t)(al - 1U);
    if (img && fsz > 0)
        memcpy((void *)aligned, (const void *)(uintptr_t)img, fsz);
    tcb->tls_dtv_raw_[slot] = raw;
    tcb->tls_dtv_[slot] = (void *)aligned;
    tcb->tls_dtv_gen_[slot] = gen;
    return (void *)((u8 *)aligned + ti->ti_offset_);
}
void *dlopen(const char *filename, int flags)
{
    pthread_mutex_lock(&dl_lock__);
    seed_boot_objects_locked();
    if (!filename)
    {
        pthread_mutex_unlock(&dl_lock__);
        return (void *)&dl_main_handle_sentinel__;
    }
    struct dl_obj *init_queue[DL_MAX_OBJS];
    struct dl_obj *new_queue[DL_MAX_OBJS];
    struct dl_obj *bumped_queue[DL_MAX_OBJS];
    int init_count = 0;
    int new_count = 0;
    int bumped_count = 0;
    struct dl_obj *obj = NULL;
    int rc = dl__load_locked(filename, dl_objs__[0].in_use_ ? &dl_objs__[0] : NULL, flags, &obj, init_queue, &init_count, DL_MAX_OBJS, new_queue, &new_count, DL_MAX_OBJS, bumped_queue, &bumped_count, DL_MAX_OBJS);
    if (rc != 0)
    {
        for (int i = bumped_count - 1; i >= 0; i--)
        {
            if (bumped_queue[i] && bumped_queue[i]->in_use_ && bumped_queue[i]->refcount_ > 1)
                bumped_queue[i]->refcount_--;
        }
        for (int i = new_count - 1; i >= 0; i--)
        {
            if (new_queue[i] && new_queue[i]->in_use_ && !new_queue[i]->is_boot_pinned_)
            {
                dl_subs__++;
                free_unpinned_obj_slot(new_queue[i]);
            }
        }
        pthread_mutex_unlock(&dl_lock__);
        return NULL;
    }
    pthread_mutex_unlock(&dl_lock__);
    for (int i = 0; i < init_count; i++)
        run_obj_inits(init_queue[i]);
    return (void *)obj;
}
static bool is_valid_handle_locked(const struct dl_obj *h)
{
    if (!h)
        return false;
    uintptr_t p = (uintptr_t)h;
    uintptr_t lo = (uintptr_t)&dl_objs__[0];
    uintptr_t hi = (uintptr_t)&dl_objs__[DL_MAX_OBJS];
    if (p < lo || p >= hi || ((p - lo) % sizeof(struct dl_obj)) != 0)
        return false;
    return h->in_use_;
}
static bool obj_contains_pc(const struct dl_obj *obj, u64 pc)
{
    if (!obj || !obj->phdrs_)
        return false;
    for (u16 i = 0; i < obj->phnum_; i++)
    {
        const Elf64_Phdr *ph = &obj->phdrs_[i];
        if (ph->p_type != PT_LOAD || ph->p_memsz == 0)
            continue;
        u64 lo = obj->base_bias_ + ph->p_vaddr;
        u64 hi = lo + ph->p_memsz;
        if (pc >= lo && pc < hi)
            return true;
    }
    return false;
}
void *dlsym(void *handle, const char *symbol)
{
    if (!symbol || !symbol[0])
    {
        dl__set_error("dlsym: invalid symbol name", NULL);
        return NULL;
    }
    u64 caller_pc = (u64)(uintptr_t)__builtin_return_address(0);
    pthread_mutex_lock(&dl_lock__);
    seed_boot_objects_locked();
    u64 addr = 0;
    if (handle == RTLD_DEFAULT || handle == (void *)&dl_main_handle_sentinel__)
    {
        addr = lookup_global_ordered(symbol);
    }
    else if (handle == RTLD_NEXT)
    {
        u32 min_seq = 0;
        for (int i = 0; i < DL_MAX_OBJS; i++)
        {
            if (dl_objs__[i].in_use_ && obj_contains_pc(&dl_objs__[i], caller_pc))
            {
                min_seq = dl_objs__[i].load_seq_;
                break;
            }
        }
        struct dl_obj *best = NULL;
        for (int i = 0; i < DL_MAX_OBJS; i++)
        {
            struct dl_obj *o = &dl_objs__[i];
            if (!o->in_use_ || !o->is_global_ || o->load_seq_ <= min_seq)
                continue;
            if (!best || o->load_seq_ < best->load_seq_)
            {
                u64 cand = lookup_sym_in_obj(o, symbol);
                if (cand)
                {
                    best = o;
                    addr = cand;
                }
            }
        }
    }
    else
    {
        struct dl_obj *root = (struct dl_obj *)handle;
        if (!is_valid_handle_locked(root))
        {
            pthread_mutex_unlock(&dl_lock__);
            dl__set_error("dlsym: invalid handle", symbol);
            return NULL;
        }
        struct dl_obj *bfs[DL_MAX_OBJS];
        int head = 0;
        int tail = 0;
        bfs[tail++] = root;
        while (head < tail)
        {
            struct dl_obj *cur = bfs[head++];
            addr = lookup_sym_in_obj(cur, symbol);
            if (addr)
                break;
            for (int d = 0; d < cur->num_deps_; d++)
            {
                struct dl_obj *dep = cur->deps_[d];
                if (!dep || !dep->in_use_)
                    continue;
                bool seen = false;
                for (int k = 0; k < tail; k++)
                {
                    if (bfs[k] == dep)
                    {
                        seen = true;
                        break;
                    }
                }
                if (!seen && tail < DL_MAX_OBJS)
                    bfs[tail++] = dep;
            }
        }
    }
    pthread_mutex_unlock(&dl_lock__);
    if (!addr)
    {
        dl__set_error("dlsym: undefined symbol", symbol);
        return NULL;
    }
    return (void *)(uintptr_t)addr;
}
int dlclose(void *handle)
{
    if (!handle || handle == (void *)&dl_main_handle_sentinel__)
        return 0;
    pthread_mutex_lock(&dl_lock__);
    struct dl_obj *root = (struct dl_obj *)handle;
    if (!is_valid_handle_locked(root))
    {
        pthread_mutex_unlock(&dl_lock__);
        dl__set_error("dlclose: invalid handle", NULL);
        return -1;
    }
    if (root->is_boot_pinned_ || root->is_nodelete_)
    {
        if (root->refcount_ > 1)
            root->refcount_--;
        pthread_mutex_unlock(&dl_lock__);
        return 0;
    }
    struct dl_obj *fini_queue[DL_MAX_OBJS];
    int fini_count = 0;
    decref_obj_locked(root, fini_queue, &fini_count, DL_MAX_OBJS);
    pthread_mutex_unlock(&dl_lock__);
    for (int i = 0; i < fini_count; i++)
    {
        struct dl_obj *fo = fini_queue[i];
        if (fo && fo->map_base_ && fo->map_span_ > 0)
        {
            uintptr_t fstart = (uintptr_t)fo->map_base_;
            __libc_cxa_finalize_range(fstart, fstart + fo->map_span_);
        }
        run_obj_finis(fo);
    }
    if (fini_count > 0)
    {
        pthread_mutex_lock(&dl_lock__);
        for (int i = 0; i < fini_count; i++)
        {
            if (fini_queue[i] && fini_queue[i]->in_use_ && fini_queue[i]->refcount_ == 0)
            {
                dl_subs__++;
                free_unpinned_obj_slot(fini_queue[i]);
            }
        }
        pthread_mutex_unlock(&dl_lock__);
    }
    return 0;
}
char *dlerror(void)
{
    struct __triesta_tcb *tcb = __libc_cur_tcb();
    if (tcb)
    {
        if (!tcb->has_dlerror_)
            return NULL;
        tcb->has_dlerror_ = false;
        return tcb->dlerror_buf_;
    }
    if (!fallback_has_dlerror__)
        return NULL;
    fallback_has_dlerror__ = false;
    return fallback_dlerror__;
}
int dladdr(const void *addr, Dl_info *info)
{
    if (!addr || !info)
        return 0;
    memset(info, 0, sizeof(*info));
    u64 pc = (u64)(uintptr_t)addr;
    pthread_mutex_lock(&dl_lock__);
    seed_boot_objects_locked();
    const struct dl_obj *hit = NULL;
    for (int i = 0; i < DL_MAX_OBJS; i++)
    {
        if (dl_objs__[i].in_use_ && obj_contains_pc(&dl_objs__[i], pc))
        {
            hit = &dl_objs__[i];
            break;
        }
    }
    if (!hit)
    {
        pthread_mutex_unlock(&dl_lock__);
        return 0;
    }
    info->dli_fname = (hit->name_[0] != '\0') ? hit->name_ : main_exe_path__;
    info->dli_fbase = (void *)(uintptr_t)hit->base_bias_;
    u64 best_addr = 0;
    const char *best_name = NULL;
    if (hit->symtab_ && hit->strtab_)
    {
        for (u64 idx = 1; idx < hit->sym_count_; idx++)
        {
            const Elf64_Sym *sym = sym_at(hit, (u32)idx);
            if (!sym || sym->st_shndx == 0 || sym->st_name == 0)
                continue;
            if (ELF64_ST_BIND(sym->st_info) == STB_LOCAL)
                continue;
            if (hit->strsz_ && sym->st_name >= hit->strsz_)
                continue;
            u64 saddr = (sym->st_shndx == 0xFFF1U) ? sym->st_value : (hit->base_bias_ + sym->st_value);
            if (saddr > pc)
                continue;
            if (sym->st_size > 0 && pc >= saddr + sym->st_size)
                continue;
            if (!best_name || saddr >= best_addr)
            {
                best_addr = saddr;
                best_name = hit->strtab_ + sym->st_name;
            }
        }
    }
    info->dli_sname = best_name;
    info->dli_saddr = best_name ? (void *)(uintptr_t)best_addr : NULL;
    pthread_mutex_unlock(&dl_lock__);
    return 1;
}

// end