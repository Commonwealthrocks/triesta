// dlfcn.c
// last updated: 17/11/2026
#include <dlfcn.h>
#include <link.h>
#include <stddef.h>
#include <triesta_types.h>
struct triesta_dl_obj_aux
{
    u64 addr_;
    u64 name_ptr_;
    u64 phdr_;
    u64 phnum_;
};
static const struct triesta_dl_obj_aux *dl_objs__ = NULL;
static char last_dlerror__[128] = {0};
static bool has_dlerror__ = false;
void __libc_set_dl_objs(const void *objs)
{
    dl_objs__ = (const struct triesta_dl_obj_aux *)objs;
}
int dl_iterate_phdr(int (*callback)(struct dl_phdr_info *info, size_t size, void *data), void *data)
{
    if (!callback || !dl_objs__)
        return 0;
    for (int i = 0; dl_objs__[i].phdr_ != 0; i++)
    {
        struct dl_phdr_info info;
        info.dlpi_addr = (Elf64_Addr)dl_objs__[i].addr_;
        info.dlpi_name = dl_objs__[i].name_ptr_ ? (const char *)(uintptr_t)dl_objs__[i].name_ptr_ : "";
        info.dlpi_phdr = (const Elf64_Phdr *)(uintptr_t)dl_objs__[i].phdr_;
        info.dlpi_phnum = (Elf64_Half)dl_objs__[i].phnum_;
        info.dlpi_adds = 0;
        info.dlpi_subs = 0;
        info.dlpi_tls_modid = 0;
        info.dlpi_tls_data = NULL;
        int ret = callback(&info, sizeof(info), data);
        if (ret != 0)
            return ret;
    }
    return 0;
}
static void dl__set_error(const char *msg)
{
    usize i = 0;
    while (msg[i] && i + 1 < sizeof(last_dlerror__))
    {
        last_dlerror__[i] = msg[i];
        i++;
    }
    last_dlerror__[i] = '\0';
}
void *dlopen(const char *filename, int flags)
{
    (void)flags;
    if (!filename)
    {
        has_dlerror__ = false;
        return RTLD_DEFAULT;
    }
    has_dlerror__ = true;
    dl__set_error("dlopen: runtime shared object loading not yet supported");
    return NULL;
}
void *dlsym(void *handle, const char *symbol)
{
    (void)handle;
    (void)symbol;
    has_dlerror__ = true;
    dl__set_error("dlsym: dynamic symbol lookup unavailable");
    return NULL;
}
int dlclose(void *handle)
{
    (void)handle;
    has_dlerror__ = false;
    return 0;
}
char *dlerror(void)
{
    if (!has_dlerror__)
        return NULL;
    has_dlerror__ = false;
    return last_dlerror__;
}

// end