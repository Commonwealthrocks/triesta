// elf.h
// last updated: 26/12/2026
#pragma once
#include "types.h"
#define EI_NIDENT 16
struct elf64_ehdr
{
    u8 e_ident_[EI_NIDENT];
    u16 e_type_;
    u16 e_machine_;
    u32 e_version_;
    u64 e_entry_;
    u64 e_phoff_;
    u64 e_shoff_;
    u32 e_flags_;
    u16 e_ehsize_;
    u16 e_phentsize_;
    u16 e_phnum_;
    u16 e_shentsize_;
    u16 e_shnum_;
    u16 e_shstrndx_;
} __attribute__((packed));
struct elf64_phdr
{
    u32 p_type_;
    u32 p_flags_;
    u64 p_offset_;
    u64 p_vaddr_;
    u64 p_paddr_;
    u64 p_filesz_;
    u64 p_memsz_;
    u64 p_align_;
} __attribute__((packed));
#define PT_LOAD 1
#define PT_DYNAMIC 2
#define PT_INTERP 3
#define PT_NOTE 4
#define PT_SHLIB 5
#define PT_PHDR 6
#define PT_TLS 7
#define PT_GNU_RELRO 0x6474e552U
#define DT_NULL 0
#define DT_NEEDED 1
#define DT_PLTRELSZ 2
#define DT_PLTGOT 3
#define DT_HASH 4
#define DT_STRTAB 5
#define DT_SYMTAB 6
#define DT_RELA 7
#define DT_RELASZ 8
#define DT_RELAENT 9
#define DT_STRSZ 10
#define DT_SYMENT 11
#define DT_INIT 12
#define DT_FINI 13
#define DT_SONAME 14
#define DT_RPATH 15
#define DT_SYMBOLIC 16
#define DT_REL 17
#define DT_RELSZ 18
#define DT_RELENT 19
#define DT_PLTREL 20
#define DT_DEBUG 21
#define DT_TEXTREL 22
#define DT_JMPREL 23
#define DT_BIND_NOW 24
#define DT_INIT_ARRAY 25
#define DT_FINI_ARRAY 26
#define DT_INIT_ARRAYSZ 27
#define DT_FINI_ARRAYSZ 28
#define DT_RUNPATH 29
#define DT_FLAGS 30
#define DT_GNU_HASH 0x6ffffef5
#define AT_NULL 0
#define AT_PHDR 3
#define AT_PHENT 4
#define AT_PHNUM 5
#define AT_PAGESZ 6
#define AT_BASE 7
#define AT_ENTRY 9
#define AT_UID 11
#define AT_EUID 12
#define AT_GID 13
#define AT_EGID 14
#define AT_SECURE 23
#define AT_TRIESTA_INITS 0x1001
#define AT_TRIESTA_FINIS 0x1002
#define AT_TRIESTA_DLOBJS 0x1003
#define R_X86_64_NONE 0
#define R_X86_64_64 1
#define R_X86_64_PC32 2
#define R_X86_64_GOT32 3
#define R_X86_64_PLT32 4
#define R_X86_64_COPY 5
#define R_X86_64_GLOB_DAT 6
#define R_X86_64_JUMP_SLOT 7
#define R_X86_64_RELATIVE 8
#define R_X86_64_GOTPCREL 9
#define R_X86_64_32 10
#define R_X86_64_32S 11
#define R_X86_64_DTPMOD64 16
#define R_X86_64_DTPOFF64 17
#define R_X86_64_TPOFF64 18
#define ELF64_R_SYM(i) ((i) >> 32)
#define ELF64_R_TYPE(i) ((i) & 0xffffffffL)
#define ELF64_ST_BIND(i) ((i) >> 4)
#define ELF64_ST_TYPE(i) ((i) & 0xf)
struct elf64_dyn
{
    i64 d_tag_;
    union
    {
        u64 val_;
        u64 ptr_;
    } d_un_;
} __attribute__((packed));
struct elf64_rela
{
    u64 r_offset_;
    u64 r_info_;
    i64 r_addend_;
} __attribute__((packed));
struct elf64_sym
{
    u32 st_name_;
    u8 st_info_;
    u8 st_other_;
    u16 st_shndx_;
    u64 st_value_;
    u64 st_size_;
} __attribute__((packed));
struct task;
struct vfs_node;
struct elf_spawn_cred
{
    bool set_cred_;
    u32 uid_;
    u32 gid_;
    bool new_pgroup_;
    bool set_root_;
    char root_dir_[256];
    bool set_cwd_;
    char cwd_[256];
};
struct task *elf__load_exec(const char *path, const char *args);
int elf__load_exec_from_node(struct vfs_node *exe_node, const char *label, int argc, char *const argv[], int envc, char *const envp[], u32 profile_mask, struct task **out_task);
int elf__load_exec_from_node_ex(struct vfs_node *exe_node, const char *label, int argc, char *const argv[], int envc, char *const envp[], u32 profile_mask, const struct elf_spawn_cred *cred, struct task **out_task);
int elf__execve_cur(const char *path, int argc, char *const argv[], int envc, char *const envp[], const char *flat_cmdline);
void elf__exec_cache_inval_path(const char *path);
void elf__exec_cache_inval_ino(u32 dev, u32 ino);
void elf__exec_cache_inval_dev(u32 dev);
int elf__exec_cache_shrink(int max_pages);
u64 elf__exec_cache_pages(void);
void elf__dyn_cache_inval_path(const char *path);
void elf__dyn_cache_inval_ino(u32 dev, u32 ino);
void elf__dyn_cache_inval_dev(u32 dev);
int elf__dyn_cache_shrink(int max_pages);
u64 elf__dyn_cache_pages(void);
void posix__hash_cache_inval_ino(u32 dev, u32 ino);
void posix__hash_cache_inval_dev(u32 dev);

// end