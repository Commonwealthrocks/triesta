// elf_dyn_cache.c
// last updated: 27/12/2026
#include "elf_internal.h"
#include "mm/heap.h"
#include "dlib/string.h"
static struct shared_lib_cache_entry *shared_lib_cache__[MAX_CACHED_SHARED_LIBS];
static smp_spinlock_t shared_lib_cache_lock__ = SMP_SPINLOCK_INIT;
static u64 shared_lib_use_seq__ = 0;
static u64 dyn_ino_bloom__ = 0;
static u64 dyn_zero_page__ = 0;
static u64 ensure_dyn_zero_page(void)
{
    u64 zp = __atomic_load_n(&dyn_zero_page__, __ATOMIC_ACQUIRE);
    if (zp)
        return zp;
    void *pg = pmm__malloc_page();
    if (!pg)
        return 0;
    pmm__inc_ref((u64)pg);
    u64 expected = 0;
    if (!__atomic_compare_exchange_n(&dyn_zero_page__, &expected, (u64)pg, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
    {
        pmm__mfree_page(pg);
        pmm__mfree_page(pg);
        return expected;
    }
    return (u64)pg;
}
static inline u64 dyn_ino_bloom_bit(u32 dev, u64 ino)
{
    u32 h = ((u32)ino * 2654435761U) ^ (dev * 2246822519U);
    return (1ULL << (h & 63U)) | (1ULL << ((h >> 6) & 63U));
}
// locked: caller must hold shared_lib_cache_lock__ ->
static void rebuild_dyn_bloom__(void)
{
    u64 mask = 0;
    for (int i = 0; i < MAX_CACHED_SHARED_LIBS; i++)
    {
        struct shared_lib_cache_entry *e = shared_lib_cache__[i];
        if (e && e->is_valid_)
            mask |= dyn_ino_bloom_bit(e->st_dev_, e->ino_);
    }
    __atomic_store_n(&dyn_ino_bloom__, mask, __ATOMIC_RELEASE);
}
static void copy_parent_dir(const char *path, char *out_dir, usize cap)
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
static void fetch_cached_dyn_str(const struct shared_lib_cache_entry *entry, u64 off, char *out_buf, usize cap)
{
    if (!out_buf || cap == 0)
        return;
    out_buf[0] = '\0';
    if (!entry->lib_tmpl_.dt_strtab_)
        return;
    if (entry->sym_cache_.strtab_ && off < entry->sym_cache_.strsz_)
    {
        strncpy(out_buf, entry->sym_cache_.strtab_ + off, cap - 1);
        out_buf[cap - 1] = '\0';
        return;
    }
    usize k = 0;
    while (k + 1 < cap && (!entry->lib_tmpl_.dt_strsz_ || off + k < entry->lib_tmpl_.dt_strsz_))
    {
        char ch = 0;
        if (elf__read_cached_pages(entry->pages_, entry->num_pages_, entry->lib_tmpl_.dt_strtab_ + off + k, &ch, 1) != 0 ||
            ch == '\0')
            break;
        out_buf[k++] = ch;
    }
    out_buf[k] = '\0';
}
void mfree_shared_cache_entry(struct shared_lib_cache_entry *entry)
{
    if (!entry)
        return;
    if (entry->pages_)
    {
        for (int i = 0; i < entry->num_pages_; i++)
        {
            if (entry->pages_[i].ro_phys_)
                pmm__mfree_page((void *)entry->pages_[i].ro_phys_);
            if (entry->pages_[i].rw_phys_)
                pmm__mfree_page((void *)entry->pages_[i].rw_phys_);
        }
        mfree_kern(entry->pages_);
    }
    mfree_dynsym_cache(&entry->sym_cache_);
    if (entry->rela_buf_)
        mfree_kern(entry->rela_buf_);
    if (entry->jmprel_buf_)
        mfree_kern(entry->jmprel_buf_);
    mfree_kern(entry);
}
struct shared_lib_cache_entry *mk_shared_cache_entry(struct vfs_node *node, const char *found_path, const struct stat *st, const struct elf64_ehdr *ehdr, const struct elf64_phdr *phdrs, const struct loaded_shared_lib *lib_tmpl, const u64 *needed_offsets, int num_needed)
{
    struct cached_lib_page *pages = (struct cached_lib_page *)malloc_kern(
        sizeof(struct cached_lib_page) * MAX_CACHED_LIB_PAGES);
    u64 *temp_phys = (u64 *)malloc_kern(sizeof(u64) * MAX_CACHED_LIB_PAGES);
    if (!pages || !temp_phys)
    {
        if (pages)
            mfree_kern(pages);
        if (temp_phys)
            mfree_kern(temp_phys);
        return 0;
    }
    int num_pages = 0;
    u64 rel_max_vaddr = 0;
    bool has_overflow = false;
    for (int i = 0; i < ehdr->e_phnum_ && !has_overflow; i++)
    {
        const struct elf64_phdr *phdr = &phdrs[i];
        if (phdr->p_type_ != PT_LOAD || phdr->p_memsz_ == 0)
            continue;
        u64 seg_start = phdr->p_vaddr_;
        if ((phdr->p_flags_ & 3U) == 3U ||
            phdr->p_memsz_ > 512ULL * 1024ULL * 1024ULL ||
            seg_start > (0x100000000ULL - phdr->p_memsz_))
        {
            has_overflow = true;
            break;
        }
        u64 seg_end = seg_start + phdr->p_memsz_;
        if (seg_end > rel_max_vaddr)
            rel_max_vaddr = seg_end;
        u64 aligned_start = seg_start & ~0xFFFULL;
        u64 aligned_end = (seg_end + 4095ULL) & ~0xFFFULL;
        u64 seg_flags = PAGE_PRESENT | PAGE_USER;
        if (phdr->p_flags_ & 2U)
            seg_flags |= PAGE_WRITE;
        if (!(phdr->p_flags_ & 1U))
            seg_flags |= PAGE_NX;
        for (u64 pv = aligned_start; pv < aligned_end && !has_overflow; pv += 4096ULL)
        {
            int pos = num_pages;
            bool is_found = false;
            for (int j = 0; j < num_pages; j++)
            {
                if (pages[j].rel_vaddr_ == pv)
                {
                    if (((pages[j].flags_ & PAGE_WRITE) && !(seg_flags & PAGE_NX)) ||
                        (!(pages[j].flags_ & PAGE_NX) && (seg_flags & PAGE_WRITE)))
                    {
                        has_overflow = true;
                        break;
                    }
                    pages[j].flags_ |= (seg_flags & PAGE_WRITE);
                    if (!(seg_flags & PAGE_NX))
                        pages[j].flags_ &= ~PAGE_NX;
                    is_found = true;
                    break;
                }
                if (pages[j].rel_vaddr_ > pv)
                {
                    pos = j;
                    break;
                }
            }
            if (!is_found)
            {
                if (num_pages >= MAX_CACHED_LIB_PAGES)
                {
                    has_overflow = true;
                    break;
                }
                for (int k = num_pages; k > pos; k--)
                    pages[k] = pages[k - 1];
                pages[pos].rel_vaddr_ = pv;
                pages[pos].flags_ = seg_flags;
                pages[pos].ro_phys_ = 0;
                pages[pos].rw_phys_ = 0;
                num_pages++;
            }
        }
    }
    if (has_overflow || num_pages == 0)
    {
        mfree_kern(pages);
        mfree_kern(temp_phys);
        return 0;
    }
    memset(temp_phys, 0, sizeof(u64) * (u64)num_pages);
    for (int p = 0; p < num_pages; p++)
    {
        u64 phys = (u64)pmm__malloc_page();
        if (!phys)
        {
            for (int k = 0; k < p; k++)
                pmm__mfree_page((void *)temp_phys[k]);
            mfree_kern(pages);
            mfree_kern(temp_phys);
            return 0;
        }
        memset((void *)phys, 0, 4096);
        temp_phys[p] = phys;
    }
    usize chunk_cap = (usize)ELF_LOAD_CHUNK_SIZE;
    u8 stack_chunk[1024];
    u8 *heap_chunk = (u8 *)malloc_kern(chunk_cap);
    u8 *chunk_buf = heap_chunk ? heap_chunk : stack_chunk;
    if (!heap_chunk)
        chunk_cap = sizeof(stack_chunk);
    bool has_io_err = false;
    for (int i = 0; i < ehdr->e_phnum_ && !has_io_err; i++)
    {
        const struct elf64_phdr *phdr = &phdrs[i];
        if (phdr->p_type_ != PT_LOAD || phdr->p_memsz_ == 0)
            continue;
        u64 file_size = phdr->p_filesz_;
        if (file_size > phdr->p_memsz_)
            file_size = phdr->p_memsz_;
        if (file_size == 0)
            continue;
        u64 file_off = phdr->p_offset_;
        u64 remaining = file_size;
        u64 cur_rel = phdr->p_vaddr_;
        while (remaining > 0)
        {
            u64 want = remaining > chunk_cap ? chunk_cap : remaining;
            int r = vfs__node_pread(node, file_off, chunk_buf, (int)want);
            if (r <= 0)
            {
                has_io_err = true;
                break;
            }
            file_off += (u64)r;
            int off = 0;
            while (off < r)
            {
                u64 v = cur_rel + (u64)off;
                u64 page_rel = v & ~0xFFFULL;
                u64 page_off = v & 0xFFFULL;
                int copy_n = r - off;
                if (copy_n > (int)(4096ULL - page_off))
                    copy_n = (int)(4096ULL - page_off);
                const struct cached_lib_page *cp =
                    elf__grp_cached_page(pages, num_pages, page_rel);
                if (!cp)
                {
                    has_io_err = true;
                    break;
                }
                int pidx = (int)(cp - pages);
                memcpy((void *)(temp_phys[pidx] + page_off), chunk_buf + off, (usize)copy_n);
                off += copy_n;
            }
            cur_rel += (u64)r;
            remaining -= (u64)r;
        }
    }
    if (heap_chunk)
        mfree_kern(heap_chunk);
    if (has_io_err)
    {
        for (int p = 0; p < num_pages; p++)
            pmm__mfree_page((void *)temp_phys[p]);
        mfree_kern(pages);
        mfree_kern(temp_phys);
        return 0;
    }
    for (int p = 0; p < num_pages; p++)
    {
        if (!(pages[p].flags_ & PAGE_WRITE))
        {
            pages[p].ro_phys_ = temp_phys[p];
        }
        else
        {
            const u64 *words = (const u64 *)temp_phys[p];
            bool is_nonzero = false;
            for (int w = 0; w < 512; w++)
            {
                if (words[w] != 0)
                {
                    is_nonzero = true;
                    break;
                }
            }
            if (is_nonzero)
            {
                pages[p].rw_phys_ = temp_phys[p];
            }
            else
            {
                pmm__mfree_page((void *)temp_phys[p]);
            }
        }
    }
    mfree_kern(temp_phys);
    struct shared_lib_cache_entry *entry =
        (struct shared_lib_cache_entry *)malloc_kern(sizeof(struct shared_lib_cache_entry));
    if (!entry)
    {
        for (int p = 0; p < num_pages; p++)
        {
            if (pages[p].ro_phys_)
                pmm__mfree_page((void *)pages[p].ro_phys_);
            if (pages[p].rw_phys_)
                pmm__mfree_page((void *)pages[p].rw_phys_);
        }
        mfree_kern(pages);
        if (entry)
            mfree_kern(entry);
        return 0;
    }
    memset(entry, 0, sizeof(*entry));
    struct cached_lib_page *shrunk = (struct cached_lib_page *)malloc_kern(
        sizeof(struct cached_lib_page) * (u64)num_pages);
    if (shrunk)
    {
        memcpy(shrunk, pages, sizeof(struct cached_lib_page) * (u64)num_pages);
        mfree_kern(pages);
        entry->pages_ = shrunk;
    }
    else
    {
        entry->pages_ = pages;
    }
    entry->num_pages_ = num_pages;
    entry->rel_end_vaddr_ = rel_max_vaddr;
    strncpy(entry->path_, found_path, sizeof(entry->path_) - 1);
    entry->st_dev_ = st->st_dev_;
    entry->ino_ = st->st_ino_;
    entry->size_ = st->size_;
    entry->mtime_ = st->mtime_;
    entry->ehdr_phnum_ = ehdr->e_phnum_;
    u16 dl_cnt = (ehdr->e_phnum_ > MAX_DL_OBJ_PHDRS) ? MAX_DL_OBJ_PHDRS : ehdr->e_phnum_;
    memcpy(entry->dl_phdrs_, phdrs, dl_cnt * sizeof(struct elf64_phdr));
    entry->lib_tmpl_ = *lib_tmpl;
    entry->lib_tmpl_.st_dev_ = st->st_dev_;
    entry->lib_tmpl_.st_ino_ = st->st_ino_;
    copy_parent_dir(found_path, entry->lib_tmpl_.dir_, sizeof(entry->lib_tmpl_.dir_));
    entry->lib_tmpl_.sym_count_ = elf__fetch_sym_count(0, entry->pages_, entry->num_pages_, 0, lib_tmpl->dt_hash_, lib_tmpl->dt_gnu_hash_);
    elf__mk_dynsym_cache(0, entry->pages_, entry->num_pages_, 0, lib_tmpl->dt_symtab_, lib_tmpl->dt_syment_, lib_tmpl->dt_strtab_, lib_tmpl->dt_strsz_, lib_tmpl->dt_hash_, lib_tmpl->dt_gnu_hash_, entry->lib_tmpl_.sym_count_, &entry->sym_cache_);
    if (entry->lib_tmpl_.has_soname_)
        fetch_cached_dyn_str(entry, entry->lib_tmpl_.dt_soname_, entry->lib_tmpl_.soname_, sizeof(entry->lib_tmpl_.soname_));
    if (entry->lib_tmpl_.has_rpath_)
        fetch_cached_dyn_str(entry, entry->lib_tmpl_.dt_rpath_, entry->lib_tmpl_.rpath_, sizeof(entry->lib_tmpl_.rpath_));
    if (entry->lib_tmpl_.has_runpath_)
        fetch_cached_dyn_str(entry, entry->lib_tmpl_.dt_runpath_, entry->lib_tmpl_.runpath_, sizeof(entry->lib_tmpl_.runpath_));
    if (lib_tmpl->dt_strtab_ && num_needed > 0)
    {
        for (int n = 0; n < num_needed && entry->num_needed_ < MAX_NEEDED_DEPS; n++)
        {
            u64 off = needed_offsets[n];
            char *dst = entry->needed_names_[entry->num_needed_];
            if (entry->sym_cache_.strtab_ && off < entry->sym_cache_.strsz_)
            {
                strncpy(dst, entry->sym_cache_.strtab_ + off, 255);
                dst[255] = '\0';
            }
            else
            {
                u64 k = 0;
                while (k < 255 && (!lib_tmpl->dt_strsz_ || off + k < lib_tmpl->dt_strsz_))
                {
                    char ch = 0;
                    if (elf__read_cached_pages(entry->pages_, entry->num_pages_, lib_tmpl->dt_strtab_ + off + k, &ch, 1) != 0 ||
                        ch == '\0')
                        break;
                    dst[k++] = ch;
                }
                dst[k] = '\0';
            }
            if (dst[0])
                entry->num_needed_++;
        }
    }
    if (lib_tmpl->dt_rela_ && lib_tmpl->dt_relasz_ > 0 &&
        lib_tmpl->dt_relasz_ <= MAX_CACHED_LIB_RELA)
    {
        entry->rela_buf_ = (u8 *)malloc_kern(lib_tmpl->dt_relasz_);
        if (entry->rela_buf_)
        {
            if (elf__read_cached_pages(entry->pages_, entry->num_pages_, lib_tmpl->dt_rela_, entry->rela_buf_, lib_tmpl->dt_relasz_) == 0)
            {
                entry->rela_sz_ = lib_tmpl->dt_relasz_;
            }
            else
            {
                mfree_kern(entry->rela_buf_);
                entry->rela_buf_ = 0;
            }
        }
    }
    if (lib_tmpl->dt_jmprel_ && lib_tmpl->dt_pltrelsz_ > 0 &&
        lib_tmpl->dt_pltrelsz_ <= MAX_CACHED_LIB_RELA)
    {
        entry->jmprel_buf_ = (u8 *)malloc_kern(lib_tmpl->dt_pltrelsz_);
        if (entry->jmprel_buf_)
        {
            if (elf__read_cached_pages(entry->pages_, entry->num_pages_, lib_tmpl->dt_jmprel_, entry->jmprel_buf_, lib_tmpl->dt_pltrelsz_) == 0)
            {
                entry->jmprel_sz_ = lib_tmpl->dt_pltrelsz_;
            }
            else
            {
                mfree_kern(entry->jmprel_buf_);
                entry->jmprel_buf_ = 0;
            }
        }
    }
    entry->is_valid_ = true;
    return entry;
}
int elf__map_cached_shared_lib(u64 *pml4, const struct shared_lib_cache_entry *entry, const char *lib_name, int slot_idx, u64 lib_base, struct loaded_shared_lib *out_lib, struct needed_req *needed_queue, int *queue_len, int queue_cap, struct elf_init_fini_info *out_initfini)
{
    u64 zero_pg = ensure_dyn_zero_page();
    for (int p = 0; p < entry->num_pages_; p++)
    {
        const struct cached_lib_page *cp = &entry->pages_[p];
        u64 curr_vaddr = lib_base + cp->rel_vaddr_;
        if (curr_vaddr < lib_base || !is_elf_user_range_valid(curr_vaddr, 4096ULL) ||
            curr_vaddr >= (ELF_USER_STACK_TOP - 0x800000ULL))
            return -err_noexec;
        if (!(cp->flags_ & PAGE_WRITE) && cp->ro_phys_)
        {
            if (pmm__fetch_ref(cp->ro_phys_) < 60000U)
            {
                pmm__inc_ref(cp->ro_phys_);
                if (!vmm__map_page(pml4, curr_vaddr, cp->ro_phys_, cp->flags_))
                {
                    pmm__mfree_page((void *)cp->ro_phys_);
                    return -err_nomem;
                }
            }
            else
            {
                u64 phys = (u64)pmm__malloc_page_raw();
                if (!phys)
                    return -err_nomem;
                memcpy((void *)phys, (const void *)cp->ro_phys_, 4096);
                if (!vmm__map_page(pml4, curr_vaddr, phys, cp->flags_))
                {
                    pmm__mfree_page((void *)phys);
                    return -err_nomem;
                }
            }
        }
        else
        {
            u64 cow_src = cp->rw_phys_ ? cp->rw_phys_ : zero_pg;
            if (cow_src && pmm__fetch_ref(cow_src) < 60000U)
            {
                pmm__inc_ref(cow_src);
                u64 cow_flags = (cp->flags_ & ~PAGE_WRITE) | PAGE_COW;
                if (!vmm__map_page(pml4, curr_vaddr, cow_src, cow_flags))
                {
                    pmm__mfree_page((void *)cow_src);
                    return -err_nomem;
                }
            }
            else
            {
                u64 phys = cp->rw_phys_ ? (u64)pmm__malloc_page_raw() : (u64)pmm__malloc_page();
                if (!phys)
                    return -err_nomem;
                if (cp->rw_phys_)
                    memcpy((void *)phys, (const void *)cp->rw_phys_, 4096);
                if (!vmm__map_page(pml4, curr_vaddr, phys, cp->flags_))
                {
                    pmm__mfree_page((void *)phys);
                    return -err_nomem;
                }
            }
        }
    }
    *out_lib = entry->lib_tmpl_;
    strncpy(out_lib->name_, lib_name, 255);
    out_lib->name_[255] = '\0';
    out_lib->base_vaddr_ = lib_base;
    out_lib->end_vaddr_ = lib_base + entry->rel_end_vaddr_;
    if (needed_queue && queue_len)
    {
        for (int n = 0; n < entry->num_needed_ && *queue_len < queue_cap; n++)
        {
            strncpy(needed_queue[*queue_len].name_, entry->needed_names_[n], 255);
            needed_queue[*queue_len].name_[255] = '\0';
            needed_queue[*queue_len].req_idx_ = slot_idx;
            if (needed_queue[*queue_len].name_[0])
                (*queue_len)++;
        }
    }
    if (out_initfini && out_initfini->num_dl_objs_ < MAX_DL_OBJS)
    {
        struct elf_dl_obj_info *dobj = &out_initfini->dl_objs_[out_initfini->num_dl_objs_++];
        memset(dobj, 0, sizeof(*dobj));
        const char *dname = entry->path_[0] ? entry->path_ : lib_name;
        strncpy(dobj->name_, dname, sizeof(dobj->name_) - 1);
        dobj->base_vaddr_ = lib_base;
        u16 cnt = (entry->ehdr_phnum_ > MAX_DL_OBJ_PHDRS) ? MAX_DL_OBJ_PHDRS : entry->ehdr_phnum_;
        dobj->phnum_ = cnt;
        memcpy(dobj->phdrs_, entry->dl_phdrs_, cnt * sizeof(struct elf64_phdr));
    }
    return 0;
}
struct shared_lib_cache_entry *elf__grp_shared_cache(const char *path, const struct stat *st)
{
    irq_flags_t flags;
    spin_lock_irqsave(&shared_lib_cache_lock__, &flags);
    struct shared_lib_cache_entry *hit = 0;
    for (int i = 0; i < MAX_CACHED_SHARED_LIBS; i++)
    {
        struct shared_lib_cache_entry *e = shared_lib_cache__[i];
        if (e && e->is_valid_ &&
            e->st_dev_ == st->st_dev_ &&
            e->ino_ == st->st_ino_ &&
            e->size_ == st->size_ &&
            e->mtime_ == st->mtime_ &&
            is_elf_case_eq(e->path_, path))
        {
            e->pin_count_++;
            e->last_use_ = ++shared_lib_use_seq__;
            hit = e;
            break;
        }
    }
    spin_unlock_irqrestore(&shared_lib_cache_lock__, flags);
    return hit;
}
struct shared_lib_cache_entry *elf__add_shared_cache(struct shared_lib_cache_entry *cand, const struct stat *st)
{
    struct shared_lib_cache_entry *evicted = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&shared_lib_cache_lock__, &flags);
    for (int i = 0; i < MAX_CACHED_SHARED_LIBS; i++)
    {
        struct shared_lib_cache_entry *e = shared_lib_cache__[i];
        if (e && e->is_valid_ &&
            e->st_dev_ == st->st_dev_ &&
            e->ino_ == st->st_ino_ &&
            e->size_ == st->size_ &&
            e->mtime_ == st->mtime_ &&
            is_elf_case_eq(e->path_, cand->path_))
        {
            e->pin_count_++;
            e->last_use_ = ++shared_lib_use_seq__;
            spin_unlock_irqrestore(&shared_lib_cache_lock__, flags);
            mfree_shared_cache_entry(cand);
            return e;
        }
    }
    int slot = -1;
    for (int i = 0; i < MAX_CACHED_SHARED_LIBS; i++)
    {
        if (!shared_lib_cache__[i])
        {
            slot = i;
            break;
        }
    }
    if (slot < 0)
    {
        u64 best_use = ~0ULL;
        for (int i = 0; i < MAX_CACHED_SHARED_LIBS; i++)
        {
            struct shared_lib_cache_entry *e = shared_lib_cache__[i];
            if (e && e->pin_count_ == 0)
            {
                if (!e->is_valid_)
                {
                    slot = i;
                    break;
                }
                if (e->last_use_ < best_use)
                {
                    best_use = e->last_use_;
                    slot = i;
                }
            }
        }
        if (slot >= 0)
        {
            evicted = shared_lib_cache__[slot];
            shared_lib_cache__[slot] = 0;
        }
    }
    if (slot >= 0)
    {
        cand->pin_count_ = 1;
        cand->last_use_ = ++shared_lib_use_seq__;
        shared_lib_cache__[slot] = cand;
        rebuild_dyn_bloom__();
        spin_unlock_irqrestore(&shared_lib_cache_lock__, flags);
        if (evicted)
            mfree_shared_cache_entry(evicted);
        return cand;
    }
    spin_unlock_irqrestore(&shared_lib_cache_lock__, flags);
    return 0;
}
void elf__unpin_shared_cache(const struct shared_lib_cache_entry *entry)
{
    if (!entry)
        return;
    struct shared_lib_cache_entry *to_free = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&shared_lib_cache_lock__, &flags);
    struct shared_lib_cache_entry *mut = (struct shared_lib_cache_entry *)entry;
    if (mut->pin_count_ > 0)
        mut->pin_count_--;
    if (!mut->is_valid_ && mut->pin_count_ == 0)
    {
        for (int i = 0; i < MAX_CACHED_SHARED_LIBS; i++)
        {
            if (shared_lib_cache__[i] == mut)
                shared_lib_cache__[i] = 0;
        }
        to_free = mut;
    }
    spin_unlock_irqrestore(&shared_lib_cache_lock__, flags);
    if (to_free)
        mfree_shared_cache_entry(to_free);
}
void elf__dyn_cache_inval_path(const char *path)
{
    if (!path || !path[0])
        return;
    if (__atomic_load_n(&dyn_ino_bloom__, __ATOMIC_ACQUIRE) == 0)
        return;
    struct shared_lib_cache_entry *to_free[MAX_CACHED_SHARED_LIBS];
    int free_cnt = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&shared_lib_cache_lock__, &flags);
    for (int i = 0; i < MAX_CACHED_SHARED_LIBS; i++)
    {
        struct shared_lib_cache_entry *e = shared_lib_cache__[i];
        if (!e)
            continue;
        if (is_elf_case_eq(e->path_, path))
        {
            e->is_valid_ = false;
            shared_lib_cache__[i] = 0;
            if (e->pin_count_ == 0 && free_cnt < MAX_CACHED_SHARED_LIBS)
                to_free[free_cnt++] = e;
        }
    }
    rebuild_dyn_bloom__();
    spin_unlock_irqrestore(&shared_lib_cache_lock__, flags);
    for (int i = 0; i < free_cnt; i++)
        mfree_shared_cache_entry(to_free[i]);
}
void elf__dyn_cache_inval_ino(u32 dev, u32 ino)
{
    if (ino == 0)
        return;
    u64 bit = dyn_ino_bloom_bit(dev, (u64)ino);
    if ((__atomic_load_n(&dyn_ino_bloom__, __ATOMIC_ACQUIRE) & bit) != bit)
        return;
    struct shared_lib_cache_entry *to_free[MAX_CACHED_SHARED_LIBS];
    int free_cnt = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&shared_lib_cache_lock__, &flags);
    for (int i = 0; i < MAX_CACHED_SHARED_LIBS; i++)
    {
        struct shared_lib_cache_entry *e = shared_lib_cache__[i];
        if (e && e->st_dev_ == dev && e->ino_ == (u64)ino)
        {
            e->is_valid_ = false;
            shared_lib_cache__[i] = 0;
            if (e->pin_count_ == 0 && free_cnt < MAX_CACHED_SHARED_LIBS)
                to_free[free_cnt++] = e;
        }
    }
    rebuild_dyn_bloom__();
    spin_unlock_irqrestore(&shared_lib_cache_lock__, flags);
    for (int i = 0; i < free_cnt; i++)
        mfree_shared_cache_entry(to_free[i]);
}
void elf__dyn_cache_inval_dev(u32 dev)
{
    if (__atomic_load_n(&dyn_ino_bloom__, __ATOMIC_ACQUIRE) == 0)
        return;
    struct shared_lib_cache_entry *to_free[MAX_CACHED_SHARED_LIBS];
    int free_cnt = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&shared_lib_cache_lock__, &flags);
    for (int i = 0; i < MAX_CACHED_SHARED_LIBS; i++)
    {
        struct shared_lib_cache_entry *e = shared_lib_cache__[i];
        if (e && e->st_dev_ == dev)
        {
            e->is_valid_ = false;
            shared_lib_cache__[i] = 0;
            if (e->pin_count_ == 0 && free_cnt < MAX_CACHED_SHARED_LIBS)
                to_free[free_cnt++] = e;
        }
    }
    rebuild_dyn_bloom__();
    spin_unlock_irqrestore(&shared_lib_cache_lock__, flags);
    for (int i = 0; i < free_cnt; i++)
        mfree_shared_cache_entry(to_free[i]);
}
int elf__dyn_cache_shrink(int max_pages)
{
    if (max_pages <= 0)
        return 0;
    struct shared_lib_cache_entry *to_free[MAX_CACHED_SHARED_LIBS];
    int free_cnt = 0;
    int freed_pages = 0;
    irq_flags_t flags = irq_save();
    if (!smp__trylock(&shared_lib_cache_lock__))
    {
        irq_restore(flags);
        return 0;
    }
    while (freed_pages < max_pages && free_cnt < MAX_CACHED_SHARED_LIBS)
    {
        int best = -1;
        u64 oldest = ~0ULL;
        for (int i = 0; i < MAX_CACHED_SHARED_LIBS; i++)
        {
            struct shared_lib_cache_entry *e = shared_lib_cache__[i];
            if (!e || e->pin_count_ > 0)
                continue;
            if (e->last_use_ < oldest)
            {
                oldest = e->last_use_;
                best = i;
            }
        }
        if (best < 0)
            break;
        struct shared_lib_cache_entry *victim = shared_lib_cache__[best];
        victim->is_valid_ = false;
        shared_lib_cache__[best] = 0;
        to_free[free_cnt++] = victim;
        freed_pages += (victim->num_pages_ > 0) ? victim->num_pages_ : 1;
    }
    if (free_cnt > 0)
        rebuild_dyn_bloom__();
    spin_unlock_irqrestore(&shared_lib_cache_lock__, flags);
    for (int i = 0; i < free_cnt; i++)
        mfree_shared_cache_entry(to_free[i]);
    return freed_pages;
}
u64 elf__dyn_cache_pages(void)
{
    u64 total = 0;
    irq_flags_t flags = irq_save();
    if (!smp__trylock(&shared_lib_cache_lock__))
    {
        irq_restore(flags);
        return 0ULL;
    }
    for (int i = 0; i < MAX_CACHED_SHARED_LIBS; i++)
    {
        struct shared_lib_cache_entry *e = shared_lib_cache__[i];
        if (e && e->num_pages_ > 0)
            total += (u64)e->num_pages_;
    }
    spin_unlock_irqrestore(&shared_lib_cache_lock__, flags);
    return total;
}

// end