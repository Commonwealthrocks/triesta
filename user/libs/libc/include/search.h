// search.h
// last updated: 17/11/2026
#pragma once
#include <stddef.h>
typedef enum
{
    preorder,
    postorder,
    endorder,
    leaf
} VISIT;
typedef enum
{
    FIND,
    ENTER
} ACTION;
typedef struct entry
{
    char *key;
    void *data;
} ENTRY;
#ifdef __cplusplus
extern "C"
{
#endif
    void *tsearch(const void *key, void **rootp, int (*compar)(const void *, const void *));
    void *tfind(const void *key, void *const *rootp, int (*compar)(const void *, const void *));
    void *tdelete(const void *key, void **rootp, int (*compar)(const void *, const void *));
    void twalk(const void *root, void (*action)(const void *, VISIT, int));
    void tdestroy(void *root, void (*free_node)(void *nodep));
    void *lfind(const void *key, const void *base, size_t *nmemb, size_t size, int (*compar)(const void *, const void *));
    void *lsearch(const void *key, void *base, size_t *nmemb, size_t size, int (*compar)(const void *, const void *));
#ifdef __cplusplus
}
#endif

// end