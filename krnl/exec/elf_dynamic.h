// elf_dynamic.h
// last updated: 26/12/2026
#pragma once
#include "exec/elf.h"
#include "mm/vmm.h"
#define MAX_LOADED_SHARED_LIBS 128
#define MAX_INIT_FINI_FNS 4096
#define MAX_DL_OBJS 132
#define MAX_DL_OBJ_PHDRS 16
#define MAX_NEEDED_DEPS 128
struct elf_dl_obj_info
{
    char name_[64];
    u64 base_vaddr_;
    u16 phnum_;
    struct elf64_phdr phdrs_[MAX_DL_OBJ_PHDRS];
};
struct elf_init_fini_info
{
    u64 init_fns_[MAX_INIT_FINI_FNS];
    int num_inits_;
    u64 fini_fns_[MAX_INIT_FINI_FNS];
    int num_finis_;
    struct elf_dl_obj_info dl_objs_[MAX_DL_OBJS];
    int num_dl_objs_;
    bool has_note_profile_;
    u32 note_profile_;
    u8 rand_bytes_[16];
};
struct loaded_shared_lib
{
    char name_[256];
    char soname_[256];
    char dir_[256];
    char rpath_[512];
    char runpath_[512];
    u32 st_dev_;
    u32 st_ino_;
    u64 base_vaddr_;
    u64 end_vaddr_;
    u64 dt_symtab_;
    u64 dt_strtab_;
    u64 dt_strsz_;
    u64 dt_syment_;
    u64 dt_hash_;
    u64 dt_gnu_hash_;
    u64 sym_count_;
    u64 dt_rela_;
    u64 dt_relasz_;
    u64 dt_relaent_;
    u64 dt_jmprel_;
    u64 dt_pltrelsz_;
    u64 dt_init_;
    u64 dt_fini_;
    u64 dt_init_array_;
    u64 dt_init_arraysz_;
    u64 dt_fini_array_;
    u64 dt_fini_arraysz_;
    u64 dt_rpath_;
    u64 dt_runpath_;
    u64 dt_soname_;
    u64 relro_vaddr_;
    u64 relro_memsz_;
    u64 tls_block_sz_;
    bool has_rpath_;
    bool has_runpath_;
    bool has_soname_;
};
struct vfs_node;
bool is_elf_dynamic(const struct elf64_phdr *phdrs, int phnum);
int elf__load_dyn_deps(u64 *pml4, struct vfs_node *exec_node, const char *exec_path, u64 exec_base, int envc, char *const envp[], bool is_secure, const struct elf64_ehdr *ehdr, const struct elf64_phdr *phdrs, struct elf_init_fini_info *out_initfini);

// end