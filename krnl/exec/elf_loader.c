// elf_loader.c
// last updated: 27/12/2026
#include "elf_internal.h"
#include "arch/cpu.h"
#include "crypto/random.h"
#include "mm/heap.h"
#include "drivers/terminal.h"
#include "dlib/string.h"
#include "security/sandbox.h"
#include "tin/tin_handle.h"
#include "tin/tin_obj.h"
extern void cred__apply_euid_name(struct task *task, int new_euid, const char *explicit_name);
extern void elf__refresh_posix_perm(struct task *t);
static void parse_triesta_notes(struct vfs_node *node, const struct elf64_phdr *phdrs, u16 phnum, struct elf_init_fini_info *out_initfini)
{
    if (!node || !phdrs || !out_initfini)
        return;
    for (u16 i = 0; i < phnum; i++)
    {
        if (phdrs[i].p_type_ != PT_NOTE || phdrs[i].p_filesz_ == 0 || phdrs[i].p_filesz_ > 4096ULL || phdrs[i].p_offset_ > 0x7FFFFFFFULL)
            continue;
        usize sz = (usize)phdrs[i].p_filesz_;
        u8 *nbuf = (u8 *)malloc_kern(sz);
        if (!nbuf)
            return;
        int r = vfs__node_pread(node, phdrs[i].p_offset_, nbuf, (int)sz);
        if (r > 0)
        {
            usize off = 0;
            usize rsz = (usize)r;
            while (off + 12U <= rsz)
            {
                u32 namesz = *(const u32 *)(nbuf + off);
                u32 descsz = *(const u32 *)(nbuf + off + 4);
                u32 ntype = *(const u32 *)(nbuf + off + 8);
                off += 12U;
                usize name_pad = ((usize)namesz + 3U) & ~(usize)3U;
                usize desc_pad = ((usize)descsz + 3U) & ~(usize)3U;
                if (name_pad > rsz - off)
                    break;
                const char *nname = (const char *)(nbuf + off);
                off += name_pad;
                if (desc_pad > rsz - off)
                    break;
                const u8 *ndesc = nbuf + off;
                off += desc_pad;
                if (namesz == 8U && ntype == 1U && descsz == 8U &&
                    memcmp(nname, "TRIESTA", 8) == 0)
                {
                    u32 ver = *(const u32 *)ndesc;
                    u32 mask = *(const u32 *)(ndesc + 4) & 0xFFU;
                    if (ver == 1U)
                    {
                        if (out_initfini->has_note_profile_)
                            out_initfini->note_profile_ &= mask;
                        else
                        {
                            out_initfini->has_note_profile_ = true;
                            out_initfini->note_profile_ = mask;
                        }
                    }
                }
            }
        }
        mfree_kern(nbuf);
    }
}
static int write_user_virt(u64 *pml4, u64 vaddr, const void *src, u64 len)
{
    if (!is_elf_user_range_valid(vaddr, len))
        return -err_fault;
    const u8 *s = (const u8 *)src;
    u64 cached_pd_tag = ~0ULL;
    u64 *cached_pt = 0;
    while (len > 0)
    {
        u64 page_off = vaddr & 0xFFFULL;
        u64 chunk = 4096ULL - page_off;
        if (chunk > len)
            chunk = len;
        u64 pd_tag = vaddr >> 21;
        u64 *pte = (pd_tag == cached_pd_tag && cached_pt) ? &cached_pt[(vaddr >> 12) & 0x1FFULL] : 0;
        if (!pte || !(*pte & PAGE_PRESENT))
        {
            pte = vmm__fetch_pte(pml4, vaddr);
            if (!pte || !(*pte & PAGE_PRESENT))
            {
                u64 page_vaddr = vaddr & ~0xFFFULL;
                if (page_vaddr >= (ELF_USER_STACK_TOP - ELF_USER_STACK_MAX) &&
                    page_vaddr < ELF_USER_STACK_TOP)
                {
                    u64 p = (u64)pmm__malloc_page();
                    if (!p || !vmm__map_page(pml4, page_vaddr, p, PAGE_PRESENT | PAGE_WRITE | PAGE_USER | PAGE_NX))
                    {
                        if (p)
                            pmm__mfree_page((void *)p);
                        return -err_nomem;
                    }
                    pte = vmm__fetch_pte(pml4, vaddr);
                }
                if (!pte || !(*pte & PAGE_PRESENT))
                    return -err_fault;
            }
            cached_pd_tag = pd_tag;
            cached_pt = (u64 *)((u64)pte & ~0xFFFULL);
        }
        if (!(*pte & PAGE_USER))
            return -err_fault;
        u64 phys = *pte & PTE_ADDR_MASK;
        memcpy((u8 *)(phys + page_off), s, chunk);
        s += chunk;
        vaddr += chunk;
        len -= chunk;
    }
    return 0;
}
static inline void elf_wrmsr(u32 msr, u64 val)
{
    u32 lo = (u32)(val & 0xFFFFFFFFU);
    u32 hi = (u32)(val >> 32);
    __asm__ __volatile__("wrmsr" : : "c"(msr), "a"(lo), "d"(hi));
}
static int map_pt_tls(u64 *pml4, struct vfs_node *node, const struct elf64_phdr *tls_phdr, u64 *out_fs_base)
{
    *out_fs_base = 0;
    if (!tls_phdr || tls_phdr->p_memsz_ == 0 ||
        tls_phdr->p_memsz_ > 16ULL * 1024ULL * 1024ULL)
        return 0;
    u64 align = tls_phdr->p_align_ ? tls_phdr->p_align_ : 1;
    if (align > 4096ULL || (align & (align - 1ULL)) != 0)
        align = 4096ULL;
    u64 aligned_memsz = (tls_phdr->p_memsz_ + align - 1) & ~(align - 1);
    u64 tcb_align = (align < 16) ? 16 : align;
    u64 tcb_size = 64;
    u64 tls_base = 0x0F00000000ULL;
    u64 tcb_vaddr = (tls_base + aligned_memsz + tcb_align - 1) & ~(tcb_align - 1);
    u64 tls_data_vaddr = tcb_vaddr - aligned_memsz;
    u64 total_size = (tcb_vaddr + tcb_size) - tls_base;
    if (!is_elf_user_range_valid(tls_base, total_size))
        return -err_noexec;
    u32 pages = (u32)((total_size + 4095ULL) / 4096ULL);
    for (u32 i = 0; i < pages; i++)
    {
        u64 va = tls_base + ((u64)i * 4096ULL);
        u64 *existing_pte = vmm__fetch_pte(pml4, va);
        if (existing_pte && (*existing_pte & PAGE_PRESENT))
            return -err_noexec;
        u64 phys = (u64)pmm__malloc_page();
        if (!phys || !vmm__map_page(pml4, va, phys, PAGE_PRESENT | PAGE_WRITE | PAGE_USER | PAGE_NX))
        {
            if (phys)
                pmm__mfree_page((void *)phys);
            return -err_nomem;
        }
    }
    if (tls_phdr->p_filesz_ > 0)
    {
        if (tls_phdr->p_offset_ > 0x7FFFFFFFULL)
            return -err_noexec;
        u64 to_copy = tls_phdr->p_filesz_;
        if (to_copy > tls_phdr->p_memsz_)
            to_copy = tls_phdr->p_memsz_;
        u64 file_off = tls_phdr->p_offset_;
        u8 buf[1024];
        u64 copied = 0;
        while (copied < to_copy)
        {
            u64 chunk = to_copy - copied;
            if (chunk > sizeof(buf))
                chunk = sizeof(buf);
            int r = vfs__node_pread(node, file_off, buf, (int)chunk);
            if (r <= 0)
                return -err_io;
            write_user_virt(pml4, tls_data_vaddr + copied, buf, (u64)r);
            file_off += (u64)r;
            copied += (u64)r;
        }
    }
    write_user_virt(pml4, tcb_vaddr, &tcb_vaddr, sizeof(tcb_vaddr));
    *out_fs_base = tcb_vaddr;
    return 0;
}
static int load_elf_image_ex(const char *safe_path, struct vfs_node *node_opt, int envc, char *const envp[], u64 **out_pml4, u64 *out_entry, u64 *out_fs_base, struct elf_init_fini_info *out_initfini, u64 *out_stack_top, struct stat *out_st, bool *out_has_stat, struct vfs_node **out_node)
{
    *out_pml4 = 0;
    *out_entry = 0;
    *out_fs_base = 0;
    *out_stack_top = ELF_USER_STACK_TOP;
    if (out_has_stat)
        *out_has_stat = false;
    if (out_node)
        *out_node = 0;
    if (out_initfini)
    {
        out_initfini->num_inits_ = 0;
        out_initfini->num_finis_ = 0;
        out_initfini->num_dl_objs_ = 0;
        out_initfini->has_note_profile_ = false;
        out_initfini->note_profile_ = 0;
    }
    struct vfs_node *node = 0;
    bool is_owned_node = false;
    if (node_opt)
    {
        node = node_opt;
    }
    else
    {
        if (cur_task && cur_task->is_ring3_)
        {
            int ares = vfs__access_abs(safe_path, 1);
            if (ares != 0)
                return ares;
        }
        node = vfs__open_node_abs(safe_path, 0);
        if (!node)
            return -err_noent;
        is_owned_node = true;
    }
    struct elf64_ehdr header;
    if (vfs__node_pread(node, 0, (u8 *)&header, (int)sizeof(struct elf64_ehdr)) !=
        (int)sizeof(struct elf64_ehdr))
    {
        term__print("elf: failed to read header\n");
        if (is_owned_node)
            vfs__rel_node(node);
        return -err_noexec;
    }
    if (header.e_ident_[0] != 0x7F || header.e_ident_[1] != 'E' ||
        header.e_ident_[2] != 'L' || header.e_ident_[3] != 'F' ||
        header.e_ident_[4] != 2 || header.e_ident_[5] != 1 ||
        header.e_machine_ != 62 || header.e_phnum_ == 0 ||
        header.e_phnum_ > 128 ||
        header.e_phentsize_ != sizeof(struct elf64_phdr) ||
        header.e_phoff_ > 0x7FFFFFFFULL ||
        (header.e_type_ != 2U && header.e_type_ != 3U))
    {
        if (is_owned_node)
            vfs__rel_node(node);
        return -err_noexec;
    }
    bool is_et_dyn = (header.e_type_ == 3U);
    if (!is_et_dyn && !is_elf_user_range_valid(header.e_entry_, 1))
    {
        if (is_owned_node)
            vfs__rel_node(node);
        return -err_noexec;
    }
    struct stat st;
    bool has_stat = (vfs__node_stat(node, &st) == 0 && st.size_ > 0);
    if (out_st && has_stat)
        *out_st = st;
    if (out_has_stat)
        *out_has_stat = has_stat;
    struct exec_cache_entry *cached = has_stat ? elf__grp_pin_exec_cache(safe_path, &st, &header) : 0;
    u64 pie_bias = 0;
    bool is_static_pie = false;
    u64 *new_pml4 = mk_pml4();
    if (!new_pml4)
    {
        if (cached)
            elf__unpin_exec_cache(cached);
        if (is_owned_node)
            vfs__rel_node(node);
        return -err_nomem;
    }
    struct elf64_phdr *phdrs = 0;
    const struct elf64_phdr *tls_phdr = 0;
    if (cached)
    {
        if (is_et_dyn)
        {
            u64 rpage = 0;
            csprng__fetch_bytes(&rpage, sizeof(rpage));
            pie_bias = ELF_USER_VADDR_MIN + ((rpage & 0x3FFFULL) << 12);
            is_static_pie = cached->is_static_pie_;
            u64 biased_entry = pie_bias + header.e_entry_;
            if (biased_entry < pie_bias ||
                !is_elf_user_range_valid(biased_entry, 1) ||
                biased_entry >= (ELF_USER_STACK_TOP - 0x800000ULL))
            {
                elf__unpin_exec_cache(cached);
                if (is_owned_node)
                    vfs__rel_node(node);
                rm_pml4(new_pml4);
                return -err_noexec;
            }
        }
        int mres = elf__map_cached_exec(new_pml4, cached, pie_bias);
        if (mres != 0)
        {
            elf__unpin_exec_cache(cached);
            if (is_owned_node)
                vfs__rel_node(node);
            rm_pml4(new_pml4);
            return mres;
        }
        phdrs = cached->phdrs_;
        tls_phdr = cached->tls_phdr_;
    }
    else
    {
        phdrs = (struct elf64_phdr *)malloc_kern(
            header.e_phnum_ * sizeof(struct elf64_phdr));
        if (!phdrs)
        {
            if (is_owned_node)
                vfs__rel_node(node);
            rm_pml4(new_pml4);
            return -err_nomem;
        }
        int phdr_bytes = (int)(header.e_phnum_ * sizeof(struct elf64_phdr));
        if (vfs__node_pread(node, header.e_phoff_, (u8 *)phdrs, phdr_bytes) != phdr_bytes)
        {
            mfree_kern(phdrs);
            if (is_owned_node)
                vfs__rel_node(node);
            rm_pml4(new_pml4);
            return -err_noexec;
        }
        bool has_interp = false;
        for (int i = 0; i < header.e_phnum_; i++)
        {
            if (phdrs[i].p_type_ == PT_INTERP)
            {
                has_interp = true;
                break;
            }
        }
        if (is_et_dyn)
        {
            u64 rpage = 0;
            csprng__fetch_bytes(&rpage, sizeof(rpage));
            pie_bias = ELF_USER_VADDR_MIN + ((rpage & 0x3FFFULL) << 12);
            is_static_pie = !has_interp;
            u64 biased_entry = pie_bias + header.e_entry_;
            if (biased_entry < pie_bias || !is_elf_user_range_valid(biased_entry, 1) || biased_entry >= (ELF_USER_STACK_TOP - 0x800000ULL))
            {
                mfree_kern(phdrs);
                if (is_owned_node)
                    vfs__rel_node(node);
                rm_pml4(new_pml4);
                return -err_noexec;
            }
        }
        for (int i = 0; i < header.e_phnum_; i++)
        {
            struct elf64_phdr *phdr = &phdrs[i];
            if (phdr->p_type_ == PT_TLS)
            {
                tls_phdr = phdr;
                continue;
            }
            if (phdr->p_type_ != PT_LOAD)
                continue;
            u64 mem_size = phdr->p_memsz_;
            u64 file_size = phdr->p_filesz_;
            if (mem_size == 0)
                continue;
            if (file_size > mem_size)
                file_size = mem_size;
            u64 seg_vaddr = pie_bias + phdr->p_vaddr_;
            u64 page_offset = seg_vaddr & 0xFFFULL;
            if (seg_vaddr < pie_bias || !is_elf_user_range_valid(seg_vaddr, mem_size) || seg_vaddr + mem_size > (ELF_USER_STACK_TOP - 0x800000ULL) || mem_size > (256ULL * 1024ULL * 1024ULL) ||
                (page_offset + mem_size) < mem_size)
            {
                mfree_kern(phdrs);
                if (is_owned_node)
                    vfs__rel_node(node);
                rm_pml4(new_pml4);
                return -err_noexec;
            }
            u64 aligned_start = seg_vaddr & ~0xFFFULL;
            u32 pages = (u32)((page_offset + mem_size + 4095ULL) / 4096ULL);
            u64 page_flags = PAGE_PRESENT | PAGE_USER;
            if (phdr->p_flags_ & 2U)
                page_flags |= PAGE_WRITE;
            if (!(phdr->p_flags_ & 1U))
                page_flags |= PAGE_NX;
            if ((page_flags & PAGE_WRITE) && !(page_flags & PAGE_NX))
            {
                mfree_kern(phdrs);
                if (is_owned_node)
                    vfs__rel_node(node);
                rm_pml4(new_pml4);
                return -err_noexec;
            }
            for (u32 j = 0; j < pages; j++)
            {
                u64 curr_vaddr = aligned_start + ((u64)j * 4096ULL);
                u64 *existing_pte = vmm__fetch_pte(new_pml4, curr_vaddr);
                if (existing_pte && (*existing_pte & PAGE_PRESENT))
                {
                    if (((*existing_pte & PAGE_WRITE) && !(page_flags & PAGE_NX)) || (!(*existing_pte & PAGE_NX) && (page_flags & PAGE_WRITE)))
                    {
                        mfree_kern(phdrs);
                        if (is_owned_node)
                            vfs__rel_node(node);
                        rm_pml4(new_pml4);
                        return -err_noexec;
                    }
                    if (page_flags & PAGE_WRITE)
                        *existing_pte |= PAGE_WRITE;
                    if (!(page_flags & PAGE_NX))
                        *existing_pte &= ~PAGE_NX;
                }
                else
                {
                    bool full_file_pg = (file_size > 0 && curr_vaddr >= seg_vaddr && curr_vaddr + 4096ULL <= seg_vaddr + file_size);
                    u64 phys = full_file_pg ? (u64)pmm__malloc_page_raw() : (u64)pmm__malloc_page();
                    if (!phys || !vmm__map_page(new_pml4, curr_vaddr, phys, page_flags))
                    {
                        if (phys)
                            pmm__mfree_page((void *)phys);
                        mfree_kern(phdrs);
                        if (is_owned_node)
                            vfs__rel_node(node);
                        rm_pml4(new_pml4);
                        return -err_nomem;
                    }
                }
            }
            if (file_size > 0)
            {
                if (phdr->p_offset_ > 0x7FFFFFFFULL)
                {
                    mfree_kern(phdrs);
                    if (is_owned_node)
                        vfs__rel_node(node);
                    rm_pml4(new_pml4);
                    return -err_noexec;
                }
                u64 file_off = phdr->p_offset_;
                u64 remaining = file_size;
                u64 cur_dest = seg_vaddr;
                u8 stack_chunk[1024];
                usize chunk_cap = 65536;
                u8 *heap_chunk = (u8 *)malloc_kern(chunk_cap);
                u8 *chunk_buf = heap_chunk ? heap_chunk : stack_chunk;
                if (!heap_chunk)
                    chunk_cap = sizeof(stack_chunk);
                bool load_err = false;
                while (remaining > 0)
                {
                    u64 chunk = remaining > chunk_cap ? chunk_cap : remaining;
                    int r = vfs__node_pread(node, file_off, chunk_buf, (int)chunk);
                    if (r <= 0 || write_user_virt(new_pml4, cur_dest, chunk_buf, (u64)r) != 0)
                    {
                        load_err = true;
                        break;
                    }
                    file_off += (u64)r;
                    cur_dest += (u64)r;
                    remaining -= (u64)r;
                }
                if (heap_chunk)
                    mfree_kern(heap_chunk);
                if (load_err)
                {
                    mfree_kern(phdrs);
                    if (is_owned_node)
                        vfs__rel_node(node);
                    rm_pml4(new_pml4);
                    return -err_io;
                }
            }
        }
        if (has_stat)
            elf__add_exec_cache(safe_path, &st, &header, phdrs, new_pml4, pie_bias, is_static_pie);
    }
    if (out_initfini)
    {
        csprng__fetch_bytes(out_initfini->rand_bytes_, 16);
        parse_triesta_notes(node, phdrs, header.e_phnum_, out_initfini);
    }
    if (tls_phdr)
    {
        int tres = map_pt_tls(new_pml4, node, tls_phdr, out_fs_base);
        if (tres != 0)
        {
            if (cached)
                elf__unpin_exec_cache(cached);
            else
                mfree_kern(phdrs);
            if (is_owned_node)
                vfs__rel_node(node);
            rm_pml4(new_pml4);
            return tres;
        }
    }
    if (out_initfini && out_initfini->num_dl_objs_ < MAX_DL_OBJS)
    {
        struct elf_dl_obj_info *dobj =
            &out_initfini->dl_objs_[out_initfini->num_dl_objs_++];
        memset(dobj, 0, sizeof(*dobj));
        dobj->base_vaddr_ = pie_bias;
        u16 cnt = (header.e_phnum_ > MAX_DL_OBJ_PHDRS) ? MAX_DL_OBJ_PHDRS : header.e_phnum_;
        dobj->phnum_ = cnt;
        memcpy(dobj->phdrs_, phdrs, cnt * sizeof(struct elf64_phdr));
    }
    if (!is_static_pie && is_elf_dynamic(phdrs, header.e_phnum_))
    {
        int tmp_euid = cur_task ? cur_task->euid_ : 0;
        int tmp_suid = cur_task ? cur_task->suid_ : 0;
        bool dyn_secure = false;
        bool is_path_verified = has_stat;
        if (is_path_verified && node_opt)
        {
            struct stat path_st;
            if (vfs__lstat(safe_path, &path_st) != 0 || path_st.st_dev_ != st.st_dev_ || path_st.st_ino_ != st.st_ino_)
                is_path_verified = false;
        }
        elf__check_setuid_stat(safe_path, &st, is_path_verified, cur_task, &tmp_euid, &tmp_suid, &dyn_secure);
        int dres = elf__load_dyn_deps(new_pml4, node, safe_path, pie_bias, envc, envp, dyn_secure, &header, phdrs, out_initfini);
        if (dres != 0)
        {
            if (cached)
                elf__unpin_exec_cache(cached);
            else
                mfree_kern(phdrs);
            if (is_owned_node)
                vfs__rel_node(node);
            rm_pml4(new_pml4);
            return dres;
        }
    }
    if (cached)
        elf__unpin_exec_cache(cached);
    else
        mfree_kern(phdrs);
    u64 user_stack_top = ELF_USER_STACK_TOP;
    u64 stack_pages = ELF_INIT_STACK_PAGES;
    u64 stack_size = stack_pages * 4096ULL;
    for (u64 i = 0; i < stack_pages; i++)
    {
        u64 p = (u64)pmm__malloc_page();
        if (!p || !vmm__map_page(new_pml4, user_stack_top - stack_size + (i * 4096ULL), p, PAGE_PRESENT | PAGE_WRITE | PAGE_USER | PAGE_NX))
        {
            if (p)
                pmm__mfree_page((void *)p);
            if (is_owned_node)
                vfs__rel_node(node);
            rm_pml4(new_pml4);
            return -err_nomem;
        }
    }
    if (out_node && is_owned_node)
    {
        *out_node = node;
    }
    else if (out_node && node)
    {
        __sync_add_and_fetch(&node->refcount_, 1);
        *out_node = node;
    }
    else if (is_owned_node)
    {
        vfs__rel_node(node);
    }
    *out_pml4 = new_pml4;
    *out_entry = pie_bias + header.e_entry_;
    *out_stack_top = user_stack_top;
    return 0;
}
static int load_elf_image(const char *path, int envc, char *const envp[], u64 **out_pml4, u64 *out_entry, u64 *out_fs_base, struct elf_init_fini_info *out_initfini, u64 *out_stack_top, struct stat *out_st, bool *out_has_stat, struct vfs_node **out_node)
{
    return load_elf_image_ex(path, 0, envc, envp, out_pml4, out_entry, out_fs_base, out_initfini, out_stack_top, out_st, out_has_stat, out_node);
}
static int build_initial_stack(u64 *pml4, u64 stack_top, int argc, char *const argv[], int envc, char *const envp[], const struct elf_init_fini_info *initfini, int uid, int euid, int gid, int egid, bool is_secure, u64 *out_sp)
{
    u64 sp = stack_top;
    u64 init_list_ptr = 0;
    u64 fini_list_ptr = 0;
    int wrc = 0;
    if (initfini && initfini->num_inits_ > 0)
    {
        int n = initfini->num_inits_;
        u64 bytes = (u64)(n + 1) * 8ULL;
        sp -= bytes;
        init_list_ptr = sp;
        for (int i = 0; i < n; i++)
        {
            if (write_user_virt(pml4, sp + ((u64)i * 8ULL), &initfini->init_fns_[i], 8) != 0)
                wrc = -err_fault;
        }
        u64 zero = 0;
        if (write_user_virt(pml4, sp + ((u64)n * 8ULL), &zero, 8) != 0)
            wrc = -err_fault;
    }
    if (initfini && initfini->num_finis_ > 0)
    {
        int n = initfini->num_finis_;
        u64 bytes = (u64)(n + 1) * 8ULL;
        sp -= bytes;
        fini_list_ptr = sp;
        for (int i = 0; i < n; i++)
        {
            if (write_user_virt(pml4, sp + ((u64)i * 8ULL), &initfini->fini_fns_[i], 8) != 0)
                wrc = -err_fault;
        }
        u64 zero = 0;
        if (write_user_virt(pml4, sp + ((u64)n * 8ULL), &zero, 8) != 0)
            wrc = -err_fault;
    }
    u64 dl_objs_ptr = 0;
    u64 exec_phdr_ptr = 0;
    u64 exec_phnum = 0;
    if (initfini && initfini->num_dl_objs_ > 0)
    {
        struct triesta_dl_obj_aux
        {
            u64 addr_;
            u64 name_ptr_;
            u64 phdr_;
            u64 phnum_;
        };
        int dcount = initfini->num_dl_objs_;
        if (dcount > MAX_DL_OBJS)
            dcount = MAX_DL_OBJS;
        u64 name_ptrs[MAX_DL_OBJS];
        u64 phdr_ptrs[MAX_DL_OBJS];
        for (int k = 0; k < dcount; k++)
        {
            u64 nlen = (u64)strlen(initfini->dl_objs_[k].name_) + 1ULL;
            sp -= nlen;
            if (write_user_virt(pml4, sp, initfini->dl_objs_[k].name_, nlen) != 0)
                wrc = -err_fault;
            name_ptrs[k] = sp;
            sp &= ~7ULL;
            u64 pbytes = (u64)initfini->dl_objs_[k].phnum_ * sizeof(struct elf64_phdr);
            if (pbytes > 0)
            {
                sp -= pbytes;
                if (write_user_virt(pml4, sp, initfini->dl_objs_[k].phdrs_, pbytes) != 0)
                    wrc = -err_fault;
                phdr_ptrs[k] = sp;
            }
            else
            {
                phdr_ptrs[k] = 0;
            }
        }
        sp &= ~7ULL;
        sp -= (u64)(dcount + 1) * sizeof(struct triesta_dl_obj_aux);
        dl_objs_ptr = sp;
        for (int k = 0; k < dcount; k++)
        {
            struct triesta_dl_obj_aux rec;
            rec.addr_ = initfini->dl_objs_[k].base_vaddr_;
            rec.name_ptr_ = name_ptrs[k];
            rec.phdr_ = phdr_ptrs[k];
            rec.phnum_ = (u64)initfini->dl_objs_[k].phnum_;
            if (write_user_virt(pml4, dl_objs_ptr + ((u64)k * sizeof(rec)), &rec, sizeof(rec)) != 0)
                wrc = -err_fault;
        }
        struct triesta_dl_obj_aux end_rec;
        memset(&end_rec, 0, sizeof(end_rec));
        if (write_user_virt(pml4, dl_objs_ptr + ((u64)dcount * sizeof(end_rec)), &end_rec, sizeof(end_rec)) != 0)
            wrc = -err_fault;
        exec_phdr_ptr = phdr_ptrs[0];
        exec_phnum = (u64)initfini->dl_objs_[0].phnum_;
    }
    u64 *arg_ptrs = argc > 0 ? (u64 *)malloc_kern((u64)argc * 8ULL) : 0;
    u64 *env_ptrs = envc > 0 ? (u64 *)malloc_kern((u64)envc * 8ULL) : 0;
    if ((argc > 0 && !arg_ptrs) || (envc > 0 && !env_ptrs))
    {
        if (arg_ptrs)
            mfree_kern(arg_ptrs);
        if (env_ptrs)
            mfree_kern(env_ptrs);
        return -err_nomem;
    }
    for (int i = envc - 1; i >= 0; i--)
    {
        u64 len = (u64)strlen(envp[i]) + 1ULL;
        sp -= len;
        if (write_user_virt(pml4, sp, envp[i], len) != 0)
            wrc = -err_fault;
        env_ptrs[i] = sp;
    }
    for (int i = argc - 1; i >= 0; i--)
    {
        u64 len = (u64)strlen(argv[i]) + 1ULL;
        sp -= len;
        if (write_user_virt(pml4, sp, argv[i], len) != 0)
            wrc = -err_fault;
        arg_ptrs[i] = sp;
    }
    sp &= ~0xFULL;
    sp -= 16ULL;
    u64 rand_ptr = sp;
    if (initfini && write_user_virt(pml4, rand_ptr, initfini->rand_bytes_, 16) != 0)
        wrc = -err_fault;
    u64 base_addr = (initfini && initfini->num_dl_objs_ > 0) ? initfini->dl_objs_[0].base_vaddr_ : 0;
    int aux_pairs = 8;
    if (base_addr != 0)
        aux_pairs++;
    if (init_list_ptr)
        aux_pairs++;
    if (fini_list_ptr)
        aux_pairs++;
    if (dl_objs_ptr)
        aux_pairs++;
    if (exec_phdr_ptr)
        aux_pairs += 3;
    u64 total_qwords = 1ULL + (u64)argc + 1ULL + (u64)envc + 1ULL + ((u64)aux_pairs * 2ULL);
    if (total_qwords & 1ULL)
        sp -= 8ULL;
    u64 table_bytes = total_qwords * 8ULL;
    sp -= table_bytes;
    u64 cur = sp;
    u64 q_argc = (u64)argc;
    if (write_user_virt(pml4, cur, &q_argc, 8) != 0)
        wrc = -err_fault;
    cur += 8;
    for (int i = 0; i < argc; i++)
    {
        u64 p = arg_ptrs[i];
        if (write_user_virt(pml4, cur, &p, 8) != 0)
            wrc = -err_fault;
        cur += 8;
    }
    u64 zero = 0;
    if (write_user_virt(pml4, cur, &zero, 8) != 0)
        wrc = -err_fault;
    cur += 8;
    for (int i = 0; i < envc; i++)
    {
        u64 p = env_ptrs[i];
        if (write_user_virt(pml4, cur, &p, 8) != 0)
            wrc = -err_fault;
        cur += 8;
    }
    if (write_user_virt(pml4, cur, &zero, 8) != 0)
        wrc = -err_fault;
    cur += 8;
    u64 aux[2];
    if (init_list_ptr)
    {
        aux[0] = AT_TRIESTA_INITS;
        aux[1] = init_list_ptr;
        if (write_user_virt(pml4, cur, aux, 16) != 0)
            wrc = -err_fault;
        cur += 16;
    }
    if (fini_list_ptr)
    {
        aux[0] = AT_TRIESTA_FINIS;
        aux[1] = fini_list_ptr;
        if (write_user_virt(pml4, cur, aux, 16) != 0)
            wrc = -err_fault;
        cur += 16;
    }
    if (dl_objs_ptr)
    {
        aux[0] = AT_TRIESTA_DLOBJS;
        aux[1] = dl_objs_ptr;
        if (write_user_virt(pml4, cur, aux, 16) != 0)
            wrc = -err_fault;
        cur += 16;
    }
    if (exec_phdr_ptr)
    {
        aux[0] = AT_PHDR;
        aux[1] = exec_phdr_ptr;
        if (write_user_virt(pml4, cur, aux, 16) != 0)
            wrc = -err_fault;
        cur += 16;
        aux[0] = AT_PHENT;
        aux[1] = sizeof(struct elf64_phdr);
        if (write_user_virt(pml4, cur, aux, 16) != 0)
            wrc = -err_fault;
        cur += 16;
        aux[0] = AT_PHNUM;
        aux[1] = exec_phnum;
        if (write_user_virt(pml4, cur, aux, 16) != 0)
            wrc = -err_fault;
        cur += 16;
    }
    aux[0] = AT_UID;
    aux[1] = (u64)(u32)uid;
    if (write_user_virt(pml4, cur, aux, 16) != 0)
        wrc = -err_fault;
    cur += 16;
    aux[0] = AT_EUID;
    aux[1] = (u64)(u32)euid;
    if (write_user_virt(pml4, cur, aux, 16) != 0)
        wrc = -err_fault;
    cur += 16;
    aux[0] = AT_GID;
    aux[1] = (u64)(u32)gid;
    if (write_user_virt(pml4, cur, aux, 16) != 0)
        wrc = -err_fault;
    cur += 16;
    aux[0] = AT_EGID;
    aux[1] = (u64)(u32)egid;
    if (write_user_virt(pml4, cur, aux, 16) != 0)
        wrc = -err_fault;
    cur += 16;
    aux[0] = AT_SECURE;
    aux[1] = (u64)(is_secure ? 1 : 0);
    if (write_user_virt(pml4, cur, aux, 16) != 0)
        wrc = -err_fault;
    cur += 16;
    aux[0] = AT_PAGESZ;
    aux[1] = 4096;
    if (write_user_virt(pml4, cur, aux, 16) != 0)
        wrc = -err_fault;
    cur += 16;
    aux[0] = 25;
    aux[1] = rand_ptr;
    if (write_user_virt(pml4, cur, aux, 16) != 0)
        wrc = -err_fault;
    cur += 16;
    if (base_addr != 0)
    {
        aux[0] = AT_BASE;
        aux[1] = base_addr;
        if (write_user_virt(pml4, cur, aux, 16) != 0)
            wrc = -err_fault;
        cur += 16;
    }
    aux[0] = AT_NULL;
    aux[1] = 0;
    if (write_user_virt(pml4, cur, aux, 16) != 0)
        wrc = -err_fault;
    if (arg_ptrs)
        mfree_kern(arg_ptrs);
    if (env_ptrs)
        mfree_kern(env_ptrs);
    if (wrc != 0)
        return wrc;
    *out_sp = sp;
    return 0;
}
static int alloc_scrubbed_envp(bool is_secure, int envc, char *const envp[], char ***out_clean, char *const **out_eff, int *out_effc)
{
    *out_clean = 0;
    *out_eff = envp;
    *out_effc = envc;
    if (!is_secure || envc <= 0 || !envp)
        return 0;
    char **clean = (char **)malloc_kern((u64)envc * sizeof(char *));
    if (!clean)
        return -err_nomem;
    int ce = 0;
    for (int i = 0; i < envc; i++)
    {
        if (!is_elf_unsafe_env(envp[i]))
            clean[ce++] = envp[i];
    }
    *out_clean = clean;
    *out_eff = clean;
    *out_effc = ce;
    return 0;
}
struct task *elf__load_exec(const char *path, const char *args)
{
    char safe_path[256];
    if (vfs__resolve_canon(path, true, safe_path, (int)sizeof(safe_path)) != 0)
        return 0;
    u64 *new_pml4 = 0;
    u64 entry = 0;
    u64 fs_base = 0;
    u64 stack_top = ELF_USER_STACK_TOP;
    struct elf_init_fini_info *initfini =
        (struct elf_init_fini_info *)malloc_kern_raw(sizeof(struct elf_init_fini_info));
    if (!initfini)
        return 0;
    struct stat exec_st;
    bool has_stat = false;
    struct vfs_node *exec_node = 0;
    if (load_elf_image(safe_path, 0, 0, &new_pml4, &entry, &fs_base, initfini, &stack_top, &exec_st, &has_stat, &exec_node) != 0)
    {
        mfree_kern(initfini);
        return 0;
    }
    int sp_euid = cur_task ? cur_task->euid_ : 0;
    int sp_suid = cur_task ? cur_task->suid_ : 0;
    bool sp_secure = false;
    elf__check_setuid_stat(safe_path, &exec_st, has_stat, cur_task, &sp_euid, &sp_suid, &sp_secure);
    u64 initial_rsp = 0;
    if (build_initial_stack(new_pml4, stack_top, 0, 0, 0, 0, initfini, cur_task ? cur_task->uid_ : 0, sp_euid, cur_task ? cur_task->gid_ : 0, cur_task ? cur_task->egid_ : 0, sp_secure, &initial_rsp) != 0)
    {
        if (exec_node)
            vfs__rel_node(exec_node);
        mfree_kern(initfini);
        rm_pml4(new_pml4);
        return 0;
    }
    bool has_note = initfini->has_note_profile_;
    u32 note_prof = initfini->note_profile_;
    mfree_kern(initfini);
    struct task *t = mk_task((void (*)())entry, 1, initial_rsp, (u64)new_pml4);
    if (!t)
    {
        if (exec_node)
            vfs__rel_node(exec_node);
        rm_pml4(new_pml4);
        return 0;
    }
    struct task_vm *vm = task_vm__create((u64)new_pml4, t->pid_, 0x800000000ULL, 0x1000000000ULL);
    if (!vm)
    {
        if (exec_node)
            vfs__rel_node(exec_node);
        rm_task(t);
        return 0;
    }
    t->vm_ = vm;
    t->heap_end_ = 0x800000000ULL;
    t->mmap_end_ = 0x1000000000ULL;
    t->user_fs_base_ = fs_base;
    const char *parent_cwd = vfs__getcwd();
    if (parent_cwd && parent_cwd[0])
    {
        strncpy(t->cwd_, parent_cwd, 255);
        t->cwd_[255] = '\0';
    }
    else
    {
        strcpy(t->cwd_, "/Users/Common");
    }
    struct vfs_node **parent_fds = vfs__fetch_cur_fds();
    u8 *parent_fd_flags = cur_task ? task__fd_flags(cur_task) : 0;
    struct vfs_node **child_fds = task__fds(t);
    u8 *child_fd_flags = task__fd_flags(t);
    if (parent_fds && child_fds)
        vfs__clone_fds_cloexec(child_fds, child_fd_flags, parent_fds, parent_fd_flags);
    elf__apply_setuid_and_posix_stat(t, cur_task, safe_path, exec_node, &exec_st, has_stat);
    if (exec_node)
        vfs__rel_node(exec_node);
    if (has_note)
    {
        u32 eff_note = sandbox__expand_legacy_mask(note_prof);
        t->pledge_flags_ = t->is_pledge_active_ ? (t->pledge_flags_ & eff_note) : eff_note;
        t->is_pledge_active_ = true;
    }
    const char *effective_cmd = (args && args[0]) ? args : path;
    strncpy(t->cmdline_, effective_cmd, sizeof(t->cmdline_) - 1);
    t->cmdline_[sizeof(t->cmdline_) - 1] = '\0';
    strncpy(t->exe_path_, safe_path, sizeof(t->exe_path_) - 1);
    t->exe_path_[sizeof(t->exe_path_) - 1] = '\0';
    task__enq(t);
    return t;
}
int elf__load_exec_from_node_ex(struct vfs_node *exe_node, const char *label, int argc, char *const argv[], int envc, char *const envp[], u32 profile_mask, const struct elf_spawn_cred *cred, struct task **out_task)
{
    if (!exe_node || !out_task)
        return -err_inval;
    *out_task = 0;
    u64 *new_pml4 = 0;
    u64 entry = 0;
    u64 fs_base = 0;
    u64 stack_top = ELF_USER_STACK_TOP;
    struct elf_init_fini_info *initfini =
        (struct elf_init_fini_info *)malloc_kern_raw(sizeof(struct elf_init_fini_info));
    if (!initfini)
        return -err_nomem;
    const char *eff_label = (label && label[0]) ? label : "/System/Commands/tin";
    struct stat exec_st;
    bool has_stat = false;
    int lres = load_elf_image_ex(eff_label, exe_node, envc, envp, &new_pml4, &entry, &fs_base, initfini, &stack_top, &exec_st, &has_stat, 0);
    if (lres != 0)
    {
        mfree_kern(initfini);
        return lres;
    }
    bool allow_node_setuid = has_stat;
    if (allow_node_setuid)
    {
        struct stat path_st;
        if (vfs__lstat(eff_label, &path_st) != 0 || path_st.st_dev_ != exec_st.st_dev_ || path_st.st_ino_ != exec_st.st_ino_)
            allow_node_setuid = false;
    }
    int sp_uid = (cred && cred->set_cred_) ? (int)cred->uid_ : (cur_task ? cur_task->uid_ : 0);
    int sp_gid = (cred && cred->set_cred_) ? (int)cred->gid_ : (cur_task ? cur_task->gid_ : 0);
    int sp_euid = (cred && cred->set_cred_) ? sp_uid : (cur_task ? cur_task->euid_ : 0);
    int sp_egid = (cred && cred->set_cred_) ? sp_gid : (cur_task ? cur_task->egid_ : 0);
    int sp_suid = (cred && cred->set_cred_) ? sp_uid : (cur_task ? cur_task->suid_ : 0);
    bool sp_secure = false;
    if (!(cred && cred->set_cred_) && allow_node_setuid)
        elf__check_setuid_stat(eff_label, &exec_st, true, cur_task, &sp_euid, &sp_suid, &sp_secure);
    char **clean_envp = 0;
    char *const *eff_envp = envp;
    int eff_envc = envc;
    if (alloc_scrubbed_envp(sp_secure, envc, envp, &clean_envp, &eff_envp, &eff_envc) != 0)
    {
        mfree_kern(initfini);
        rm_pml4(new_pml4);
        return -err_nomem;
    }
    u64 initial_rsp = 0;
    int sres = build_initial_stack(new_pml4, stack_top, argc, argv, eff_envc, eff_envp, initfini, sp_uid, sp_euid, sp_gid, sp_egid, sp_secure, &initial_rsp);
    if (clean_envp)
        mfree_kern(clean_envp);
    if (sres != 0)
    {
        mfree_kern(initfini);
        rm_pml4(new_pml4);
        return sres;
    }
    bool has_note = initfini->has_note_profile_;
    u32 note_prof = initfini->note_profile_;
    mfree_kern(initfini);
    struct task *t = mk_task((void (*)())entry, 1, initial_rsp, (u64)new_pml4);
    if (!t)
    {
        rm_pml4(new_pml4);
        return -err_nomem;
    }
    struct task_vm *vm = task_vm__create((u64)new_pml4, t->pid_, 0x800000000ULL, 0x1000000000ULL);
    if (!vm)
    {
        rm_task(t);
        return -err_nomem;
    }
    t->vm_ = vm;
    t->heap_end_ = 0x800000000ULL;
    t->mmap_end_ = 0x1000000000ULL;
    t->user_fs_base_ = fs_base;
    t->is_tin_proc_ = true;
    const char *parent_cwd = vfs__getcwd();
    if (parent_cwd && parent_cwd[0])
    {
        strncpy(t->cwd_, parent_cwd, 255);
        t->cwd_[255] = '\0';
    }
    else
    {
        strcpy(t->cwd_, "/Users/Common");
    }
    struct stat apply_st = exec_st;
    if (!allow_node_setuid)
        apply_st.mode_ &= ~06000U;
    elf__apply_setuid_and_posix_stat(t, cur_task, eff_label, exe_node, &apply_st, has_stat);
    if (cred && cred->set_cred_)
    {
        t->uid_ = sp_uid;
        t->euid_ = sp_euid;
        t->suid_ = sp_suid;
        t->gid_ = sp_gid;
        t->egid_ = sp_egid;
        t->sgid_ = sp_egid;
        t->ngroups_ = 0;
        memset(t->groups_, 0, sizeof(t->groups_));
        cred__apply_euid_name(t, t->euid_, 0);
        elf__refresh_posix_perm(t);
    }
    if (cred && cred->new_pgroup_)
    {
        t->pgid_ = t->pid_;
        t->sid_ = t->pid_;
    }
    if (cred && cred->set_root_)
    {
        strncpy(t->root_dir_, cred->root_dir_, sizeof(t->root_dir_) - 1);
        t->root_dir_[sizeof(t->root_dir_) - 1] = '\0';
    }
    if (cred && cred->set_cwd_)
    {
        strncpy(t->cwd_, cred->cwd_, sizeof(t->cwd_) - 1);
        t->cwd_[sizeof(t->cwd_) - 1] = '\0';
    }
    if (cur_task && cur_task->is_pledge_active_)
    {
        t->pledge_flags_ = t->is_pledge_active_ ? (t->pledge_flags_ & cur_task->pledge_flags_) : cur_task->pledge_flags_;
        t->is_pledge_active_ = true;
    }
    if (has_note)
    {
        u32 eff_note = sandbox__expand_legacy_mask(note_prof);
        t->pledge_flags_ = t->is_pledge_active_ ? (t->pledge_flags_ & eff_note) : eff_note;
        t->is_pledge_active_ = true;
    }
    if (profile_mask != 0)
    {
        u32 eff_prof = sandbox__expand_legacy_mask(profile_mask);
        t->pledge_flags_ = t->is_pledge_active_ ? (t->pledge_flags_ & eff_prof) : eff_prof;
        t->is_pledge_active_ = true;
    }
    strncpy(t->cmdline_, (argc > 0 && argv && argv[0]) ? argv[0] : eff_label, sizeof(t->cmdline_) - 1);
    t->cmdline_[sizeof(t->cmdline_) - 1] = '\0';
    if (vfs__resolve_canon(eff_label, true, t->exe_path_, (int)sizeof(t->exe_path_)) != 0)
    {
        strncpy(t->exe_path_, eff_label, sizeof(t->exe_path_) - 1);
        t->exe_path_[sizeof(t->exe_path_) - 1] = '\0';
    }
    *out_task = t;
    return 0;
}
int elf__load_exec_from_node(struct vfs_node *exe_node, const char *label, int argc, char *const argv[], int envc, char *const envp[], u32 profile_mask, struct task **out_task)
{
    return elf__load_exec_from_node_ex(exe_node, label, argc, argv, envc, envp, profile_mask, 0, out_task);
}
static bool probe_shebang(const char *safe_path, char *out_interp, usize interp_cap, char *out_arg, usize arg_cap)
{
    if (!safe_path || !out_interp || interp_cap < 4 || !out_arg || arg_cap < 2)
        return false;
    out_interp[0] = '\0';
    out_arg[0] = '\0';
    struct vfs_node *node = vfs__open_node_abs(safe_path, 0);
    if (!node)
        return false;
    char hdr[1024];
    int n = vfs__node_pread(node, 0, (u8 *)hdr, (int)sizeof(hdr) - 1);
    vfs__rel_node(node);
    if (n < 3 || hdr[0] != '#' || hdr[1] != '!')
        return false;
    if (cur_task && cur_task->is_ring3_ && vfs__access_abs(safe_path, 1) != 0)
        return false;
    hdr[n] = '\0';
    int end = 2;
    while (end < n && hdr[end] != '\n' && hdr[end] != '\r')
        end++;
    hdr[end] = '\0';
    char *p = hdr + 2;
    while (*p == ' ' || *p == '\t')
        p++;
    if (!*p)
        return false;
    char *istart = p;
    while (*p && *p != ' ' && *p != '\t')
        p++;
    usize ilen = (usize)(p - istart);
    if (ilen == 0 || ilen >= interp_cap)
        return false;
    memcpy(out_interp, istart, ilen);
    out_interp[ilen] = '\0';
    while (*p == ' ' || *p == '\t')
        p++;
    if (*p)
    {
        char *aend = p + strlen(p);
        while (aend > p && (aend[-1] == ' ' || aend[-1] == '\t'))
            aend--;
        usize alen = (usize)(aend - p);
        if (alen >= arg_cap)
            alen = arg_cap - 1;
        memcpy(out_arg, p, alen);
        out_arg[alen] = '\0';
    }
    return true;
}
int elf__execve_cur(const char *path, int argc, char *const argv[], int envc, char *const envp[], const char *flat_cmdline)
{
    if (!cur_task || !cur_task->is_ring3_)
        return -err_perm;
    if (argc <= 0 || !argv || !argv[0])
        return -err_inval;
    char *cur_safe = vfs__path_alloc();
    char *sb_interp = vfs__path_alloc();
    char *sb_arg = vfs__path_alloc();
    char *next_safe = vfs__path_alloc();
    if (!cur_safe || !sb_interp || !sb_arg || !next_safe)
    {
        vfs__path_free(cur_safe);
        vfs__path_free(sb_interp);
        vfs__path_free(sb_arg);
        vfs__path_free(next_safe);
        return -err_nomem;
    }
    int cres = vfs__resolve_canon(path, true, cur_safe, VFS_PATH_MAX);
    if (cres != 0)
    {
        vfs__path_free(cur_safe);
        vfs__path_free(sb_interp);
        vfs__path_free(sb_arg);
        vfs__path_free(next_safe);
        return cres;
    }
    if (is_vfs_path_noexec(cur_safe))
    {
        vfs__path_free(cur_safe);
        vfs__path_free(sb_interp);
        vfs__path_free(sb_arg);
        vfs__path_free(next_safe);
        return -err_acces;
    }
    char **sb_argv = 0;
    char *sb_strs[12];
    int sb_str_cnt = 0;
    int eff_argc = argc;
    char *const *eff_argv = argv;
    const char *script_arg = path;
    for (int sb_depth = 0; sb_depth < 4; sb_depth++)
    {
        if (!probe_shebang(cur_safe, sb_interp, VFS_PATH_MAX, sb_arg, VFS_PATH_MAX))
            break;
        int uerr = -err_acces;
        if (!is_unveil_canon_ok(cur_task, sb_interp, true, UNVEIL_READ | UNVEIL_EXEC, &uerr))
        {
            for (int k = 0; k < sb_str_cnt; k++)
                mfree_kern(sb_strs[k]);
            if (sb_argv)
                mfree_kern(sb_argv);
            vfs__path_free(cur_safe);
            vfs__path_free(sb_interp);
            vfs__path_free(sb_arg);
            vfs__path_free(next_safe);
            return uerr;
        }
        int icres = vfs__resolve_canon(sb_interp, true, next_safe, VFS_PATH_MAX);
        if (icres != 0 || is_vfs_path_noexec(next_safe))
        {
            for (int k = 0; k < sb_str_cnt; k++)
                mfree_kern(sb_strs[k]);
            if (sb_argv)
                mfree_kern(sb_argv);
            vfs__path_free(cur_safe);
            vfs__path_free(sb_interp);
            vfs__path_free(sb_arg);
            vfs__path_free(next_safe);
            return (icres != 0) ? icres : -err_acces;
        }
        usize ilen = strlen(sb_interp) + 1;
        char *idup = (char *)malloc_kern(ilen);
        char *adup = 0;
        if (sb_arg[0])
            adup = (char *)malloc_kern(strlen(sb_arg) + 1);
        int extra = sb_arg[0] ? 2 : 1;
        int new_argc = extra + eff_argc;
        char **new_argv = (char **)malloc_kern((usize)(new_argc + 1) * sizeof(char *));
        if (!idup || (sb_arg[0] && !adup) || !new_argv)
        {
            if (idup)
                mfree_kern(idup);
            if (adup)
                mfree_kern(adup);
            if (new_argv)
                mfree_kern(new_argv);
            for (int k = 0; k < sb_str_cnt; k++)
                mfree_kern(sb_strs[k]);
            if (sb_argv)
                mfree_kern(sb_argv);
            vfs__path_free(cur_safe);
            vfs__path_free(sb_interp);
            vfs__path_free(sb_arg);
            vfs__path_free(next_safe);
            return -err_nomem;
        }
        memcpy(idup, sb_interp, ilen);
        sb_strs[sb_str_cnt++] = idup;
        if (adup)
        {
            memcpy(adup, sb_arg, strlen(sb_arg) + 1);
            sb_strs[sb_str_cnt++] = adup;
        }
        int idx = 0;
        new_argv[idx++] = idup;
        if (adup)
            new_argv[idx++] = adup;
        new_argv[idx++] = (char *)script_arg;
        for (int i = 1; i < eff_argc; i++)
            new_argv[idx++] = eff_argv[i];
        new_argv[idx] = 0;
        if (sb_argv)
            mfree_kern(sb_argv);
        sb_argv = new_argv;
        eff_argc = new_argc;
        eff_argv = sb_argv;
        strcpy(cur_safe, next_safe);
        script_arg = idup;
    }
    vfs__path_free(sb_interp);
    vfs__path_free(sb_arg);
    vfs__path_free(next_safe);
    const char *exec_path = cur_safe;
    u64 *new_pml4 = 0;
    u64 entry = 0;
    u64 fs_base = 0;
    u64 stack_top = ELF_USER_STACK_TOP;
    struct elf_init_fini_info *initfini =
        (struct elf_init_fini_info *)malloc_kern_raw(sizeof(struct elf_init_fini_info));
    if (!initfini)
    {
        for (int k = 0; k < sb_str_cnt; k++)
            mfree_kern(sb_strs[k]);
        if (sb_argv)
            mfree_kern(sb_argv);
        vfs__path_free(cur_safe);
        return -err_nomem;
    }
    struct stat exec_st;
    bool has_stat = false;
    struct vfs_node *exec_node = 0;
    int lres = load_elf_image(exec_path, envc, envp, &new_pml4, &entry, &fs_base, initfini, &stack_top, &exec_st, &has_stat, &exec_node);
    if (lres != 0)
    {
        for (int k = 0; k < sb_str_cnt; k++)
            mfree_kern(sb_strs[k]);
        if (sb_argv)
            mfree_kern(sb_argv);
        vfs__path_free(cur_safe);
        mfree_kern(initfini);
        return lres;
    }
    int new_euid = cur_task->euid_;
    int new_suid = cur_task->suid_;
    bool is_secure = false;
    elf__check_setuid_stat(exec_path, &exec_st, has_stat, cur_task, &new_euid, &new_suid, &is_secure);
    char **clean_envp = 0;
    char *const *eff_envp = envp;
    int eff_envc = envc;
    if (alloc_scrubbed_envp(is_secure, envc, envp, &clean_envp, &eff_envp, &eff_envc) != 0)
    {
        if (exec_node)
            vfs__rel_node(exec_node);
        for (int k = 0; k < sb_str_cnt; k++)
            mfree_kern(sb_strs[k]);
        if (sb_argv)
            mfree_kern(sb_argv);
        vfs__path_free(cur_safe);
        mfree_kern(initfini);
        rm_pml4(new_pml4);
        return -err_nomem;
    }
    u64 initial_rsp = 0;
    int sres = build_initial_stack(
        new_pml4, stack_top, eff_argc, eff_argv, eff_envc, eff_envp, initfini,
        cur_task->uid_, new_euid, cur_task->gid_, cur_task->egid_, is_secure, &initial_rsp);
    if (clean_envp)
        mfree_kern(clean_envp);
    for (int k = 0; k < sb_str_cnt; k++)
        mfree_kern(sb_strs[k]);
    if (sb_argv)
        mfree_kern(sb_argv);
    bool has_note = initfini->has_note_profile_;
    u32 note_prof = initfini->note_profile_;
    mfree_kern(initfini);
    if (sres != 0)
    {
        if (exec_node)
            vfs__rel_node(exec_node);
        vfs__path_free(cur_safe);
        rm_pml4(new_pml4);
        return sres;
    }
    if (cur_task->vm_ && __atomic_load_n(&cur_task->vm_->refcount_, __ATOMIC_ACQUIRE) > 1)
    {
        int qrc = task__exec_quiesce_threads();
        if (qrc != 0)
        {
            if (exec_node)
                vfs__rel_node(exec_node);
            vfs__path_free(cur_safe);
            rm_pml4(new_pml4);
            return qrc;
        }
    }
    vfs__close_cloexec_cur();
    void (**cur_handlers)(int) = task__sig_handlers(cur_task);
    void (**cur_restorers)(void) = task__sig_restorers(cur_task);
    u32 *cur_masks = task__sig_action_masks(cur_task);
    int *cur_aflags = task__sig_action_flags(cur_task);
    for (int s = 0; s < 32; s++)
    {
        if (cur_handlers[s] != (void (*)(int))1)
            cur_handlers[s] = 0;
        cur_restorers[s] = 0;
        cur_masks[s] = 0;
        cur_aflags[s] = 0;
    }
    if (cur_task->vm_)
        cur_task->vm_->group_exit_sig_ = 0;
    cur_task->sig_depth_ = 0;
    u64 *old_pml4 = (u64 *)cur_task->cr3_;
    cur_task->entry_ = (void (*)(void))entry;
    cur_task->heap_end_ = 0x800000000ULL;
    cur_task->mmap_end_ = 0x1000000000ULL;
    if (cur_task->vm_)
    {
        mmap__flush_vm_range(cur_task->vm_, old_pml4, 0, 0, true);
        mmap__release_vmas(cur_task->vm_);
        tin_mem__release_vm(cur_task->vm_);
        if (cur_task->vm_->handles_)
        {
            hnd__table_destroy(cur_task->vm_->handles_);
            cur_task->vm_->handles_ = 0;
        }
        cur_task->vm_->tin_sysinfo_va_ = 0;
        irq_flags_t vmf;
        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vmf);
        cur_task->vm_->cr3_ = (u64)new_pml4;
        cur_task->vm_->heap_end_ = 0x800000000ULL;
        cur_task->vm_->mmap_end_ = 0x1000000000ULL;
        cur_task->vm_->is_exec_in_progress_ = false;
        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vmf);
    }
    const char *cmd = (flat_cmdline && flat_cmdline[0]) ? flat_cmdline : path;
    strncpy(cur_task->cmdline_, cmd, sizeof(cur_task->cmdline_) - 1);
    cur_task->cmdline_[sizeof(cur_task->cmdline_) - 1] = '\0';
    strncpy(cur_task->exe_path_, exec_path, sizeof(cur_task->exe_path_) - 1);
    cur_task->exe_path_[sizeof(cur_task->exe_path_) - 1] = '\0';
    elf__apply_setuid_and_posix_stat(cur_task, cur_task, exec_path, exec_node, &exec_st, has_stat);
    vfs__path_free(cur_safe);
    if (exec_node)
        vfs__rel_node(exec_node);
    if (has_note)
    {
        u32 eff_note = sandbox__expand_legacy_mask(note_prof);
        cur_task->pledge_flags_ = cur_task->is_pledge_active_ ? (cur_task->pledge_flags_ & eff_note) : eff_note;
        cur_task->is_pledge_active_ = true;
    }
    irq_flags_t ef = irq_save();
    cur_task->user_fs_base_ = fs_base;
    cur_task->user_gs_base_ = 0;
    elf_wrmsr(0xC0000100U, fs_base);
    elf_wrmsr(0xC0000102U, 0);
    fpu__init_task(cur_task->fpu_state_);
    fpu__restore(cur_task->fpu_state_);
    cur_task->cr3_ = (u64)new_pml4;
    vmm__set_pml4(new_pml4);
    irq_restore(ef);
    if (old_pml4)
    {
        smp__tlb_shootdown((u64)old_pml4, 0);
        rm_pml4(old_pml4);
    }
    u64 *kstack = (u64 *)cur_task->kernel_stack_;
    kstack[-1] = initial_rsp;
    kstack[-2] = 0x202ULL;
    kstack[-3] = entry;
    for (int r = 5; r <= 16; r++)
        kstack[-r] = 0;
    cur_task->sigret_rcx_ = 0;
    cur_task->sigret_r11_ = 0;
    cur_task->is_sigret_iretq_ = true;
    return 0;
}

// end