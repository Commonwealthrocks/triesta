// elf_dyn_load.c
// last updated: 26/12/2026
#include "elf_internal.h"
#include "mm/heap.h"
#include "dlib/string.h"
#include "security/sandbox.h"
bool is_elf_dynamic(const struct elf64_phdr *phdrs, int phnum)
{
    if (!phdrs)
        return false;
    for (int i = 0; i < phnum; i++)
    {
        if (phdrs[i].p_type_ == PT_DYNAMIC)
            return true;
    }
    return false;
}
static void dyn_copy_parent_dir(const char *path, char *out_dir, usize cap)
{
    if (!out_dir || cap < 2)
        return;
    if (!path || !path[0])
    {
        out_dir[0] = '/';
        out_dir[1] = '\0';
        return;
    }
    const char *last = 0;
    for (const char *p = path; *p; p++)
    {
        if (*p == '/')
            last = p;
    }
    if (!last || last == path)
    {
        out_dir[0] = '/';
        out_dir[1] = '\0';
        return;
    }
    usize len = (usize)(last - path);
    if (len >= cap)
        len = cap - 1;
    memcpy(out_dir, path, len);
    out_dir[len] = '\0';
}
static const char *find_env_val(int envc, char *const envp[], const char *key)
{
    if (envc <= 0 || !envp || !key)
        return 0;
    usize klen = strlen(key);
    for (int i = 0; i < envc; i++)
    {
        if (!envp[i])
            continue;
        if (strncmp(envp[i], key, klen) == 0 && envp[i][klen] == '=')
            return envp[i] + klen + 1;
    }
    return 0;
}
static struct vfs_node *try_open_lib_path(const char *cand, char *out_path, usize found_cap, int *out_err)
{
    if (!cand || !cand[0] || !out_path || found_cap < 4)
    {
        if (out_err)
            *out_err = -err_inval;
        return 0;
    }
    char canon[300];
    int cres = vfs__resolve_canon(cand, true, canon, (int)sizeof(canon));
    if (cres != 0)
    {
        if (out_err)
            *out_err = cres;
        return 0;
    }
    if (!is_unveil_ok(cur_task, canon, UNVEIL_READ))
    {
        if (out_err)
            *out_err = -err_acces;
        return 0;
    }
    struct vfs_node *node = vfs__open_node_abs(canon, 0);
    if (node)
    {
        strncpy(out_path, canon, found_cap - 1);
        out_path[found_cap - 1] = '\0';
        if (out_err)
            *out_err = 0;
        return node;
    }
    if (out_err)
        *out_err = -err_noent;
    return 0;
}
static bool expand_origin_dir(const char *seg, usize seg_len, const char *origin, bool allow_origin, char *out_dir, usize cap)
{
    if (!out_dir || cap < 2)
        return false;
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
static struct vfs_node *try_open_lib_in_list(const char *list, const char *origin, bool allow_origin, bool is_secure, const char *lib_name, char *out_path, usize found_cap)
{
    if (!list || !list[0])
        return 0;
    usize lib_len = strlen(lib_name);
    const char *p = list;
    while (*p)
    {
        const char *colon = p;
        while (*colon && *colon != ':')
            colon++;
        usize seg_len = (usize)(colon - p);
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
            ok = expand_origin_dir(p, seg_len, origin, allow_origin, dir_buf, sizeof(dir_buf));
        }
        if (ok && is_secure && (dir_buf[0] != '/' || strstr(dir_buf, "..") != 0))
            ok = false;
        if (ok && dir_buf[0])
        {
            usize dlen = strlen(dir_buf);
            if (dlen + 1 + lib_len + 1 < sizeof(dir_buf))
            {
                if (dir_buf[dlen - 1] != '/')
                {
                    dir_buf[dlen++] = '/';
                    dir_buf[dlen] = '\0';
                }
                strcat(dir_buf, lib_name);
                struct vfs_node *node = try_open_lib_path(dir_buf, out_path, found_cap, 0);
                if (node)
                    return node;
            }
        }
        if (*colon == '\0')
            break;
        p = colon + 1;
    }
    return 0;
}
static struct vfs_node *open_shared_lib(const char *lib_name, const struct loaded_shared_lib *req, const struct loaded_shared_lib *exec_obj, const char *ld_lib_path, bool is_secure, char *out_path, usize found_cap, int *out_err)
{
    if (out_err)
        *out_err = -err_noent;
    if (!lib_name || !*lib_name || !out_path || found_cap < 300)
    {
        if (out_err)
            *out_err = -err_inval;
        return 0;
    }
    bool has_slash = false;
    for (const char *s = lib_name; *s; s++)
    {
        if (*s == '/')
        {
            has_slash = true;
            break;
        }
    }
    if (has_slash)
    {
        if (is_secure && (lib_name[0] != '/' || strstr(lib_name, "..") != 0))
        {
            if (out_err)
                *out_err = -err_acces;
            return 0;
        }
        return try_open_lib_path(lib_name, out_path, found_cap, out_err);
    }
    usize lib_len = strlen(lib_name);
    if (lib_len >= 200 || strstr(lib_name, "..") != 0)
    {
        if (out_err)
            *out_err = -err_acces;
        return 0;
    }
    bool allow_origin = !is_secure;
    struct vfs_node *node = 0;
    if (req && req->rpath_[0] && !req->runpath_[0])
    {
        node = try_open_lib_in_list(req->rpath_, req->dir_, allow_origin, is_secure, lib_name, out_path, found_cap);
        if (node)
            return node;
    }
    if (exec_obj && exec_obj != req && exec_obj->rpath_[0] && !exec_obj->runpath_[0])
    {
        node = try_open_lib_in_list(exec_obj->rpath_, exec_obj->dir_, allow_origin, is_secure, lib_name, out_path, found_cap);
        if (node)
            return node;
    }
    if (!is_secure && ld_lib_path && ld_lib_path[0])
    {
        node = try_open_lib_in_list(ld_lib_path, 0, false, false, lib_name, out_path, found_cap);
        if (node)
            return node;
    }
    if (req && req->runpath_[0])
    {
        node = try_open_lib_in_list(req->runpath_, req->dir_, allow_origin, is_secure, lib_name, out_path, found_cap);
        if (node)
            return node;
    }
    static const char *const direct_prefixes__[] =
        {
            "/System/Libraries/",
            "/System/POSIX/Lib/",
            "/System/Commands/"};
    char cand[300];
    for (int p = 0; p < 3; p++)
    {
        strcpy(cand, direct_prefixes__[p]);
        strcat(cand, lib_name);
        node = try_open_lib_path(cand, out_path, found_cap, 0);
        if (node)
            return node;
    }
    struct vfs_dirent *entries =
        (struct vfs_dirent *)malloc_kern(sizeof(struct vfs_dirent) * 256);
    if (!entries)
    {
        if (out_err)
            *out_err = -err_nomem;
        return 0;
    }
    int count = vfs__readdir("/System/Libraries", entries, 256);
    for (int i = 0; i < count; i++)
    {
        if (!entries[i].is_dir_)
            continue;
        if (strcmp(entries[i].name_, ".") == 0 ||
            strcmp(entries[i].name_, "..") == 0)
            continue;
        usize dir_len = strlen(entries[i].name_);
        if (18 + dir_len + 5 + lib_len + 1 >= sizeof(cand))
            continue;
        strcpy(cand, "/System/Libraries/");
        strcat(cand, entries[i].name_);
        strcat(cand, "/");
        strcat(cand, lib_name);
        node = try_open_lib_path(cand, out_path, found_cap, 0);
        if (node)
        {
            mfree_kern(entries);
            return node;
        }
        strcpy(cand, "/System/Libraries/");
        strcat(cand, entries[i].name_);
        strcat(cand, "/lib/");
        strcat(cand, lib_name);
        node = try_open_lib_path(cand, out_path, found_cap, 0);
        if (node)
        {
            mfree_kern(entries);
            return node;
        }
    }
    mfree_kern(entries);
    return 0;
}
static int load_one_shared_lib(u64 *pml4, const char *lib_name, const struct loaded_shared_lib *req, const struct loaded_shared_lib *exec_obj, const char *ld_lib_path, bool is_secure, const struct loaded_shared_lib *loaded_libs, int num_loaded_libs, int slot_idx, u64 lib_base, struct loaded_shared_lib *out_lib, struct dyn_sym_cache **out_owned_sym, const struct shared_lib_cache_entry **out_cached_entry, struct needed_req *needed_queue, int *queue_len, int queue_cap, struct elf_init_fini_info *out_initfini)
{
    *out_owned_sym = 0;
    *out_cached_entry = 0;
    char found_path[300];
    int open_err = -err_noent;
    struct vfs_node *node = open_shared_lib(lib_name, req, exec_obj, ld_lib_path, is_secure, found_path, sizeof(found_path), &open_err);
    if (!node)
    {
        elf__log("err: failed to find shared library: ", lib_name, 0);
        return open_err;
    }
    struct stat st;
    memset(&st, 0, sizeof(st));
    bool has_stat = (vfs__node_stat(node, &st) == 0);
    if (is_secure)
    {
        struct stat trust_st;
        if (!has_stat || !is_elf_ancestors_trusted(found_path) || !is_elf_root_safe_node(found_path, false, &trust_st) || trust_st.st_dev_ != st.st_dev_ || trust_st.st_ino_ != st.st_ino_)
        {
            vfs__rel_node(node);
            return -err_acces;
        }
    }
    if (has_stat && st.st_ino_ != 0)
    {
        for (int existing = 1; existing <= num_loaded_libs; existing++)
        {
            if (loaded_libs[existing].st_dev_ == st.st_dev_ &&
                loaded_libs[existing].st_ino_ == st.st_ino_)
            {
                vfs__rel_node(node);
                return 1;
            }
        }
    }
    if (has_stat)
    {
        struct shared_lib_cache_entry *cached = elf__grp_shared_cache(found_path, &st);
        if (cached)
        {
            vfs__rel_node(node);
            int res = elf__map_cached_shared_lib(pml4, cached, lib_name, slot_idx, lib_base, out_lib, needed_queue, queue_len, queue_cap, out_initfini);
            if (res != 0)
            {
                elf__unpin_shared_cache(cached);
                return res;
            }
            *out_cached_entry = cached;
            elf__dbg("loaded shared library: ", lib_name, lib_base);
            return 0;
        }
    }
    struct elf64_ehdr ehdr;
    if (vfs__node_pread(node, 0, (u8 *)&ehdr, (int)sizeof(struct elf64_ehdr)) !=
        (int)sizeof(struct elf64_ehdr))
    {
        vfs__rel_node(node);
        return -err_noexec;
    }
    if (ehdr.e_ident_[0] != 0x7F || ehdr.e_ident_[1] != 'E' || ehdr.e_ident_[2] != 'L' || ehdr.e_ident_[3] != 'F' || ehdr.e_ident_[4] != 2 || ehdr.e_ident_[5] != 1 || ehdr.e_machine_ != 62 || ehdr.e_type_ != 3U || ehdr.e_phentsize_ != sizeof(struct elf64_phdr) || ehdr.e_phnum_ == 0 || ehdr.e_phnum_ > 128 || ehdr.e_phoff_ > 0x7FFFFFFFULL)
    {
        vfs__rel_node(node);
        return -err_noexec;
    }
    struct elf64_phdr *phdrs =
        (struct elf64_phdr *)malloc_kern(ehdr.e_phnum_ * sizeof(struct elf64_phdr));
    if (!phdrs)
    {
        vfs__rel_node(node);
        return -err_nomem;
    }
    int phdr_bytes = (int)(ehdr.e_phnum_ * sizeof(struct elf64_phdr));
    if (vfs__node_pread(node, ehdr.e_phoff_, (u8 *)phdrs, phdr_bytes) != phdr_bytes)
    {
        mfree_kern(phdrs);
        vfs__rel_node(node);
        return -err_noexec;
    }
    memset(out_lib, 0, sizeof(struct loaded_shared_lib));
    strncpy(out_lib->name_, lib_name, 255);
    dyn_copy_parent_dir(found_path, out_lib->dir_, sizeof(out_lib->dir_));
    if (has_stat)
    {
        out_lib->st_dev_ = st.st_dev_;
        out_lib->st_ino_ = st.st_ino_;
    }
    out_lib->base_vaddr_ = lib_base;
    u64 lib_needed_offsets[MAX_NEEDED_DEPS];
    int lib_num_needed = 0;
    bool has_textrel = false;
    for (int i = 0; i < ehdr.e_phnum_; i++)
    {
        if (phdrs[i].p_type_ == PT_GNU_RELRO && phdrs[i].p_memsz_ > 0)
        {
            out_lib->relro_vaddr_ = phdrs[i].p_vaddr_;
            out_lib->relro_memsz_ = phdrs[i].p_memsz_;
        }
        else if (phdrs[i].p_type_ == PT_TLS && phdrs[i].p_memsz_ > 0 && phdrs[i].p_memsz_ <= 16ULL * 1024ULL * 1024ULL)
        {
            u64 align = phdrs[i].p_align_ ? phdrs[i].p_align_ : 1;
            if (align > 4096ULL || (align & (align - 1ULL)) != 0)
                align = 4096ULL;
            out_lib->tls_block_sz_ = (phdrs[i].p_memsz_ + align - 1ULL) & ~(align - 1ULL);
        }
        else if (phdrs[i].p_type_ == PT_DYNAMIC && phdrs[i].p_filesz_ > 0 && phdrs[i].p_filesz_ <= 65536 && phdrs[i].p_offset_ <= 0x7FFFFFFFULL)
        {
            int num_dyn = (int)(phdrs[i].p_filesz_ / sizeof(struct elf64_dyn));
            struct elf64_dyn *dyns = (struct elf64_dyn *)malloc_kern(phdrs[i].p_filesz_);
            if (dyns)
            {
                if (vfs__node_pread(node, phdrs[i].p_offset_, (u8 *)dyns, (int)phdrs[i].p_filesz_) ==
                    (int)phdrs[i].p_filesz_)
                {
                    elf__parse_dyn_entries(dyns, num_dyn, out_lib, lib_needed_offsets, &lib_num_needed, &has_textrel);
                }
                mfree_kern(dyns);
            }
        }
    }
    if (has_stat && !has_textrel)
    {
        struct shared_lib_cache_entry *built = mk_shared_cache_entry(
            node, found_path, &st, &ehdr, phdrs, out_lib,
            lib_needed_offsets, lib_num_needed);
        if (built)
        {
            struct shared_lib_cache_entry *stored = elf__add_shared_cache(built, &st);
            if (stored)
            {
                int map_res = elf__map_cached_shared_lib(pml4, stored, lib_name, slot_idx, lib_base, out_lib, needed_queue, queue_len, queue_cap, out_initfini);
                mfree_kern(phdrs);
                vfs__rel_node(node);
                if (map_res != 0)
                {
                    elf__unpin_shared_cache(stored);
                    return map_res;
                }
                *out_cached_entry = stored;
                elf__dbg("loaded shared library: ", lib_name, lib_base);
                return 0;
            }
            mfree_shared_cache_entry(built);
        }
    }
    for (int i = 0; i < ehdr.e_phnum_; i++)
    {
        struct elf64_phdr *phdr = &phdrs[i];
        if (phdr->p_type_ != PT_LOAD || phdr->p_memsz_ == 0)
            continue;
        u64 seg_vaddr = lib_base + phdr->p_vaddr_;
        if (seg_vaddr < lib_base || !is_elf_user_range_valid(seg_vaddr, phdr->p_memsz_) ||
            seg_vaddr + phdr->p_memsz_ > (ELF_USER_STACK_TOP - 0x800000ULL))
        {
            mfree_kern(phdrs);
            vfs__rel_node(node);
            return -err_noexec;
        }
        u64 aligned_start = seg_vaddr & ~0xFFFULL;
        u64 total_size = (seg_vaddr & 0xFFFULL) + phdr->p_memsz_;
        if (total_size < phdr->p_memsz_ || total_size > 512ULL * 1024ULL * 1024ULL)
        {
            mfree_kern(phdrs);
            vfs__rel_node(node);
            return -err_noexec;
        }
        u32 pages = (u32)((total_size + 4095ULL) / 4096ULL);
        for (u32 j = 0; j < pages; j++)
        {
            u64 *existing_pte = vmm__fetch_pte(pml4, aligned_start + ((u64)j * 4096ULL));
            if (existing_pte && (*existing_pte & PAGE_PRESENT))
            {
                mfree_kern(phdrs);
                vfs__rel_node(node);
                return -err_noexec;
            }
        }
    }
    u64 max_vaddr = lib_base;
    usize chunk_cap = (usize)ELF_LOAD_CHUNK_SIZE;
    u8 stack_chunk[1024];
    u8 *heap_chunk = (u8 *)malloc_kern(chunk_cap);
    u8 *chunk_buf = heap_chunk ? heap_chunk : stack_chunk;
    if (!heap_chunk)
        chunk_cap = sizeof(stack_chunk);
    for (int i = 0; i < ehdr.e_phnum_; i++)
    {
        struct elf64_phdr *phdr = &phdrs[i];
        if (phdr->p_type_ != PT_LOAD)
            continue;
        u64 mem_size = phdr->p_memsz_;
        u64 file_size = phdr->p_filesz_;
        if (mem_size == 0)
            continue;
        if (file_size > mem_size)
            file_size = mem_size;
        u64 seg_vaddr = lib_base + phdr->p_vaddr_;
        if (seg_vaddr < lib_base || !is_elf_user_range_valid(seg_vaddr, mem_size) ||
            seg_vaddr + mem_size > (ELF_USER_STACK_TOP - 0x800000ULL))
        {
            if (heap_chunk)
                mfree_kern(heap_chunk);
            mfree_kern(phdrs);
            vfs__rel_node(node);
            return -err_noexec;
        }
        u64 page_offset = seg_vaddr & 0xFFFULL;
        u64 aligned_start = seg_vaddr & ~0xFFFULL;
        u64 total_size = page_offset + mem_size;
        if (total_size < mem_size || total_size > 512ULL * 1024ULL * 1024ULL)
        {
            if (heap_chunk)
                mfree_kern(heap_chunk);
            mfree_kern(phdrs);
            vfs__rel_node(node);
            return -err_noexec;
        }
        if ((phdr->p_flags_ & 3U) == 3U)
        {
            if (heap_chunk)
                mfree_kern(heap_chunk);
            mfree_kern(phdrs);
            vfs__rel_node(node);
            return -err_noexec;
        }
        u32 pages = (u32)((total_size + 4095ULL) / 4096ULL);
        u64 page_flags = PAGE_PRESENT | PAGE_USER;
        if (phdr->p_flags_ & 2U)
            page_flags |= PAGE_WRITE;
        if (!(phdr->p_flags_ & 1U))
            page_flags |= PAGE_NX;
        for (u32 j = 0; j < pages; j++)
        {
            u64 curr_vaddr = aligned_start + ((u64)j * 4096ULL);
            u64 *existing_pte = vmm__fetch_pte(pml4, curr_vaddr);
            if (existing_pte && (*existing_pte & PAGE_PRESENT))
            {
                if (((page_flags & PAGE_WRITE) && !(*existing_pte & PAGE_NX)) || (!(page_flags & PAGE_NX) && (*existing_pte & PAGE_WRITE)))
                {
                    if (heap_chunk)
                        mfree_kern(heap_chunk);
                    mfree_kern(phdrs);
                    vfs__rel_node(node);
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
                if (!phys || !vmm__map_page(pml4, curr_vaddr, phys, page_flags))
                {
                    if (phys)
                        pmm__mfree_page((void *)phys);
                    if (heap_chunk)
                        mfree_kern(heap_chunk);
                    mfree_kern(phdrs);
                    vfs__rel_node(node);
                    return -err_nomem;
                }
            }
        }
        if (file_size > 0)
        {
            if (phdr->p_offset_ > 0x7FFFFFFFULL)
            {
                if (heap_chunk)
                    mfree_kern(heap_chunk);
                mfree_kern(phdrs);
                vfs__rel_node(node);
                return -err_noexec;
            }
            u64 file_off = phdr->p_offset_;
            u64 remaining = file_size;
            u64 cur_dest = seg_vaddr;
            while (remaining > 0)
            {
                u64 want = remaining > chunk_cap ? chunk_cap : remaining;
                int r = vfs__node_pread(node, file_off, chunk_buf, (int)want);
                if (r <= 0 || elf__write_vmm_virt(pml4, cur_dest, chunk_buf, (u64)r) != 0)
                {
                    if (heap_chunk)
                        mfree_kern(heap_chunk);
                    mfree_kern(phdrs);
                    vfs__rel_node(node);
                    return -err_io;
                }
                file_off += (u64)r;
                cur_dest += (u64)r;
                remaining -= (u64)r;
            }
        }
        if (seg_vaddr + mem_size > max_vaddr)
            max_vaddr = seg_vaddr + mem_size;
    }
    if (heap_chunk)
        mfree_kern(heap_chunk);
    out_lib->end_vaddr_ = max_vaddr;
    out_lib->sym_count_ = elf__fetch_sym_count(
        pml4, 0, 0, lib_base, out_lib->dt_hash_, out_lib->dt_gnu_hash_);
    struct dyn_sym_cache *owned =
        (struct dyn_sym_cache *)malloc_kern(sizeof(struct dyn_sym_cache));
    if (owned)
    {
        elf__mk_dynsym_cache(pml4, 0, 0, lib_base, out_lib->dt_symtab_, out_lib->dt_syment_, out_lib->dt_strtab_, out_lib->dt_strsz_, out_lib->dt_hash_, out_lib->dt_gnu_hash_, out_lib->sym_count_, owned);
        *out_owned_sym = owned;
    }
    if (out_lib->dt_strtab_)
    {
        if (out_lib->has_soname_)
            elf__fetch_user_dyn_str(pml4, lib_base + out_lib->dt_strtab_, out_lib->dt_strsz_, out_lib->dt_soname_, out_lib->soname_, (int)sizeof(out_lib->soname_));
        if (out_lib->has_rpath_)
            elf__fetch_user_dyn_str(pml4, lib_base + out_lib->dt_strtab_, out_lib->dt_strsz_, out_lib->dt_rpath_, out_lib->rpath_, (int)sizeof(out_lib->rpath_));
        if (out_lib->has_runpath_)
            elf__fetch_user_dyn_str(pml4, lib_base + out_lib->dt_strtab_, out_lib->dt_strsz_, out_lib->dt_runpath_, out_lib->runpath_, (int)sizeof(out_lib->runpath_));
        if (needed_queue && queue_len)
        {
            for (int n = 0; n < lib_num_needed && *queue_len < queue_cap; n++)
            {
                elf__fetch_user_dyn_str(pml4, lib_base + out_lib->dt_strtab_, out_lib->dt_strsz_, lib_needed_offsets[n], needed_queue[*queue_len].name_, 256);
                needed_queue[*queue_len].req_idx_ = slot_idx;
                if (needed_queue[*queue_len].name_[0])
                    (*queue_len)++;
            }
        }
    }
    if (out_initfini && out_initfini->num_dl_objs_ < MAX_DL_OBJS)
    {
        struct elf_dl_obj_info *dobj =
            &out_initfini->dl_objs_[out_initfini->num_dl_objs_++];
        memset(dobj, 0, sizeof(*dobj));
        const char *dname = found_path[0] ? found_path : lib_name;
        strncpy(dobj->name_, dname, sizeof(dobj->name_) - 1);
        dobj->base_vaddr_ = lib_base;
        u16 cnt = (ehdr.e_phnum_ > MAX_DL_OBJ_PHDRS) ? MAX_DL_OBJ_PHDRS : ehdr.e_phnum_;
        dobj->phnum_ = cnt;
        memcpy(dobj->phdrs_, phdrs, cnt * sizeof(struct elf64_phdr));
    }
    mfree_kern(phdrs);
    vfs__rel_node(node);
    elf__dbg("loaded shared library: ", lib_name, lib_base);
    return 0;
}
int elf__load_dyn_deps(u64 *pml4, struct vfs_node *exec_node, const char *exec_path, u64 exec_base, int envc, char *const envp[], bool is_secure, const struct elf64_ehdr *ehdr, const struct elf64_phdr *phdrs, struct elf_init_fini_info *out_initfini)
{
    if (!pml4 || !exec_node || !ehdr || !phdrs)
        return -err_inval;
    if (out_initfini)
    {
        out_initfini->num_inits_ = 0;
        out_initfini->num_finis_ = 0;
    }
    const struct elf64_phdr *dyn_phdr = 0;
    const struct elf64_phdr *relro_phdr = 0;
    const struct elf64_phdr *tls_phdr = 0;
    u64 exec_end = exec_base;
    for (int i = 0; i < ehdr->e_phnum_; i++)
    {
        if (phdrs[i].p_type_ == PT_DYNAMIC)
            dyn_phdr = &phdrs[i];
        else if (phdrs[i].p_type_ == PT_GNU_RELRO && phdrs[i].p_memsz_ > 0)
            relro_phdr = &phdrs[i];
        else if (phdrs[i].p_type_ == PT_TLS && phdrs[i].p_memsz_ > 0 && phdrs[i].p_memsz_ <= 16ULL * 1024ULL * 1024ULL)
            tls_phdr = &phdrs[i];
        else if (phdrs[i].p_type_ == PT_LOAD && phdrs[i].p_memsz_ > 0)
        {
            u64 seg_end = (exec_base + phdrs[i].p_vaddr_ + phdrs[i].p_memsz_ + 4095ULL) & ~4095ULL;
            if (seg_end > exec_end)
                exec_end = seg_end;
        }
    }
    if (!dyn_phdr || dyn_phdr->p_filesz_ == 0 || dyn_phdr->p_filesz_ > 65536 || dyn_phdr->p_offset_ > 0x7FFFFFFFULL)
        return 0;
    int num_dyn = (int)(dyn_phdr->p_filesz_ / sizeof(struct elf64_dyn));
    struct elf64_dyn *dyns = (struct elf64_dyn *)malloc_kern(dyn_phdr->p_filesz_);
    if (!dyns)
        return -err_nomem;
    if (vfs__node_pread(exec_node, dyn_phdr->p_offset_, (u8 *)dyns, (int)dyn_phdr->p_filesz_) !=
        (int)dyn_phdr->p_filesz_)
    {
        mfree_kern(dyns);
        return -err_noexec;
    }
    struct loaded_shared_lib *loaded_libs = (struct loaded_shared_lib *)malloc_kern(
        sizeof(struct loaded_shared_lib) * (MAX_LOADED_SHARED_LIBS + 1));
    const struct dyn_sym_cache **lib_caches = (const struct dyn_sym_cache **)malloc_kern(
        sizeof(struct dyn_sym_cache *) * (MAX_LOADED_SHARED_LIBS + 1));
    struct dyn_sym_cache **owned_caches = (struct dyn_sym_cache **)malloc_kern(
        sizeof(struct dyn_sym_cache *) * (MAX_LOADED_SHARED_LIBS + 1));
    const struct shared_lib_cache_entry **cached_entries =
        (const struct shared_lib_cache_entry **)malloc_kern(
            sizeof(struct shared_lib_cache_entry *) * (MAX_LOADED_SHARED_LIBS + 1));
    int queue_cap = 512;
    struct needed_req *needed_queue = (struct needed_req *)malloc_kern(
        sizeof(struct needed_req) * (usize)queue_cap);
    if (!loaded_libs || !lib_caches || !owned_caches || !cached_entries || !needed_queue)
    {
        if (loaded_libs)
            mfree_kern(loaded_libs);
        if (lib_caches)
            mfree_kern(lib_caches);
        if (owned_caches)
            mfree_kern(owned_caches);
        if (cached_entries)
            mfree_kern(cached_entries);
        if (needed_queue)
            mfree_kern(needed_queue);
        mfree_kern(dyns);
        return -err_nomem;
    }
    memset(loaded_libs, 0, sizeof(struct loaded_shared_lib) * (MAX_LOADED_SHARED_LIBS + 1));
    memset(lib_caches, 0, sizeof(struct dyn_sym_cache *) * (MAX_LOADED_SHARED_LIBS + 1));
    memset(owned_caches, 0, sizeof(struct dyn_sym_cache *) * (MAX_LOADED_SHARED_LIBS + 1));
    memset(cached_entries, 0, sizeof(struct shared_lib_cache_entry *) * (MAX_LOADED_SHARED_LIBS + 1));
    memset(needed_queue, 0, sizeof(struct needed_req) * (usize)queue_cap);
    strcpy(loaded_libs[0].name_, "<exec>");
    loaded_libs[0].base_vaddr_ = exec_base;
    loaded_libs[0].end_vaddr_ = exec_end;
    if (exec_path && exec_path[0])
    {
        dyn_copy_parent_dir(exec_path, loaded_libs[0].dir_, sizeof(loaded_libs[0].dir_));
    }
    else
    {
        strcpy(loaded_libs[0].dir_, "/");
    }
    loaded_libs[0].dt_syment_ = sizeof(struct elf64_sym);
    loaded_libs[0].dt_relaent_ = sizeof(struct elf64_rela);
    if (relro_phdr)
    {
        loaded_libs[0].relro_vaddr_ = relro_phdr->p_vaddr_;
        loaded_libs[0].relro_memsz_ = relro_phdr->p_memsz_;
    }
    if (tls_phdr)
    {
        u64 align = tls_phdr->p_align_ ? tls_phdr->p_align_ : 1;
        if (align > 4096ULL || (align & (align - 1ULL)) != 0)
            align = 4096ULL;
        loaded_libs[0].tls_block_sz_ = (tls_phdr->p_memsz_ + align - 1ULL) & ~(align - 1ULL);
    }
    u64 needed_offsets[MAX_NEEDED_DEPS];
    int num_needed = 0;
    bool exec_textrel = false;
    elf__parse_dyn_entries(dyns, num_dyn, &loaded_libs[0], needed_offsets, &num_needed, &exec_textrel);
    (void)exec_textrel;
    loaded_libs[0].sym_count_ = elf__fetch_sym_count(pml4, 0, 0, exec_base, loaded_libs[0].dt_hash_, loaded_libs[0].dt_gnu_hash_);
    struct dyn_sym_cache exec_sym_cache;
    elf__mk_dynsym_cache(pml4, 0, 0, exec_base, loaded_libs[0].dt_symtab_, loaded_libs[0].dt_syment_, loaded_libs[0].dt_strtab_, loaded_libs[0].dt_strsz_, loaded_libs[0].dt_hash_, loaded_libs[0].dt_gnu_hash_, loaded_libs[0].sym_count_, &exec_sym_cache);
    lib_caches[0] = &exec_sym_cache;
    if (loaded_libs[0].has_rpath_)
    {
        if (exec_sym_cache.strtab_ && loaded_libs[0].dt_rpath_ < exec_sym_cache.strsz_)
        {
            strncpy(loaded_libs[0].rpath_, exec_sym_cache.strtab_ + loaded_libs[0].dt_rpath_, sizeof(loaded_libs[0].rpath_) - 1);
            loaded_libs[0].rpath_[sizeof(loaded_libs[0].rpath_) - 1] = '\0';
        }
        else if (loaded_libs[0].dt_strtab_)
        {
            elf__fetch_user_dyn_str(pml4, exec_base + loaded_libs[0].dt_strtab_, loaded_libs[0].dt_strsz_, loaded_libs[0].dt_rpath_, loaded_libs[0].rpath_, (int)sizeof(loaded_libs[0].rpath_));
        }
    }
    if (loaded_libs[0].has_runpath_)
    {
        if (exec_sym_cache.strtab_ && loaded_libs[0].dt_runpath_ < exec_sym_cache.strsz_)
        {
            strncpy(loaded_libs[0].runpath_, exec_sym_cache.strtab_ + loaded_libs[0].dt_runpath_, sizeof(loaded_libs[0].runpath_) - 1);
            loaded_libs[0].runpath_[sizeof(loaded_libs[0].runpath_) - 1] = '\0';
        }
        else if (loaded_libs[0].dt_strtab_)
        {
            elf__fetch_user_dyn_str(pml4, exec_base + loaded_libs[0].dt_strtab_, loaded_libs[0].dt_strsz_, loaded_libs[0].dt_runpath_, loaded_libs[0].runpath_, (int)sizeof(loaded_libs[0].runpath_));
        }
    }
    const char *ld_lib_path = is_secure ? 0 : find_env_val(envc, envp, "LD_LIBRARY_PATH");
    int num_loaded_libs = 0;
    int queue_len = 0;
    int ret = 0;
    u64 next_lib_base = 0x7000000000ULL;
    for (int n = 0; n < num_needed && queue_len < queue_cap; n++)
    {
        if (exec_sym_cache.strtab_ && needed_offsets[n] < exec_sym_cache.strsz_)
        {
            strncpy(needed_queue[queue_len].name_, exec_sym_cache.strtab_ + needed_offsets[n], 255);
            needed_queue[queue_len].name_[255] = '\0';
        }
        else if (loaded_libs[0].dt_strtab_)
        {
            elf__fetch_user_dyn_str(pml4, exec_base + loaded_libs[0].dt_strtab_, loaded_libs[0].dt_strsz_, needed_offsets[n], needed_queue[queue_len].name_, 256);
        }
        needed_queue[queue_len].req_idx_ = 0;
        if (needed_queue[queue_len].name_[0])
            queue_len++;
    }
    for (int q = 0; q < queue_len; q++)
    {
        const char *lib_name = needed_queue[q].name_;
        int req_idx = needed_queue[q].req_idx_;
        const struct loaded_shared_lib *req = (req_idx >= 0 && req_idx <= num_loaded_libs) ? &loaded_libs[req_idx] : &loaded_libs[0];
        bool is_already = false;
        for (int existing = 1; existing <= num_loaded_libs; existing++)
        {
            if (strcmp(loaded_libs[existing].name_, lib_name) == 0 ||
                (loaded_libs[existing].soname_[0] && strcmp(loaded_libs[existing].soname_, lib_name) == 0))
            {
                is_already = true;
                break;
            }
        }
        if (is_already)
            continue;
        if (num_loaded_libs >= MAX_LOADED_SHARED_LIBS)
        {
            elf__log("err: shared library limit exceeded: ", lib_name, 0);
            ret = -err_noexec;
            goto cleanup;
        }
        int slot_idx = 1 + num_loaded_libs;
        struct loaded_shared_lib *slot = &loaded_libs[slot_idx];
        struct dyn_sym_cache *owned_sym = 0;
        const struct shared_lib_cache_entry *cached_entry = 0;
        int lres = load_one_shared_lib(pml4, lib_name, req, &loaded_libs[0], ld_lib_path, is_secure, loaded_libs, num_loaded_libs, slot_idx, next_lib_base, slot, &owned_sym, &cached_entry, needed_queue, &queue_len, queue_cap, out_initfini);
        if (lres == 1)
            continue;
        if (lres < 0)
        {
            ret = lres;
            goto cleanup;
        }
        owned_caches[slot_idx] = owned_sym;
        cached_entries[slot_idx] = cached_entry;
        lib_caches[slot_idx] = cached_entry ? &cached_entry->sym_cache_ : owned_sym;
        u64 lib_span = slot->end_vaddr_ - slot->base_vaddr_;
        u64 aligned_span = (lib_span + 0x1FFFFFULL) & ~0x1FFFFFULL;
        if (aligned_span < 0x200000ULL)
            aligned_span = 0x200000ULL;
        next_lib_base += aligned_span;
        num_loaded_libs++;
    }
    for (int l = 1; l <= num_loaded_libs; l++)
    {
        int rres = elf__reloc_shared_lib(pml4, &loaded_libs[l], lib_caches[l], cached_entries[l], loaded_libs, lib_caches, num_loaded_libs + 1);
        if (rres != 0)
        {
            ret = rres;
            goto cleanup;
        }
    }
    u64 exec_symtab = (loaded_libs[0].dt_symtab_ && loaded_libs[0].dt_symtab_ <= ELF_USER_VADDR_MAX - exec_base) ? (exec_base + loaded_libs[0].dt_symtab_) : 0;
    u64 exec_strtab = (loaded_libs[0].dt_strtab_ && loaded_libs[0].dt_strtab_ <= ELF_USER_VADDR_MAX - exec_base) ? (exec_base + loaded_libs[0].dt_strtab_) : 0;
    u64 exec_jmprel = (loaded_libs[0].dt_jmprel_ && loaded_libs[0].dt_jmprel_ <= ELF_USER_VADDR_MAX - exec_base) ? (exec_base + loaded_libs[0].dt_jmprel_) : 0;
    u64 exec_rela = (loaded_libs[0].dt_rela_ && loaded_libs[0].dt_rela_ <= ELF_USER_VADDR_MAX - exec_base) ? (exec_base + loaded_libs[0].dt_rela_) : 0;
    ret = elf__apply_rela_table(
        pml4, exec_base, loaded_libs[0].end_vaddr_, loaded_libs[0].tls_block_sz_,
        exec_jmprel,
        loaded_libs[0].dt_pltrelsz_,
        sizeof(struct elf64_rela),
        exec_symtab,
        loaded_libs[0].dt_syment_,
        exec_strtab,
        loaded_libs[0].dt_strsz_,
        &exec_sym_cache, 0, 0,
        &loaded_libs[1], &lib_caches[1], num_loaded_libs, "exec");
    if (ret != 0)
        goto cleanup;
    ret = elf__apply_rela_table(
        pml4, exec_base, loaded_libs[0].end_vaddr_, loaded_libs[0].tls_block_sz_,
        exec_rela,
        loaded_libs[0].dt_relasz_,
        loaded_libs[0].dt_relaent_,
        exec_symtab,
        loaded_libs[0].dt_syment_,
        exec_strtab,
        loaded_libs[0].dt_strsz_,
        &exec_sym_cache, 0, 0,
        &loaded_libs[1], &lib_caches[1], num_loaded_libs, "exec");
    if (ret != 0)
        goto cleanup;
    for (int l = 0; l <= num_loaded_libs; l++)
    {
        if (loaded_libs[l].relro_memsz_ == 0)
            continue;
        if (loaded_libs[l].relro_vaddr_ > ELF_USER_VADDR_MAX - loaded_libs[l].base_vaddr_)
            continue;
        u64 r_va = loaded_libs[l].base_vaddr_ + loaded_libs[l].relro_vaddr_;
        if (loaded_libs[l].relro_memsz_ > ELF_USER_VADDR_MAX - r_va)
            continue;
        u64 r_start = r_va & ~0xFFFULL;
        u64 r_end = (r_va + loaded_libs[l].relro_memsz_) & ~0xFFFULL;
        u64 obj_lo = loaded_libs[l].base_vaddr_ & ~0xFFFULL;
        u64 obj_hi = loaded_libs[l].end_vaddr_;
        if (r_start < obj_lo)
            r_start = obj_lo;
        if (obj_hi > obj_lo && r_end > obj_hi)
            r_end = obj_hi;
        if (r_end > r_start && is_elf_user_range_valid(r_start, r_end - r_start))
            vmm__mprotect_pages(pml4, r_start, (r_end - r_start) / 4096ULL, false, false);
    }
    if (out_initfini)
    {
        for (int l = num_loaded_libs; l >= 1; l--)
        {
            elf__fetch_obj_init(pml4, loaded_libs[l].base_vaddr_, loaded_libs[l].dt_init_, loaded_libs[l].dt_init_array_, loaded_libs[l].dt_init_arraysz_, out_initfini);
        }
        elf__fetch_obj_init(pml4, exec_base, loaded_libs[0].dt_init_, loaded_libs[0].dt_init_array_, loaded_libs[0].dt_init_arraysz_, out_initfini);
        elf__fetch_obj_fini(pml4, exec_base, loaded_libs[0].dt_fini_, loaded_libs[0].dt_fini_array_, loaded_libs[0].dt_fini_arraysz_, out_initfini);
        for (int l = 1; l <= num_loaded_libs; l++)
        {
            elf__fetch_obj_fini(pml4, loaded_libs[l].base_vaddr_, loaded_libs[l].dt_fini_, loaded_libs[l].dt_fini_array_, loaded_libs[l].dt_fini_arraysz_, out_initfini);
        }
    }
    elf__dbg("dynamic relocation complete; libs linked: ", 0, (u64)num_loaded_libs);
cleanup:
    mfree_dynsym_cache(&exec_sym_cache);
    for (int l = 1; l <= num_loaded_libs; l++)
    {
        if (cached_entries[l])
            elf__unpin_shared_cache(cached_entries[l]);
        if (owned_caches[l])
        {
            mfree_dynsym_cache(owned_caches[l]);
            mfree_kern(owned_caches[l]);
        }
    }
    mfree_kern(loaded_libs);
    mfree_kern(lib_caches);
    mfree_kern(owned_caches);
    mfree_kern(cached_entries);
    mfree_kern(needed_queue);
    mfree_kern(dyns);
    return ret;
}

// end