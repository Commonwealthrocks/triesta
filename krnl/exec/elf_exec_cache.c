// elf_exec_cache.c
// last updated: 17/11/2026
#include "elf_internal.h"
#include "mm/heap.h"
#include "dlib/string.h"
static struct exec_cache_entry exec_cache__[MAX_CACHED_EXECS];
static smp_spinlock_t exec_cache_lock__ = SMP_SPINLOCK_INIT;
static u64 exec_cache_seq__ = 0;
static int exec_cache_total_pages__ = 0;
static int fetch_exec_cache_budget(void)
{
    u64 total_mem = pmm__fetch_total_mem();
    if (total_mem >= 768ULL * 1024ULL * 1024ULL)
        return 32768;
    if (total_mem >= 256ULL * 1024ULL * 1024ULL)
        return 12288;
    return 0;
}
// locked: caller must hold exec_cache_lock__ ->
static void rm_exec_cache_entry__(struct exec_cache_entry *e)
{
    if (!e)
        return;
    for (int i = 0; i < e->num_pages_; i++)
    {
        struct cached_exec_page *cp =
            &e->chunks_[i / EXEC_PAGE_CHUNK_CAP][i % EXEC_PAGE_CHUNK_CAP];
        if (cp->phys_)
        {
            pmm__mfree_page((void *)cp->phys_);
            cp->phys_ = 0;
        }
    }
    for (int c = 0; c < e->num_chunks_; c++)
    {
        if (e->chunks_[c])
        {
            pmm__mfree_page((void *)e->chunks_[c]);
            e->chunks_[c] = 0;
        }
    }
    if (e->phdrs_)
    {
        mfree_kern(e->phdrs_);
        e->phdrs_ = 0;
    }
    exec_cache_total_pages__ -= e->num_pages_;
    if (exec_cache_total_pages__ < 0)
        exec_cache_total_pages__ = 0;
    e->is_valid_ = false;
    e->pin_count_ = 0;
    e->num_chunks_ = 0;
    e->num_pages_ = 0;
    e->tls_phdr_ = 0;
}
void elf__exec_cache_inval_path(const char *path)
{
    if (!path || path[0] == '\0')
        return;
    const char *base = path;
    for (const char *p = path; *p; p++)
    {
        if (*p == '/' || *p == '\\')
            base = p + 1;
    }
    irq_flags_t flags;
    spin_lock_irqsave(&exec_cache_lock__, &flags);
    for (int i = 0; i < MAX_CACHED_EXECS; i++)
    {
        struct exec_cache_entry *e = &exec_cache__[i];
        if (!e->is_valid_ || e->pin_count_ > 0)
            continue;
        const char *ebase = e->path_;
        for (const char *p = e->path_; *p; p++)
        {
            if (*p == '/' || *p == '\\')
                ebase = p + 1;
        }
        if (strcmp(e->path_, path) == 0 || strcmp(ebase, base) == 0)
            rm_exec_cache_entry__(e);
    }
    spin_unlock_irqrestore(&exec_cache_lock__, flags);
}
static bool is_page_zero(const void *page_ptr)
{
    const u64 *w = (const u64 *)page_ptr;
    for (int i = 0; i < 512; i++)
    {
        if (w[i] != 0)
            return false;
    }
    return true;
}
struct exec_cache_entry *elf__grp_pin_exec_cache(const char *path, const struct stat *st, const struct elf64_ehdr *ehdr)
{
    if (!path || !st || !ehdr)
        return 0;
    irq_flags_t flags;
    spin_lock_irqsave(&exec_cache_lock__, &flags);
    for (int i = 0; i < MAX_CACHED_EXECS; i++)
    {
        struct exec_cache_entry *e = &exec_cache__[i];
        if (!e->is_valid_)
            continue;
        if (e->st_ino_ == st->st_ino_ && e->st_dev_ == st->st_dev_ &&
            e->size_ == st->size_ && e->mtime_ == st->mtime_ &&
            e->ehdr_.e_entry_ == ehdr->e_entry_ &&
            e->ehdr_.e_phnum_ == ehdr->e_phnum_ &&
            strcmp(e->path_, path) == 0)
        {
            e->pin_count_++;
            e->last_use_ = ++exec_cache_seq__;
            spin_unlock_irqrestore(&exec_cache_lock__, flags);
            return e;
        }
    }
    spin_unlock_irqrestore(&exec_cache_lock__, flags);
    return 0;
}
void elf__unpin_exec_cache(struct exec_cache_entry *entry)
{
    if (!entry)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&exec_cache_lock__, &flags);
    if (entry->pin_count_ > 0)
        entry->pin_count_--;
    spin_unlock_irqrestore(&exec_cache_lock__, flags);
}
int elf__map_cached_exec(u64 *new_pml4, const struct exec_cache_entry *entry)
{
    for (int i = 0; i < entry->num_pages_; i++)
    {
        const struct cached_exec_page *cp =
            &entry->chunks_[i / EXEC_PAGE_CHUNK_CAP][i % EXEC_PAGE_CHUNK_CAP];
        u64 curr_vaddr = cp->meta_ & ~0xFFFULL;
        u64 page_flags = (cp->meta_ & 0x7FFULL) | ((cp->meta_ & (1ULL << 11)) ? PAGE_NX : 0ULL);
        if (!(page_flags & PAGE_WRITE) && cp->phys_)
        {
            if (pmm__fetch_ref(cp->phys_) < 60000U)
            {
                pmm__inc_ref(cp->phys_);
                if (!vmm__map_page(new_pml4, curr_vaddr, cp->phys_, page_flags))
                {
                    pmm__mfree_page((void *)cp->phys_);
                    return -err_nomem;
                }
            }
            else
            {
                u64 p = (u64)pmm__malloc_page();
                if (!p)
                    return -err_nomem;
                memcpy((void *)p, (const void *)cp->phys_, 4096);
                if (!vmm__map_page(new_pml4, curr_vaddr, p, page_flags))
                {
                    pmm__mfree_page((void *)p);
                    return -err_nomem;
                }
            }
        }
        else
        {
            u64 p = (u64)pmm__malloc_page();
            if (!p)
                return -err_nomem;
            if (cp->phys_)
                memcpy((void *)p, (const void *)cp->phys_, 4096);
            else
                memset((void *)p, 0, 4096);
            if (!vmm__map_page(new_pml4, curr_vaddr, p, page_flags))
            {
                pmm__mfree_page((void *)p);
                return -err_nomem;
            }
        }
    }
    return 0;
}
static bool is_seg_page_seen(const struct elf64_phdr *phdrs, int idx, u64 pv)
{
    for (int k = 0; k < idx; k++)
    {
        if (phdrs[k].p_type_ != PT_LOAD || phdrs[k].p_memsz_ == 0)
            continue;
        u64 k_start = phdrs[k].p_vaddr_ & ~0xFFFULL;
        u64 k_end = (phdrs[k].p_vaddr_ + phdrs[k].p_memsz_ + 4095ULL) & ~0xFFFULL;
        if (pv >= k_start && pv < k_end)
            return true;
    }
    return false;
}
static void mfree_exec_staging(struct cached_exec_page **chunks, int num_chunks, int page_cnt, struct elf64_phdr *phdrs_copy)
{
    for (int p = 0; p < page_cnt; p++)
    {
        struct cached_exec_page *cp =
            &chunks[p / EXEC_PAGE_CHUNK_CAP][p % EXEC_PAGE_CHUNK_CAP];
        if (cp->phys_)
            pmm__mfree_page((void *)cp->phys_);
    }
    for (int c = 0; c < num_chunks; c++)
        pmm__mfree_page((void *)chunks[c]);
    mfree_kern(phdrs_copy);
}
void elf__add_exec_cache(const char *path, const struct stat *st, const struct elf64_ehdr *ehdr, const struct elf64_phdr *phdrs, u64 *src_pml4)
{
    int budget = fetch_exec_cache_budget();
    if (budget <= 0 || !path || !st || st->size_ == 0 || strlen(path) >= 256)
        return;
    int unique_pages = 0;
    for (int i = 0; i < ehdr->e_phnum_; i++)
    {
        const struct elf64_phdr *ph = &phdrs[i];
        if (ph->p_type_ != PT_LOAD || ph->p_memsz_ == 0)
            continue;
        u64 a_start = ph->p_vaddr_ & ~0xFFFULL;
        u64 a_end = (ph->p_vaddr_ + ph->p_memsz_ + 4095ULL) & ~0xFFFULL;
        for (u64 pv = a_start; pv < a_end; pv += 4096ULL)
        {
            if (!is_seg_page_seen(phdrs, i, pv))
                unique_pages++;
        }
    }
    if (unique_pages == 0 ||
        unique_pages > MAX_EXEC_CHUNKS * EXEC_PAGE_CHUNK_CAP ||
        unique_pages > budget)
        return;
    int need_chunks = (unique_pages + EXEC_PAGE_CHUNK_CAP - 1) / EXEC_PAGE_CHUNK_CAP;
    struct cached_exec_page *chunks[MAX_EXEC_CHUNKS];
    memset(chunks, 0, sizeof(chunks));
    for (int c = 0; c < need_chunks; c++)
    {
        chunks[c] = (struct cached_exec_page *)pmm__malloc_page();
        if (!chunks[c])
        {
            for (int j = 0; j < c; j++)
                pmm__mfree_page((void *)chunks[j]);
            return;
        }
        memset(chunks[c], 0, 4096);
    }
    struct elf64_phdr *phdrs_copy =
        (struct elf64_phdr *)malloc_kern(ehdr->e_phnum_ * sizeof(struct elf64_phdr));
    if (!phdrs_copy)
    {
        for (int j = 0; j < need_chunks; j++)
            pmm__mfree_page((void *)chunks[j]);
        return;
    }
    memcpy(phdrs_copy, phdrs, ehdr->e_phnum_ * sizeof(struct elf64_phdr));
    const struct elf64_phdr *tls_copy = 0;
    for (int i = 0; i < ehdr->e_phnum_; i++)
    {
        if (phdrs_copy[i].p_type_ == PT_TLS)
        {
            tls_copy = &phdrs_copy[i];
            break;
        }
    }
    int page_idx = 0;
    bool is_ok = true;
    for (int i = 0; i < ehdr->e_phnum_ && is_ok; i++)
    {
        const struct elf64_phdr *ph = &phdrs[i];
        if (ph->p_type_ != PT_LOAD || ph->p_memsz_ == 0)
            continue;
        u64 a_start = ph->p_vaddr_ & ~0xFFFULL;
        u64 a_end = (ph->p_vaddr_ + ph->p_memsz_ + 4095ULL) & ~0xFFFULL;
        for (u64 pv = a_start; pv < a_end; pv += 4096ULL)
        {
            if (is_seg_page_seen(phdrs, i, pv))
                continue;
            u64 *pte = vmm__fetch_pte(src_pml4, pv);
            if (!pte || !(*pte & PAGE_PRESENT))
            {
                is_ok = false;
                break;
            }
            u64 pte_val = *pte;
            u64 src_phys = pte_val & PTE_ADDR_MASK;
            u64 page_flags = PAGE_PRESENT | PAGE_USER;
            if (pte_val & PAGE_WRITE)
                page_flags |= PAGE_WRITE;
            if (pte_val & PAGE_NX)
                page_flags |= PAGE_NX;
            u64 cached_phys = 0;
            if (!(page_flags & PAGE_WRITE))
            {
                if (pmm__fetch_ref(src_phys) < 60000U)
                {
                    pmm__inc_ref(src_phys);
                    cached_phys = src_phys;
                }
                else
                {
                    cached_phys = (u64)pmm__malloc_page();
                    if (!cached_phys)
                    {
                        is_ok = false;
                        break;
                    }
                    memcpy((void *)cached_phys, (const void *)src_phys, 4096);
                }
            }
            else if (!is_page_zero((const void *)src_phys))
            {
                cached_phys = (u64)pmm__malloc_page();
                if (!cached_phys)
                {
                    is_ok = false;
                    break;
                }
                memcpy((void *)cached_phys, (const void *)src_phys, 4096);
            }
            struct cached_exec_page *cp = &chunks[page_idx / EXEC_PAGE_CHUNK_CAP][page_idx % EXEC_PAGE_CHUNK_CAP];
            cp->meta_ = (pv & ~0xFFFULL) | (page_flags & 0x7FFULL) | ((page_flags & PAGE_NX) ? (1ULL << 11) : 0ULL);
            cp->phys_ = cached_phys;
            page_idx++;
        }
    }
    if (!is_ok)
    {
        mfree_exec_staging(chunks, need_chunks, page_idx, phdrs_copy);
        return;
    }
    irq_flags_t flags;
    spin_lock_irqsave(&exec_cache_lock__, &flags);
    for (int i = 0; i < MAX_CACHED_EXECS; i++)
    {
        struct exec_cache_entry *e = &exec_cache__[i];
        if (e->is_valid_ && e->st_ino_ == st->st_ino_ &&
            e->st_dev_ == st->st_dev_ && e->size_ == st->size_ &&
            e->mtime_ == st->mtime_ && strcmp(e->path_, path) == 0)
        {
            spin_unlock_irqrestore(&exec_cache_lock__, flags);
            mfree_exec_staging(chunks, need_chunks, page_idx, phdrs_copy);
            return;
        }
    }
    while (exec_cache_total_pages__ + page_idx > budget)
    {
        int victim = -1;
        u64 oldest = ~0ULL;
        for (int i = 0; i < MAX_CACHED_EXECS; i++)
        {
            if (exec_cache__[i].is_valid_ &&
                exec_cache__[i].pin_count_ == 0 &&
                exec_cache__[i].last_use_ < oldest)
            {
                oldest = exec_cache__[i].last_use_;
                victim = i;
            }
        }
        if (victim < 0)
            break;
        rm_exec_cache_entry__(&exec_cache__[victim]);
    }
    int slot = -1;
    for (int i = 0; i < MAX_CACHED_EXECS; i++)
    {
        if (!exec_cache__[i].is_valid_)
        {
            slot = i;
            break;
        }
    }
    if (slot < 0)
    {
        u64 oldest = ~0ULL;
        for (int i = 0; i < MAX_CACHED_EXECS; i++)
        {
            if (exec_cache__[i].pin_count_ == 0 && exec_cache__[i].last_use_ < oldest)
            {
                oldest = exec_cache__[i].last_use_;
                slot = i;
            }
        }
        if (slot >= 0)
            rm_exec_cache_entry__(&exec_cache__[slot]);
    }
    if (slot < 0 || exec_cache_total_pages__ + page_idx > budget)
    {
        spin_unlock_irqrestore(&exec_cache_lock__, flags);
        mfree_exec_staging(chunks, need_chunks, page_idx, phdrs_copy);
        return;
    }
    struct exec_cache_entry *dst = &exec_cache__[slot];
    memset(dst, 0, sizeof(*dst));
    dst->is_valid_ = true;
    dst->pin_count_ = 0;
    dst->last_use_ = ++exec_cache_seq__;
    strcpy(dst->path_, path);
    dst->st_dev_ = st->st_dev_;
    dst->st_ino_ = st->st_ino_;
    dst->size_ = st->size_;
    dst->mtime_ = st->mtime_;
    dst->ehdr_ = *ehdr;
    dst->phdrs_ = phdrs_copy;
    dst->tls_phdr_ = tls_copy;
    dst->num_chunks_ = need_chunks;
    dst->num_pages_ = page_idx;
    for (int c = 0; c < need_chunks; c++)
        dst->chunks_[c] = chunks[c];
    exec_cache_total_pages__ += page_idx;
    spin_unlock_irqrestore(&exec_cache_lock__, flags);
}

// end