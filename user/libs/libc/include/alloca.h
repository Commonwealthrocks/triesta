// alloca.h
// last updated: 17/11/2026
#pragma once
#define _ALLOCA_H 1
#include <stddef.h>
#ifdef __cplusplus
extern "C"
{
#endif
#if defined(__GNUC__) || defined(__TINYC__)
#undef alloca
#define alloca(size) __builtin_alloca(size)
#else
void *alloca(size_t size);
#endif
#ifdef __cplusplus
}
#endif

// end