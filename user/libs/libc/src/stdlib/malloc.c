// malloc.c
// last updated: 26/12/2026
#include <errno.h>
#include <malloc.h>
#include <sched.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <triesta_types.h>
#include <unistd.h>
#define BLOCK_MAGIC 0x4D454D31U   // "MEM1" (sbrk heap block)
#define MMAP_MAGIC 0x4D4D4150U    // "MMAP" (direct mmap allocation)
#define ALIGNED_MAGIC 0x414C474EU // "ALGN" (aligned sub allocation wrapper)
#define CHUNK_SIZE 65536UL
#define MMAP_THRESHOLD (128UL * 1024UL)
#define NUM_FREE_BINS 26
struct blk_hdr
{
    usize size_;
    struct blk_hdr *next_;
    struct blk_hdr *prev_;
    int is_free_;
    u32 magic_;
};
// stored inside the payload of free blocks (>= 16 bytes guaranteed)
struct free_links
{
    struct blk_hdr *prev_free_;
    struct blk_hdr *next_free_;
};
#define HEADER_SIZE sizeof(struct blk_hdr)
static struct blk_hdr *heap_start__ = 0;
static struct blk_hdr *heap_tail__ = 0;
static struct blk_hdr *free_bins__[NUM_FREE_BINS];
static u32 free_bin_bitmap__ = 0;
static usize sbrk_chunk_cnt__ = 0;
static volatile u32 heap_lock__ = 0;
static inline void acquire_heap_lock(void)
{
    u32 exp = 0;
    if (__atomic_compare_exchange_n(&heap_lock__, &exp, 1U, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
        return;
    for (int spin = 0; spin < 32; spin++)
    {
        if (__atomic_load_n(&heap_lock__, __ATOMIC_RELAXED) == 0)
        {
            exp = 0;
            if (__atomic_compare_exchange_n(&heap_lock__, &exp, 1U, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
                return;
        }
        __asm__ __volatile__("pause" ::: "memory");
    }
    for (;;)
    {
        if (__atomic_exchange_n(&heap_lock__, 2U, __ATOMIC_ACQUIRE) == 0)
            return;
        syscall4(SYS_FUTEX, (i64)&heap_lock__, FUTEX_WAIT, 2, 0);
    }
}
static inline void release_heap_lock(void)
{
    if (__atomic_exchange_n(&heap_lock__, 0U, __ATOMIC_RELEASE) == 2U)
        syscall4(SYS_FUTEX, (i64)&heap_lock__, FUTEX_WAKE, 1, 0);
}
static inline int size_to_bin(usize size)
{
    if (size <= 256UL)
    {
        if (size < 16UL)
            return 0;
        return (int)(size >> 4) - 1;
    }
    u32 bit = 63U - (u32)__builtin_clzll((u64)(size - 1UL));
    int bin = 16 + (int)(bit - 8U);
    if (bin >= NUM_FREE_BINS)
        bin = NUM_FREE_BINS - 1;
    return bin;
}
static inline struct free_links *fetch_blk_links(struct blk_hdr *blk)
{
    return (struct free_links *)((char *)blk + HEADER_SIZE);
}
// locked: caller must hold heap_lock__ ->
static void ins_freelist__(struct blk_hdr *blk)
{
    if (!blk || blk->size_ < 16UL)
        return;
    int bin = size_to_bin(blk->size_);
    struct blk_hdr *head = free_bins__[bin];
    struct free_links *links = fetch_blk_links(blk);
    links->prev_free_ = 0;
    links->next_free_ = head;
    if (head)
        fetch_blk_links(head)->prev_free_ = blk;
    free_bins__[bin] = blk;
    free_bin_bitmap__ |= (1U << bin);
}
// locked: caller must hold heap_lock__ ->
static void rm_freelist__(struct blk_hdr *blk)
{
    if (!blk || blk->size_ < 16UL)
        return;
    int bin = size_to_bin(blk->size_);
    struct free_links *links = fetch_blk_links(blk);
    struct blk_hdr *pf = links->prev_free_;
    struct blk_hdr *nf = links->next_free_;
    if (pf)
        fetch_blk_links(pf)->next_free_ = nf;
    else
    {
        free_bins__[bin] = nf;
        if (!nf)
            free_bin_bitmap__ &= ~(1U << bin);
    }
    if (nf)
        fetch_blk_links(nf)->prev_free_ = pf;
    links->prev_free_ = 0;
    links->next_free_ = 0;
}
// locked: caller must hold heap_lock__ ->
static struct blk_hdr *coalesce_blk__(struct blk_hdr *block)
{
    if (!block)
        return 0;
    if (block->next_ && block->next_->is_free_)
    {
        char *curr_end = (char *)block + HEADER_SIZE + block->size_;
        if (curr_end == (char *)block->next_)
        {
            struct blk_hdr *nxt = block->next_;
            rm_freelist__(nxt);
            block->size_ += HEADER_SIZE + nxt->size_;
            block->next_ = nxt->next_;
            if (block->next_)
                block->next_->prev_ = block;
            else
                heap_tail__ = block;
        }
    }
    if (block->prev_ && block->prev_->is_free_)
    {
        char *prev_end = (char *)block->prev_ + HEADER_SIZE + block->prev_->size_;
        if (prev_end == (char *)block)
        {
            struct blk_hdr *prev = block->prev_;
            rm_freelist__(prev);
            prev->size_ += HEADER_SIZE + block->size_;
            prev->next_ = block->next_;
            if (prev->next_)
                prev->next_->prev_ = prev;
            else
                heap_tail__ = prev;
            ins_freelist__(prev);
            return prev;
        }
    }
    ins_freelist__(block);
    return block;
}
// locked: caller must hold heap_lock__ ->
static struct blk_hdr *req_more_mem__(usize min_size)
{
    usize alloc_size = (sbrk_chunk_cnt__ >= 4UL) ? (256UL * 1024UL) : CHUNK_SIZE;
    if (min_size + HEADER_SIZE + 16 > alloc_size)
        alloc_size = ((min_size + HEADER_SIZE + 16 + 4095) / 4096) * 4096;
    void *mem = sbrk((i64)alloc_size);
    if (mem == (void *)-1)
        return 0;
    sbrk_chunk_cnt__++;
    usize raw = (usize)mem;
    usize aligned = (raw + 15UL) & ~15UL;
    usize pad = aligned - raw;
    if (alloc_size <= pad + HEADER_SIZE)
        return 0;
    struct blk_hdr *block = (struct blk_hdr *)aligned;
    block->size_ = (alloc_size - pad - HEADER_SIZE) & ~15UL;
    block->is_free_ = 1;
    block->magic_ = BLOCK_MAGIC;
    block->next_ = 0;
    block->prev_ = 0;
    if (!heap_start__)
    {
        heap_start__ = block;
        heap_tail__ = block;
        ins_freelist__(block);
        return block;
    }
    heap_tail__->next_ = block;
    block->prev_ = heap_tail__;
    heap_tail__ = block;
    return coalesce_blk__(block);
}
// locked: caller must hold heap_lock__ ->
static struct blk_hdr *grp_free_blk__(usize size)
{
    int bin = size_to_bin(size);
    struct blk_hdr *curr = free_bins__[bin];
    if (curr)
    {
        if (bin < 16)
            return curr;
        for (int steps = 0; curr && steps < 32; steps++, curr = fetch_blk_links(curr)->next_free_)
        {
            if (curr->magic_ != BLOCK_MAGIC)
                return 0;
            if (curr->is_free_ && curr->size_ >= size)
                return curr;
        }
    }
    if (bin + 1 < NUM_FREE_BINS)
    {
        u32 mask = free_bin_bitmap__ & (~0U << (bin + 1));
        if (mask)
        {
            int hbin = __builtin_ctz(mask);
            struct blk_hdr *best = free_bins__[hbin];
            if (best && best->magic_ == BLOCK_MAGIC && best->is_free_ && best->size_ >= size)
                return best;
        }
    }
    return 0;
}
// locked: caller must hold heap_lock__ ->
static void *malloc_ex__(usize size, bool *out_is_zeroed)
{
    if (out_is_zeroed)
        *out_is_zeroed = false;
    if (size == 0)
        size = 16UL;
    // 16-byte alignment for SysV SSE/AVX ABI
    if (size > (~(usize)0 - 4096UL - HEADER_SIZE))
        return 0;
    size = (size + 15UL) & ~15UL;
    if (size >= MMAP_THRESHOLD)
    {
        u64 map_len = ((u64)HEADER_SIZE + size + 4095ULL) & ~4095ULL;
        void *mapped = mmap(0, map_len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped == MAP_FAILED || !mapped)
            return 0;
        struct blk_hdr *blk = (struct blk_hdr *)mapped;
        blk->size_ = size;
        blk->next_ = 0;
        blk->prev_ = (struct blk_hdr *)(usize)map_len;
        blk->is_free_ = 0;
        blk->magic_ = MMAP_MAGIC;
        if (out_is_zeroed)
            *out_is_zeroed = true;
        return (void *)((char *)blk + HEADER_SIZE);
    }
    struct blk_hdr *best = grp_free_blk__(size);
    if (!best)
    {
        best = req_more_mem__(size);
        if (!best)
            return 0;
    }
    rm_freelist__(best);
    if (best->size_ >= size + HEADER_SIZE + 32)
    {
        struct blk_hdr *new_block = (struct blk_hdr *)((char *)best + HEADER_SIZE + size);
        new_block->size_ = best->size_ - size - HEADER_SIZE;
        new_block->is_free_ = 1;
        new_block->magic_ = BLOCK_MAGIC;
        new_block->next_ = best->next_;
        new_block->prev_ = best;
        if (new_block->next_)
            new_block->next_->prev_ = new_block;
        else
            heap_tail__ = new_block;
        best->size_ = size;
        best->next_ = new_block;
        ins_freelist__(new_block);
    }
    best->is_free_ = 0;
    return (void *)((char *)best + HEADER_SIZE);
}
// locked: caller must hold heap_lock__ ->
static void *malloc__(usize size)
{
    return malloc_ex__(size, 0);
}
// locked: caller must hold heap_lock__ ->
static void mfree__(void *ptr)
{
    if (!ptr)
        return;
    struct blk_hdr *block = (struct blk_hdr *)((char *)ptr - HEADER_SIZE);
    if (block->magic_ == MMAP_MAGIC)
    {
        u64 map_len = (u64)(usize)block->prev_;
        block->magic_ = 0;
        munmap((void *)block, map_len);
        return;
    }
    if (block->magic_ == ALIGNED_MAGIC)
    {
        void *raw = (void *)block->prev_;
        block->magic_ = 0;
        mfree__(raw);
        return;
    }
    if (block->magic_ != BLOCK_MAGIC || block->is_free_)
        return;
    block->is_free_ = 1;
    coalesce_blk__(block);
}
void *malloc(unsigned long size)
{
    acquire_heap_lock();
    void *res = malloc__(size);
    release_heap_lock();
    if (!res)
        errno = ENOMEM;
    return res;
}
size_t malloc_usable_size(void *ptr)
{
    if (!ptr)
        return 0;
    acquire_heap_lock();
    struct blk_hdr *block = (struct blk_hdr *)((char *)ptr - HEADER_SIZE);
    size_t sz = 0;
    if ((block->magic_ == BLOCK_MAGIC || block->magic_ == MMAP_MAGIC ||
         block->magic_ == ALIGNED_MAGIC) &&
        !block->is_free_)
        sz = (size_t)block->size_;
    release_heap_lock();
    return sz;
}
void free(void *ptr)
{
    if (!ptr)
        return;
    acquire_heap_lock();
    mfree__(ptr);
    release_heap_lock();
}
// locked: caller must hold heap_lock__ ->
static int posix_memalign__(void **memptr, size_t alignment, size_t size)
{
    if (!memptr || alignment < sizeof(void *) || (alignment & (alignment - 1)) != 0)
        return 22;
    if (alignment <= 16)
    {
        void *p = malloc__(size ? size : 1);
        if (!p)
            return 12;
        *memptr = p;
        return 0;
    }
    usize req_size = size ? size : 1;
    if (req_size > (~(usize)0) - alignment - HEADER_SIZE)
        return 12;
    void *raw = malloc__(req_size + alignment + HEADER_SIZE);
    if (!raw)
        return 12;
    uintptr_t aligned = ((uintptr_t)raw + HEADER_SIZE + alignment - 1) & ~(uintptr_t)(alignment - 1);
    struct blk_hdr *hdr = (struct blk_hdr *)(aligned - HEADER_SIZE);
    hdr->size_ = req_size;
    hdr->next_ = (struct blk_hdr *)(uintptr_t)alignment;
    hdr->prev_ = (struct blk_hdr *)raw;
    hdr->is_free_ = 0;
    hdr->magic_ = ALIGNED_MAGIC;
    *memptr = (void *)aligned;
    return 0;
}
void *calloc(unsigned long nmemb, unsigned long size)
{
    if (nmemb == 0 || size == 0)
    {
        void *p = malloc(16);
        if (p)
            memset(p, 0, 16);
        return p;
    }
    if (size > (~0UL) / nmemb)
    {
        errno = ENOMEM;
        return 0;
    }
    usize total = nmemb * size;
    bool is_zeroed = false;
    acquire_heap_lock();
    void *ptr = malloc_ex__(total, &is_zeroed);
    release_heap_lock();
    if (!ptr)
    {
        errno = ENOMEM;
        return 0;
    }
    if (!is_zeroed)
        memset(ptr, 0, total);
    return ptr;
}
void *realloc(void *ptr, unsigned long size)
{
    if (!ptr)
        return malloc(size);
    if (size == 0)
    {
        free(ptr);
        return 0;
    }
    acquire_heap_lock();
    struct blk_hdr *block = (struct blk_hdr *)((char *)ptr - HEADER_SIZE);
    u32 magic = block->magic_;
    if ((magic != BLOCK_MAGIC && magic != MMAP_MAGIC && magic != ALIGNED_MAGIC) || block->is_free_)
    {
        release_heap_lock();
        return 0;
    }
    if (block->size_ >= size)
    {
        if (magic == MMAP_MAGIC && size <= (~(usize)0 - 4096UL - HEADER_SIZE))
        {
            usize aligned_sz = (size + 15UL) & ~15UL;
            u64 old_map_len = (u64)(usize)block->prev_;
            u64 new_map_len = ((u64)HEADER_SIZE + aligned_sz + 4095ULL) & ~4095ULL;
            if (aligned_sz >= MMAP_THRESHOLD && old_map_len >= new_map_len + 65536ULL)
            {
                void *shrunk = mremap((void *)block, old_map_len, new_map_len, MREMAP_MAYMOVE);
                if (shrunk != MAP_FAILED && shrunk)
                {
                    struct blk_hdr *nblk = (struct blk_hdr *)shrunk;
                    nblk->size_ = aligned_sz;
                    nblk->prev_ = (struct blk_hdr *)(usize)new_map_len;
                    release_heap_lock();
                    return (void *)((char *)nblk + HEADER_SIZE);
                }
            }
        }
        release_heap_lock();
        return ptr;
    }
    if (magic == MMAP_MAGIC && size <= (~(usize)0 - 4096UL - HEADER_SIZE))
    {
        usize aligned_sz = (size + 15UL) & ~15UL;
        u64 old_map_len = (u64)(usize)block->prev_;
        u64 new_map_len = ((u64)HEADER_SIZE + aligned_sz + 4095ULL) & ~4095ULL;
        if (new_map_len <= old_map_len)
        {
            block->size_ = aligned_sz;
            release_heap_lock();
            return ptr;
        }
        void *grown = mremap((void *)block, old_map_len, new_map_len, MREMAP_MAYMOVE);
        if (grown != MAP_FAILED && grown)
        {
            struct blk_hdr *nblk = (struct blk_hdr *)grown;
            nblk->size_ = aligned_sz;
            nblk->prev_ = (struct blk_hdr *)(usize)new_map_len;
            release_heap_lock();
            return (void *)((char *)nblk + HEADER_SIZE);
        }
    }
    if (magic == BLOCK_MAGIC && size <= (~(usize)0 - 4096UL - HEADER_SIZE))
    {
        usize need = (size + 15UL) & ~15UL;
        if (block->next_ && block->next_->is_free_ &&
            (char *)block + HEADER_SIZE + block->size_ == (char *)block->next_)
        {
            usize combined = block->size_ + HEADER_SIZE + block->next_->size_;
            if (combined >= need)
            {
                struct blk_hdr *nxt = block->next_;
                rm_freelist__(nxt);
                block->size_ = combined;
                block->next_ = nxt->next_;
                if (block->next_)
                    block->next_->prev_ = block;
                else
                    heap_tail__ = block;
                if (block->size_ >= need + HEADER_SIZE + 32)
                {
                    struct blk_hdr *split = (struct blk_hdr *)((char *)block + HEADER_SIZE + need);
                    split->size_ = block->size_ - need - HEADER_SIZE;
                    split->is_free_ = 1;
                    split->magic_ = BLOCK_MAGIC;
                    split->next_ = block->next_;
                    split->prev_ = block;
                    if (split->next_)
                        split->next_->prev_ = split;
                    else
                        heap_tail__ = split;
                    block->size_ = need;
                    block->next_ = split;
                    ins_freelist__(split);
                }
                release_heap_lock();
                return ptr;
            }
        }
        if (block == heap_tail__ && need < MMAP_THRESHOLD)
        {
            usize grow = need - block->size_;
            usize req = (grow < CHUNK_SIZE) ? CHUNK_SIZE : ((grow + 4095UL) & ~4095UL);
            void *ext = sbrk((i64)req);
            if (ext != (void *)-1)
            {
                sbrk_chunk_cnt__++;
                char *blk_end = (char *)block + HEADER_SIZE + block->size_;
                if ((char *)ext == blk_end)
                {
                    block->size_ += (req & ~15UL);
                    if (block->size_ >= need + HEADER_SIZE + 32)
                    {
                        struct blk_hdr *split = (struct blk_hdr *)((char *)block + HEADER_SIZE + need);
                        split->size_ = block->size_ - need - HEADER_SIZE;
                        split->is_free_ = 1;
                        split->magic_ = BLOCK_MAGIC;
                        split->next_ = 0;
                        split->prev_ = block;
                        block->size_ = need;
                        block->next_ = split;
                        heap_tail__ = split;
                        ins_freelist__(split);
                    }
                    release_heap_lock();
                    return ptr;
                }
                usize raw = (usize)ext;
                usize aligned = (raw + 15UL) & ~15UL;
                usize pad = aligned - raw;
                if (req > pad + HEADER_SIZE)
                {
                    struct blk_hdr *nb = (struct blk_hdr *)aligned;
                    nb->size_ = (req - pad - HEADER_SIZE) & ~15UL;
                    nb->is_free_ = 1;
                    nb->magic_ = BLOCK_MAGIC;
                    nb->next_ = 0;
                    nb->prev_ = heap_tail__;
                    heap_tail__->next_ = nb;
                    heap_tail__ = nb;
                    ins_freelist__(nb);
                }
            }
        }
    }
    usize old_size = block->size_;
    void *new_ptr = 0;
    if (magic == ALIGNED_MAGIC)
    {
        usize align = (usize)(uintptr_t)block->next_;
        if (align < sizeof(void *) || (align & (align - 1)) != 0)
            align = 16UL;
        if (posix_memalign__(&new_ptr, align, size) != 0)
            new_ptr = 0;
    }
    else
        new_ptr = malloc__(size);
    if (new_ptr)
    {
        memcpy(new_ptr, ptr, old_size);
        mfree__(ptr);
    }
    release_heap_lock();
    if (!new_ptr)
        errno = ENOMEM;
    return new_ptr;
}
int posix_memalign(void **memptr, size_t alignment, size_t size)
{
    acquire_heap_lock();
    int rc = posix_memalign__(memptr, alignment, size);
    release_heap_lock();
    return rc;
}
void *aligned_alloc(size_t alignment, size_t size)
{
    void *p = 0;
    if (alignment < sizeof(void *))
        alignment = sizeof(void *);
    if (posix_memalign(&p, alignment, size) != 0)
        return 0;
    return p;
}
void __libc_malloc_atfork_prepare(void)
{
    acquire_heap_lock();
}
void __libc_malloc_atfork_parent(void)
{
    release_heap_lock();
}
void __libc_malloc_atfork_child(void)
{
    __atomic_store_n(&heap_lock__, 0U, __ATOMIC_RELAXED);
}

// end