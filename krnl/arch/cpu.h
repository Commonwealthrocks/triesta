// cpu.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
#define CPU_LEVEL_X86_64_V1 1
#define CPU_LEVEL_X86_64_V2 2
#define CPU_LEVEL_X86_64_V3 3
#define CPU_LEVEL_X86_64_V4 4
struct cpu_features
{
    bool has_fpu_;
    bool has_vme_;
    bool has_de_;
    bool has_pse_;
    bool has_tsc_;
    bool has_msr_;
    bool has_pae_;
    bool has_apic_;
    bool has_mtrr_;
    bool has_pge_;
    bool has_cmov_;
    bool has_pat_;
    bool has_pse36_;
    bool has_clfsh_;
    bool has_mmx_;
    bool has_fxsr_;
    bool has_sse_;
    bool has_sse2_;
    bool has_htt_;
    bool has_sse3_;
    bool has_pclmulqdq_;
    bool has_ssse3_;
    bool has_fma_;
    bool has_cx16_;
    bool has_sse4_1_;
    bool has_sse4_2_;
    bool has_x2apic_;
    bool has_movbe_;
    bool has_popcnt_;
    bool has_aes_;
    bool has_xsave_;
    bool has_osxsave_;
    bool has_avx_;
    bool has_f16c_;
    bool has_rdrand_;
    bool has_fsgsbase_;
    bool has_bmi1_;
    bool has_hle_;
    bool has_avx2_;
    bool has_smep_;
    bool has_bmi2_;
    bool has_erms_;
    bool has_invpcid_;
    bool has_rtm_;
    bool has_rdseed_;
    bool has_smap_;
    bool has_avx512f_;
    bool has_avx512dq_;
    bool has_avx512bw_;
    bool has_avx512vl_;
    bool has_syscall_;
    bool has_nx_;
    bool has_page1gb_;
    bool has_rdtscp_;
    bool has_lm_;
    bool has_lahf_lm_;
    bool has_abm_;
};
struct cpu_info
{
    char vendor_[13];
    char brand_[49];
    u32 max_basic_leaf_;
    u32 max_ext_leaf_;
    u32 family_;
    u32 model_;
    u32 stepping_;
    u32 type_;
    u32 logical_cores_;
    u32 phys_cores_;
    u32 phys_addr_bits_;
    u32 virt_addr_bits_;
    int x86_64_lvl_;
    struct cpu_features feat_;
};
const struct cpu_info *cpu__fetch_info(void);
void cpu__init_features(void);
bool has_cpu_smep(void);
bool has_cpu_smap(void);
bool has_cpu_sse(void);
bool has_cpu_sse2(void);
bool has_cpu_avx(void);
bool has_cpu_avx2(void);
bool has_cpu_fsgsbase(void);
bool has_cpu_rdrand(void);
bool has_cpu_rdseed(void);
int cpu__fetch_lvl(void);
const char *cpu__fetch_lvl_name(int lvl);
void fpu__init_hw(void);
void fpu__init_task(void *fpu_state);
void fpu__save(void *fpu_state);
void fpu__restore(const void *fpu_state);

// end