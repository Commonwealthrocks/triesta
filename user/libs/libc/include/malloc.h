// malloc.h
// last updated: 29/11/2026
#pragma once
#include <stddef.h>
#include <stdlib.h>
#ifdef __cplusplus
extern "C"
{
#endif
    size_t malloc_usable_size(void *ptr);
#ifdef __cplusplus
}
#endif

// end