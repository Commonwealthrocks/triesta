// heap.c
// last updated: 17/11/2026
#include "heap.h"
#include "slab.h"
void heap__init(void)
{
    slab__init();
}
void *malloc_kern(u64 size)
{
    return malloc_slab(size);
}
void mfree_kern(void *ptr)
{
    mfree_slab(ptr);
}

// end