// search.c
// last updated: 17/11/2026
#include <search.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
typedef struct tnode
{
    const void *key_;
    struct tnode *left_;
    struct tnode *right_;
} tnode;
void *tsearch(const void *key, void **rootp, int (*compar)(const void *, const void *))
{
    if (!rootp || !compar)
        return NULL;
    tnode **curr = (tnode **)rootp;
    while (*curr)
    {
        int r = compar(key, (*curr)->key_);
        if (r == 0)
            return *curr;
        curr = (r < 0) ? &(*curr)->left_ : &(*curr)->right_;
    }
    tnode *n = malloc(sizeof(tnode));
    if (!n)
        return NULL;
    n->key_ = key;
    n->left_ = NULL;
    n->right_ = NULL;
    *curr = n;
    return n;
}
void *tfind(const void *key, void *const *rootp, int (*compar)(const void *, const void *))
{
    if (!rootp || !compar)
        return NULL;
    const tnode *curr = (const tnode *)(*rootp);
    while (curr)
    {
        int r = compar(key, curr->key_);
        if (r == 0)
            return (void *)curr;
        curr = (r < 0) ? curr->left_ : curr->right_;
    }
    return NULL;
}
void *tdelete(const void *key, void **rootp, int (*compar)(const void *, const void *))
{
    if (!rootp || !*rootp || !compar)
        return NULL;
    tnode *parent = NULL;
    tnode **link = (tnode **)rootp;
    tnode *curr = *link;
    while (curr)
    {
        int r = compar(key, curr->key_);
        if (r == 0)
            break;
        parent = curr;
        link = (r < 0) ? &curr->left_ : &curr->right_;
        curr = *link;
    }
    if (!curr)
        return NULL;
    if (!curr->left_)
        *link = curr->right_;
    else if (!curr->right_)
        *link = curr->left_;
    else
    {
        // replace with in-order successor from right subtree
        tnode *succ_parent = curr;
        tnode *succ = curr->right_;
        while (succ->left_)
        {
            succ_parent = succ;
            succ = succ->left_;
        }
        if (succ_parent != curr)
        {
            succ_parent->left_ = succ->right_;
            succ->right_ = curr->right_;
        }
        succ->left_ = curr->left_;
        *link = succ;
    }
    free(curr);
    return parent ? (void *)parent : (void *)rootp;
}
static void twalk_recurse(const tnode *node, void (*action)(const void *, VISIT, int), int depth)
{
    if (!node->left_ && !node->right_)
    {
        action(node, leaf, depth);
        return;
    }
    action(node, preorder, depth);
    if (node->left_)
        twalk_recurse(node->left_, action, depth + 1);
    action(node, postorder, depth);
    if (node->right_)
        twalk_recurse(node->right_, action, depth + 1);
    action(node, endorder, depth);
}
void twalk(const void *root, void (*action)(const void *, VISIT, int))
{
    if (!root || !action)
        return;
    twalk_recurse((const tnode *)root, action, 0);
}
void tdestroy(void *root, void (*free_node)(void *nodep))
{
    if (!root)
        return;
    tnode *n = (tnode *)root;
    tdestroy(n->left_, free_node);
    tdestroy(n->right_, free_node);
    if (free_node)
        free_node((void *)n->key_);
    free(n);
}
void *lfind(const void *key, const void *base, size_t *nmemb, size_t size, int (*compar)(const void *, const void *))
{
    if (!key || !base || !nmemb || !compar || size == 0)
        return NULL;
    const u8 *p = (const u8 *)base;
    usize n = *nmemb;
    for (usize i = 0; i < n; i++)
    {
        if (compar(key, p + i * size) == 0)
            return (void *)(p + i * size);
    }
    return NULL;
}
void *lsearch(const void *key, void *base, size_t *nmemb, size_t size, int (*compar)(const void *, const void *))
{
    void *found = lfind(key, base, nmemb, size, compar);
    if (found)
        return found;
    u8 *dst = (u8 *)base + (*nmemb) * size;
    memcpy(dst, key, size);
    (*nmemb)++;
    return dst;
}

// end