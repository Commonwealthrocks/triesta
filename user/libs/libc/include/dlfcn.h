// dlfcn.h
// last updated: 17/11/2026
#pragma once
#define RTLD_LAZY 1
#define RTLD_NOW 2
#define RTLD_GLOBAL 0x100
#define RTLD_LOCAL 0
#define RTLD_DEFAULT ((void *)0)
#define RTLD_NEXT ((void *)-1L)
#ifdef __cplusplus
extern "C"
{
#endif
    void *dlopen(const char *filename, int flags);
    void *dlsym(void *handle, const char *symbol);
    int dlclose(void *handle);
    char *dlerror(void);
#ifdef __cplusplus
}
#endif

// end