// elf_internal.h
// last updated: 27/12/2026
#pragma once
#include "exec/elf.h"
#include "exec/elf_dynamic.h"
#include "fs/vfs.h"
#include "posix/errno.h"
#include "mm/pmm.h"
#include "mm/vmm.h"
#include "core/task.h"
#include "core/lock.h"
#define ELF_SYM_NAME_MAX 2048
#define ELF_SCAN_LIMIT 524288
#define DF_TEXTREL 0x4ULL
#define MAX_CACHED_SHARED_LIBS 24
#define MAX_CACHED_LIB_PAGES 2048
#define MAX_CACHED_LIB_META (4ULL * 1024ULL * 1024ULL)
#define MAX_CACHED_LIB_RELA (1024ULL * 1024ULL)
#define ELF_LOAD_CHUNK_SIZE 65536ULL
#define ELF_USER_VADDR_MIN 0x400000000ULL
#define ELF_USER_VADDR_MAX 0x8000000000ULL
#define ELF_USER_STACK_TOP 0x8000000000ULL
#define ELF_USER_STACK_MAX (32ULL * 1024ULL * 1024ULL)
#define ELF_INIT_STACK_PAGES 8ULL
#define MAX_CACHED_EXECS 16
#define EXEC_PAGE_CHUNK_CAP 256
#define MAX_EXEC_CHUNKS 256
struct needed_req
{
    char name_[256];
    int req_idx_;
};
struct dyn_sym_cache
{
    struct elf64_sym *syms_;
    u64 sym_count_;
    u64 syment_;
    char *strtab_;
    u64 strsz_;
    u8 *gnu_hash_;
    u64 gnu_hash_size_;
    u8 *sysv_hash_;
    u64 sysv_hash_size_;
};
struct cached_lib_page
{
    u64 rel_vaddr_;
    u64 flags_;
    u64 ro_phys_;
    u8 *rw_template_;
};
struct shared_lib_cache_entry
{
    bool is_valid_;
    int pin_count_;
    u64 last_use_;
    char path_[300];
    u32 st_dev_;
    u64 ino_;
    u64 size_;
    u64 mtime_;
    u64 rel_end_vaddr_;
    u16 ehdr_phnum_;
    struct elf64_phdr dl_phdrs_[MAX_DL_OBJ_PHDRS];
    struct loaded_shared_lib lib_tmpl_;
    struct dyn_sym_cache sym_cache_;
    struct cached_lib_page *pages_;
    int num_pages_;
    u8 *rela_buf_;
    u64 rela_sz_;
    u8 *jmprel_buf_;
    u64 jmprel_sz_;
    char needed_names_[MAX_NEEDED_DEPS][256];
    int num_needed_;
};
struct cached_exec_page
{
    u64 meta_;
    u64 phys_;
};
struct exec_cache_entry
{
    bool is_valid_;
    bool is_stale_;
    bool is_static_pie_;
    int pin_count_;
    u64 last_use_;
    char path_[256];
    u32 st_dev_;
    u32 st_ino_;
    u32 size_;
    u32 mtime_;
    struct elf64_ehdr ehdr_;
    struct elf64_phdr *phdrs_;
    const struct elf64_phdr *tls_phdr_;
    struct cached_exec_page *chunks_[MAX_EXEC_CHUNKS];
    int num_chunks_;
    int num_pages_;
};
static inline bool is_elf_user_range_valid(u64 vaddr, u64 len)
{
    if (vaddr < ELF_USER_VADDR_MIN || vaddr >= ELF_USER_VADDR_MAX)
        return false;
    if (len > ELF_USER_VADDR_MAX - vaddr)
        return false;
    return true;
}
void elf__log(const char *msg, const char *arg, u64 val);
void elf__dbg(const char *msg, const char *arg, u64 val);
int elf__read_vmm_virt(u64 *pml4, u64 vaddr, void *out_dst, u64 len);
int elf__write_vmm_virt(u64 *pml4, u64 vaddr, const void *src, u64 len);
void elf__fetch_user_dyn_str(u64 *pml4, u64 strtab_vaddr, u64 strsz, u64 offset, char *out_buf, int buf_size);
const struct cached_lib_page *elf__grp_cached_page(const struct cached_lib_page *pages, int num_pages, u64 page_rel);
int elf__read_cached_pages(const struct cached_lib_page *pages, int num_pages, u64 rel_vaddr, void *out_dst, u64 len);
u64 elf__fetch_sym_count(u64 *pml4, const struct cached_lib_page *pages, int num_pages, u64 base, u64 dt_hash, u64 dt_gnu_hash);
void mfree_dynsym_cache(struct dyn_sym_cache *cache);
void elf__mk_dynsym_cache(u64 *pml4, const struct cached_lib_page *pages, int num_pages, u64 base_vaddr, u64 dt_symtab, u64 dt_syment, u64 dt_strtab, u64 dt_strsz, u64 dt_hash, u64 dt_gnu_hash, u64 sym_count, struct dyn_sym_cache *out_cache);
u64 elf__grp_sym_across_libs(u64 *pml4, const char *name, const struct loaded_shared_lib *libs, const struct dyn_sym_cache *const *lib_caches, int num_libs);
bool elf__grp_sym_info_across_libs(u64 *pml4, const char *name, const struct loaded_shared_lib *libs, const struct dyn_sym_cache *const *lib_caches, int num_libs, u64 *out_addr, u64 *out_val, int *out_lib_idx);
int elf__apply_rela_table(u64 *pml4, u64 obj_base, u64 obj_end, u64 exec_tls_sz, u64 cur_mod_id, u64 first_lib_mod_id, u64 rela_vaddr, u64 total_sz, u64 ent_sz, u64 symtab_vaddr, u64 syment, u64 strtab_vaddr, u64 strsz, const struct dyn_sym_cache *obj_cache, const u8 *cached_rela, u64 cached_rela_sz, const struct loaded_shared_lib *all_libs, const struct dyn_sym_cache *const *lib_caches, int num_libs, const char *ctx_tag);
int elf__reloc_shared_lib(u64 *pml4, const struct loaded_shared_lib *lib, u64 lib_mod_id, const struct dyn_sym_cache *obj_cache, const struct shared_lib_cache_entry *cached_entry, const struct loaded_shared_lib *all_libs, const struct dyn_sym_cache *const *lib_caches, int num_libs);
void elf__fetch_obj_init(u64 *pml4, u64 base, u64 dt_init, u64 dt_init_array, u64 dt_init_arraysz, struct elf_init_fini_info *out);
void elf__fetch_obj_fini(u64 *pml4, u64 base, u64 dt_fini, u64 dt_fini_array, u64 dt_fini_arraysz, struct elf_init_fini_info *out);
void elf__parse_dyn_entries(const struct elf64_dyn *dyns, int num_dyn, struct loaded_shared_lib *out_lib, u64 *out_needed_offsets, int *out_num_needed, bool *out_has_textrel);
void mfree_shared_cache_entry(struct shared_lib_cache_entry *entry);
struct shared_lib_cache_entry *mk_shared_cache_entry(struct vfs_node *node, const char *found_path, const struct stat *st, const struct elf64_ehdr *ehdr, const struct elf64_phdr *phdrs, const struct loaded_shared_lib *lib_tmpl, const u64 *needed_offsets, int num_needed);
int elf__map_cached_shared_lib(u64 *pml4, const struct shared_lib_cache_entry *entry, const char *lib_name, int slot_idx, u64 lib_base, struct loaded_shared_lib *out_lib, struct needed_req *needed_queue, int *queue_len, int queue_cap, struct elf_init_fini_info *out_initfini);
struct shared_lib_cache_entry *elf__grp_shared_cache(const char *path, const struct stat *st);
struct shared_lib_cache_entry *elf__add_shared_cache(struct shared_lib_cache_entry *cand, const struct stat *st);
void elf__unpin_shared_cache(const struct shared_lib_cache_entry *entry);
struct exec_cache_entry *elf__grp_pin_exec_cache(const char *path, const struct stat *st, const struct elf64_ehdr *ehdr);
void elf__unpin_exec_cache(struct exec_cache_entry *entry);
int elf__map_cached_exec(u64 *new_pml4, const struct exec_cache_entry *entry, u64 pie_bias);
void elf__add_exec_cache(const char *path, const struct stat *st, const struct elf64_ehdr *ehdr, const struct elf64_phdr *phdrs, u64 *src_pml4, u64 pie_bias, bool is_static_pie);
bool is_elf_unsafe_env(const char *kv);
bool is_elf_case_prefix(const char *s, const char *prefix);
bool is_elf_case_eq(const char *a, const char *b);
bool is_elf_root_safe_node(const char *path, bool is_want_dir, struct stat *out_st);
bool is_elf_ancestors_trusted(const char *safe_path);
bool is_elf_trusted_sys_bin(const char *safe_exec_path, struct stat *out_st);
bool can_elf_honor_setuid(const struct task *cred, const char *safe_exec_path, const struct stat *st);
void elf__check_setuid_stat(const char *path, const struct stat *st, bool has_stat, const struct task *cred, int *out_euid, int *out_suid, bool *out_secure);
void elf__apply_setuid_and_posix_stat(struct task *t, struct task *cred_src, const char *path, struct vfs_node *exe_node, const struct stat *st, bool has_stat);
void elf__refresh_posix_perm(struct task *t);

// end