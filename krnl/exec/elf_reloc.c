// elf_reloc.c
// last updated: 27/12/2026
#include "elf_internal.h"
#include "mm/heap.h"
#include "dlib/string.h"
static int elf_apply_one_rela(u64 *pml4, u64 obj_base, u64 obj_end, u64 exec_tls_sz, u64 cur_mod_id, u64 first_lib_mod_id, const struct elf64_rela *rela, u64 symtab_vaddr, u64 syment, u64 strtab_vaddr, u64 strsz, const struct dyn_sym_cache *obj_cache, const struct loaded_shared_lib *all_libs, const struct dyn_sym_cache *const *lib_caches, int num_libs, char *sname_scratch, const char *ctx_tag)
{
    u32 type = (u32)ELF64_R_TYPE(rela->r_info_);
    u32 sym_idx = (u32)ELF64_R_SYM(rela->r_info_);
    if (type == R_X86_64_NONE)
        return 0;
    if (rela->r_offset_ > ELF_USER_VADDR_MAX - obj_base)
        return -err_noexec;
    u64 dest_vaddr = obj_base + rela->r_offset_;
    u64 rel_sz = (type == R_X86_64_32 || type == R_X86_64_32S || type == R_X86_64_PC32) ? 4ULL : ((type == R_X86_64_COPY) ? 1ULL : 8ULL);
    if (!is_elf_user_range_valid(dest_vaddr, rel_sz))
        return -err_noexec;
    if (obj_end > obj_base && (dest_vaddr < obj_base || rel_sz > obj_end - obj_base || dest_vaddr > obj_end - rel_sz))
        return -err_noexec;
    if (type == R_X86_64_RELATIVE)
    {
        u64 val = obj_base + (u64)rela->r_addend_;
        return elf__write_vmm_virt(pml4, dest_vaddr, &val, 8);
    }
    if (type == R_X86_64_DTPMOD64 && sym_idx == 0)
    {
        u64 mod_id = cur_mod_id ? cur_mod_id : 1ULL;
        return elf__write_vmm_virt(pml4, dest_vaddr, &mod_id, 8);
    }
    struct elf64_sym sym;
    memset(&sym, 0, sizeof(sym));
    if (sym_idx)
    {
        if (obj_cache && obj_cache->syms_ && sym_idx < obj_cache->sym_count_)
        {
            sym = obj_cache->syms_[sym_idx];
        }
        else if (symtab_vaddr)
        {
            u64 sym_off = (u64)sym_idx * syment;
            if (sym_off / syment != (u64)sym_idx || symtab_vaddr > ELF_USER_VADDR_MAX - sym_off || elf__read_vmm_virt(pml4, symtab_vaddr + sym_off, &sym, sizeof(struct elf64_sym)) != 0)
                return -err_noexec;
        }
    }
    u64 sym_addr = 0;
    u64 def_val = sym.st_value_;
    u64 def_mod_id = cur_mod_id ? cur_mod_id : 1ULL;
    bool is_resolved = false;
    u8 sym_bind = ELF64_ST_BIND(sym.st_info_);
    u8 sym_vis = (u8)(sym.st_other_ & 0x3U);
    bool is_exec_obj = (ctx_tag && strcmp(ctx_tag, "exec") == 0);
    bool is_local_only = is_exec_obj ? (type != R_X86_64_COPY && sym.st_shndx_ != 0) : (type != R_X86_64_COPY && sym.st_shndx_ != 0 && (sym_bind == 0 || sym_vis >= 2 || sym.st_name_ == 0));
    if (is_local_only)
    {
        sym_addr = (sym.st_shndx_ == 0xFFF1U) ? sym.st_value_ : (obj_base + sym.st_value_);
        def_val = sym.st_value_;
        def_mod_id = cur_mod_id ? cur_mod_id : 1ULL;
        is_resolved = true;
    }
    else if (sym.st_name_ && (!strsz || sym.st_name_ < strsz))
    {
        const char *sname_ptr = 0;
        if (obj_cache && obj_cache->strtab_ && sym.st_name_ < obj_cache->strsz_)
        {
            sname_ptr = obj_cache->strtab_ + sym.st_name_;
        }
        else if (sname_scratch)
        {
            elf__fetch_user_dyn_str(pml4, strtab_vaddr, strsz, sym.st_name_, sname_scratch, ELF_SYM_NAME_MAX);
            sname_ptr = sname_scratch;
        }
        if (sname_ptr)
        {
            int def_idx = -1;
            if (elf__grp_sym_info_across_libs(pml4, sname_ptr, all_libs, lib_caches, num_libs, &sym_addr, &def_val, &def_idx))
            {
                is_resolved = true;
                def_mod_id = first_lib_mod_id + (u64)def_idx;
            }
            if (!is_resolved && type != R_X86_64_COPY &&
                !is_exec_obj && sym.st_shndx_ != 0)
            {
                sym_addr = (sym.st_shndx_ == 0xFFF1U) ? sym.st_value_ : (obj_base + sym.st_value_);
                def_val = sym.st_value_;
                def_mod_id = cur_mod_id ? cur_mod_id : 1ULL;
                is_resolved = true;
            }
            if (!is_resolved && sname_ptr[0] && sym_bind != 2)
            {
                elf__log("err: unresolved symbol: ", sname_ptr, 0);
                (void)ctx_tag;
                return -err_noexec;
            }
        }
    }
    if (type == R_X86_64_DTPMOD64)
        return elf__write_vmm_virt(pml4, dest_vaddr, &def_mod_id, 8);
    if (type == R_X86_64_COPY)
    {
        u64 copy_size = sym.st_size_ ? sym.st_size_ : 8;
        if (obj_end > obj_base && (copy_size > obj_end - obj_base || dest_vaddr > obj_end - copy_size))
            return -err_noexec;
        if (sym_addr &&
            copy_size <= 16ULL * 1024ULL * 1024ULL &&
            is_elf_user_range_valid(dest_vaddr, copy_size) &&
            is_elf_user_range_valid(sym_addr, copy_size))
        {
            u8 stack_buf[256];
            u8 *heap_buf = (copy_size > sizeof(stack_buf)) ? (u8 *)malloc_kern(4096ULL) : 0;
            u8 *buf = heap_buf ? heap_buf : stack_buf;
            u64 cap = heap_buf ? 4096ULL : (u64)sizeof(stack_buf);
            u64 done = 0;
            int wres = 0;
            while (done < copy_size)
            {
                u64 chunk = copy_size - done;
                if (chunk > cap)
                    chunk = cap;
                if (elf__read_vmm_virt(pml4, sym_addr + done, buf, chunk) != 0 || elf__write_vmm_virt(pml4, dest_vaddr + done, buf, chunk) != 0)
                {
                    wres = -err_noexec;
                    break;
                }
                done += chunk;
            }
            if (heap_buf)
                mfree_kern(heap_buf);
            return wres;
        }
        return -err_noexec;
    }
    else if (is_resolved || sym_addr || sym_bind == 2)
    {
        i64 s_plus_a = (i64)sym_addr + rela->r_addend_;
        if (type == R_X86_64_GLOB_DAT || type == R_X86_64_JUMP_SLOT || type == R_X86_64_64)
        {
            u64 val = (u64)s_plus_a;
            return elf__write_vmm_virt(pml4, dest_vaddr, &val, 8);
        }
        else if (type == R_X86_64_PC32 || type == R_X86_64_PLT32)
        {
            i32 val = (i32)(s_plus_a - (i64)dest_vaddr);
            return elf__write_vmm_virt(pml4, dest_vaddr, &val, 4);
        }
        else if (type == R_X86_64_32)
        {
            u32 val = (u32)s_plus_a;
            return elf__write_vmm_virt(pml4, dest_vaddr, &val, 4);
        }
        else if (type == R_X86_64_32S)
        {
            i32 val = (i32)s_plus_a;
            return elf__write_vmm_virt(pml4, dest_vaddr, &val, 4);
        }
        else if (type == R_X86_64_DTPOFF64)
        {
            i64 tls_off = (i64)def_val + rela->r_addend_;
            u64 val = (u64)tls_off;
            return elf__write_vmm_virt(pml4, dest_vaddr, &val, 8);
        }
        else if (type == R_X86_64_TPOFF64)
        {
            u64 blk_sz = exec_tls_sz;
            i64 tp_off = (i64)def_val + rela->r_addend_ - (i64)blk_sz;
            u64 val = (u64)tp_off;
            return elf__write_vmm_virt(pml4, dest_vaddr, &val, 8);
        }
    }
    return 0;
}
int elf__apply_rela_table(u64 *pml4, u64 obj_base, u64 obj_end, u64 exec_tls_sz, u64 cur_mod_id, u64 first_lib_mod_id, u64 rela_vaddr, u64 total_sz, u64 ent_sz, u64 symtab_vaddr, u64 syment, u64 strtab_vaddr, u64 strsz, const struct dyn_sym_cache *obj_cache, const u8 *cached_rela, u64 cached_rela_sz, const struct loaded_shared_lib *all_libs, const struct dyn_sym_cache *const *lib_caches, int num_libs, const char *ctx_tag)
{
    if ((!rela_vaddr && !cached_rela) || !total_sz)
        return 0;
    if (total_sz > 16ULL * 1024ULL * 1024ULL)
        return -err_noexec;
    if (!ent_sz)
        ent_sz = sizeof(struct elf64_rela);
    if (ent_sz != sizeof(struct elf64_rela))
        return -err_noexec;
    if (!syment)
        syment = sizeof(struct elf64_sym);
    if (syment != sizeof(struct elf64_sym))
        return -err_noexec;
    u64 num_relas = total_sz / ent_sz;
    if (num_relas == 0)
        return 0;
    if (!cached_rela && (rela_vaddr > ELF_USER_VADDR_MAX - total_sz))
        return -err_noexec;
    char *sname_scratch = (obj_cache && obj_cache->strtab_) ? 0 : (char *)malloc_kern(ELF_SYM_NAME_MAX);
    int first_err = 0;
    if (cached_rela && cached_rela_sz == total_sz)
    {
        for (u64 i = 0; i < num_relas; i++)
        {
            const struct elf64_rela *rela =
                (const struct elf64_rela *)(cached_rela + (i * ent_sz));
            int r = elf_apply_one_rela(pml4, obj_base, obj_end, exec_tls_sz, cur_mod_id, first_lib_mod_id, rela, symtab_vaddr, syment, strtab_vaddr, strsz, obj_cache, all_libs, lib_caches, num_libs, sname_scratch, ctx_tag);
            if (r != 0 && first_err == 0)
                first_err = r;
        }
        if (sname_scratch)
            mfree_kern(sname_scratch);
        return first_err;
    }
    u64 batch_cap = 16384ULL;
    if (total_sz < batch_cap)
        batch_cap = total_sz;
    u64 batch_relas = batch_cap / ent_sz;
    if (batch_relas == 0)
        batch_relas = 1;
    u64 buf_bytes = batch_relas * ent_sz;
    u8 *batch_buf = (u8 *)malloc_kern(buf_bytes);
    if (batch_buf)
    {
        u64 idx = 0;
        while (idx < num_relas)
        {
            u64 count = num_relas - idx;
            if (count > batch_relas)
                count = batch_relas;
            if (elf__read_vmm_virt(pml4, rela_vaddr + (idx * ent_sz), batch_buf, count * ent_sz) != 0)
            {
                if (first_err == 0)
                    first_err = -err_noexec;
                break;
            }
            for (u64 b = 0; b < count; b++)
            {
                const struct elf64_rela *rela = (const struct elf64_rela *)(batch_buf + (b * ent_sz));
                int r = elf_apply_one_rela(pml4, obj_base, obj_end, exec_tls_sz, cur_mod_id, first_lib_mod_id, rela, symtab_vaddr, syment, strtab_vaddr, strsz, obj_cache, all_libs, lib_caches, num_libs, sname_scratch, ctx_tag);
                if (r != 0 && first_err == 0)
                    first_err = r;
            }
            idx += count;
        }
        mfree_kern(batch_buf);
    }
    else
    {
        for (u64 i = 0; i < num_relas; i++)
        {
            struct elf64_rela rela;
            if (elf__read_vmm_virt(pml4, rela_vaddr + (i * ent_sz), &rela, sizeof(struct elf64_rela)) != 0)
            {
                if (first_err == 0)
                    first_err = -err_noexec;
                break;
            }
            int r = elf_apply_one_rela(pml4, obj_base, obj_end, exec_tls_sz, cur_mod_id, first_lib_mod_id, &rela, symtab_vaddr, syment, strtab_vaddr, strsz, obj_cache, all_libs, lib_caches, num_libs, sname_scratch, ctx_tag);
            if (r != 0 && first_err == 0)
                first_err = r;
        }
    }
    if (sname_scratch)
        mfree_kern(sname_scratch);
    return first_err;
}
static inline u64 elf_reloc_bias_addr(u64 base, u64 off)
{
    if (!off || off > ELF_USER_VADDR_MAX - base)
        return 0;
    return base + off;
}
int elf__reloc_shared_lib(u64 *pml4, const struct loaded_shared_lib *lib, u64 lib_mod_id, const struct dyn_sym_cache *obj_cache, const struct shared_lib_cache_entry *cached_entry, const struct loaded_shared_lib *all_libs, const struct dyn_sym_cache *const *lib_caches, int num_libs)
{
    u64 exec_tls_sz = (all_libs && num_libs > 0) ? all_libs[0].tls_block_sz_ : 0ULL;
    u64 symtab = elf_reloc_bias_addr(lib->base_vaddr_, lib->dt_symtab_);
    u64 strtab = elf_reloc_bias_addr(lib->base_vaddr_, lib->dt_strtab_);
    int r1 = elf__apply_rela_table(pml4, lib->base_vaddr_, lib->end_vaddr_, exec_tls_sz, lib_mod_id, 1ULL, elf_reloc_bias_addr(lib->base_vaddr_, lib->dt_rela_), lib->dt_relasz_, lib->dt_relaent_, symtab, lib->dt_syment_, strtab, lib->dt_strsz_, obj_cache, cached_entry ? cached_entry->rela_buf_ : 0, cached_entry ? cached_entry->rela_sz_ : 0, all_libs, lib_caches, num_libs, lib->name_);
    int r2 = elf__apply_rela_table(pml4, lib->base_vaddr_, lib->end_vaddr_, exec_tls_sz, lib_mod_id, 1ULL, elf_reloc_bias_addr(lib->base_vaddr_, lib->dt_jmprel_), lib->dt_pltrelsz_, sizeof(struct elf64_rela), symtab, lib->dt_syment_, strtab, lib->dt_strsz_, obj_cache, cached_entry ? cached_entry->jmprel_buf_ : 0, cached_entry ? cached_entry->jmprel_sz_ : 0, all_libs, lib_caches, num_libs, lib->name_);
    return r1 != 0 ? r1 : r2;
}
void elf__fetch_obj_init(u64 *pml4, u64 base, u64 dt_init, u64 dt_init_array, u64 dt_init_arraysz, struct elf_init_fini_info *out)
{
    if (!out)
        return;
    if (dt_init && dt_init <= ELF_USER_VADDR_MAX - base && out->num_inits_ < MAX_INIT_FINI_FNS)
        out->init_fns_[out->num_inits_++] = base + dt_init;
    if (dt_init_array && dt_init_arraysz >= 8)
    {
        u64 cnt = dt_init_arraysz / 8ULL;
        if (cnt > (u64)MAX_INIT_FINI_FNS)
            cnt = (u64)MAX_INIT_FINI_FNS;
        for (u64 i = 0; i < cnt && out->num_inits_ < MAX_INIT_FINI_FNS; i++)
        {
            u64 off = i * 8ULL;
            if (dt_init_array > ELF_USER_VADDR_MAX - base || base + dt_init_array > ELF_USER_VADDR_MAX - off)
                break;
            u64 fn = 0;
            if (elf__read_vmm_virt(pml4, base + dt_init_array + off, &fn, 8) != 0)
                break;
            if (fn != 0 && fn != ~0ULL)
                out->init_fns_[out->num_inits_++] = fn;
        }
    }
}
void elf__fetch_obj_fini(u64 *pml4, u64 base, u64 dt_fini, u64 dt_fini_array, u64 dt_fini_arraysz, struct elf_init_fini_info *out)
{
    if (!out)
        return;
    if (dt_fini_array && dt_fini_arraysz >= 8)
    {
        u64 cnt = dt_fini_arraysz / 8ULL;
        if (cnt > (u64)MAX_INIT_FINI_FNS)
            cnt = (u64)MAX_INIT_FINI_FNS;
        for (u64 i = cnt; i > 0 && out->num_finis_ < MAX_INIT_FINI_FNS; i--)
        {
            u64 off = (i - 1ULL) * 8ULL;
            if (dt_fini_array > ELF_USER_VADDR_MAX - base || base + dt_fini_array > ELF_USER_VADDR_MAX - off)
                break;
            u64 fn = 0;
            if (elf__read_vmm_virt(pml4, base + dt_fini_array + off, &fn, 8) != 0)
                break;
            if (fn != 0 && fn != ~0ULL)
                out->fini_fns_[out->num_finis_++] = fn;
        }
    }
    if (dt_fini && dt_fini <= ELF_USER_VADDR_MAX - base && out->num_finis_ < MAX_INIT_FINI_FNS)
        out->fini_fns_[out->num_finis_++] = base + dt_fini;
}
void elf__parse_dyn_entries(const struct elf64_dyn *dyns, int num_dyn, struct loaded_shared_lib *out_lib, u64 *out_needed_offsets, int *out_num_needed, bool *out_has_textrel)
{
    *out_num_needed = 0;
    *out_has_textrel = false;
    for (int d = 0; d < num_dyn; d++)
    {
        if (dyns[d].d_tag_ == DT_NULL)
            break;
        switch (dyns[d].d_tag_)
        {
        case DT_NEEDED:
            if (*out_num_needed < MAX_NEEDED_DEPS)
                out_needed_offsets[(*out_num_needed)++] = dyns[d].d_un_.val_;
            break;
        case DT_STRTAB:
            out_lib->dt_strtab_ = dyns[d].d_un_.ptr_;
            break;
        case DT_SYMTAB:
            out_lib->dt_symtab_ = dyns[d].d_un_.ptr_;
            break;
        case DT_STRSZ:
            out_lib->dt_strsz_ = dyns[d].d_un_.val_;
            break;
        case DT_SYMENT:
            out_lib->dt_syment_ = dyns[d].d_un_.val_;
            break;
        case DT_HASH:
            out_lib->dt_hash_ = dyns[d].d_un_.ptr_;
            break;
        case DT_GNU_HASH:
            out_lib->dt_gnu_hash_ = dyns[d].d_un_.ptr_;
            break;
        case DT_RELA:
            out_lib->dt_rela_ = dyns[d].d_un_.ptr_;
            break;
        case DT_RELASZ:
            out_lib->dt_relasz_ = dyns[d].d_un_.val_;
            break;
        case DT_RELAENT:
            out_lib->dt_relaent_ = dyns[d].d_un_.val_;
            break;
        case DT_JMPREL:
            out_lib->dt_jmprel_ = dyns[d].d_un_.ptr_;
            break;
        case DT_PLTRELSZ:
            out_lib->dt_pltrelsz_ = dyns[d].d_un_.val_;
            break;
        case DT_INIT:
            out_lib->dt_init_ = dyns[d].d_un_.ptr_;
            break;
        case DT_FINI:
            out_lib->dt_fini_ = dyns[d].d_un_.ptr_;
            break;
        case DT_INIT_ARRAY:
            out_lib->dt_init_array_ = dyns[d].d_un_.ptr_;
            break;
        case DT_INIT_ARRAYSZ:
            out_lib->dt_init_arraysz_ = dyns[d].d_un_.val_;
            break;
        case DT_FINI_ARRAY:
            out_lib->dt_fini_array_ = dyns[d].d_un_.ptr_;
            break;
        case DT_FINI_ARRAYSZ:
            out_lib->dt_fini_arraysz_ = dyns[d].d_un_.val_;
            break;
        case DT_SONAME:
            out_lib->dt_soname_ = dyns[d].d_un_.val_;
            out_lib->has_soname_ = true;
            break;
        case DT_RPATH:
            out_lib->dt_rpath_ = dyns[d].d_un_.val_;
            out_lib->has_rpath_ = true;
            break;
        case DT_RUNPATH:
            out_lib->dt_runpath_ = dyns[d].d_un_.val_;
            out_lib->has_runpath_ = true;
            break;
        case DT_TEXTREL:
            *out_has_textrel = true;
            break;
        case DT_FLAGS:
            if (dyns[d].d_un_.val_ & DF_TEXTREL)
                *out_has_textrel = true;
            break;
        }
    }
}

// end