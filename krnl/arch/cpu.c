// cpu.c
// last updated: 17/11/2026
#include "arch/cpu.h"
#include "core/serial.h"
#include "dlib/string.h"
static struct cpu_info cpu_info__;
static bool is_cpu_init__ = false;
static inline void fetch_cpuid_subleaf(u32 leaf, u32 subleaf, u32 *out_eax, u32 *out_ebx, u32 *out_ecx, u32 *out_edx)
{
    __asm__ __volatile__("cpuid" : "=a"(*out_eax), "=b"(*out_ebx), "=c"(*out_ecx), "=d"(*out_edx) : "a"(leaf), "c"(subleaf));
}
const struct cpu_info *cpu__fetch_info(void)
{
    return &cpu_info__;
}
bool has_cpu_smep(void)
{
    return cpu_info__.feat_.has_smep_;
}
bool has_cpu_smap(void)
{
    return cpu_info__.feat_.has_smap_;
}
bool has_cpu_sse(void)
{
    return cpu_info__.feat_.has_sse_;
}
bool has_cpu_sse2(void)
{
    return cpu_info__.feat_.has_sse2_;
}
bool has_cpu_avx(void)
{
    return cpu_info__.feat_.has_avx_;
}
bool has_cpu_avx2(void)
{
    return cpu_info__.feat_.has_avx2_;
}
bool has_cpu_fsgsbase(void)
{
    return cpu_info__.feat_.has_fsgsbase_;
}
bool has_cpu_rdrand(void)
{
    return cpu_info__.feat_.has_rdrand_;
}
bool has_cpu_rdseed(void)
{
    return cpu_info__.feat_.has_rdseed_;
}
int cpu__fetch_lvl(void)
{
    return cpu_info__.x86_64_lvl_;
}
const char *cpu__fetch_lvl_name(int lvl)
{
    switch (lvl)
    {
    case CPU_LEVEL_X86_64_V1:
        return "x86-64-v1 (Baseline AMD64)";
    case CPU_LEVEL_X86_64_V2:
        return "x86-64-v2 (SSE4.2 / Nehalem+)";
    case CPU_LEVEL_X86_64_V3:
        return "x86-64-v3 (AVX2 / Haswell / Zen+)";
    case CPU_LEVEL_X86_64_V4:
        return "x86-64-v4 (AVX-512 / Skylake-X+)";
    default:
        return "unknown";
    }
}
void fpu__init_hw(void)
{
    u64 cr0;
    __asm__ __volatile__("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= (1ULL << 1);
    cr0 &= ~(1ULL << 2);
    cr0 |= (1ULL << 5);
    cr0 |= (1ULL << 16);
    __asm__ __volatile__("mov %0, %%cr0" : : "r"(cr0));
    u64 cr4;
    __asm__ __volatile__("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= (1ULL << 9);
    cr4 |= (1ULL << 10);
    if (cpu_info__.feat_.has_smep_)
        cr4 |= (1ULL << 20);
    if (cpu_info__.feat_.has_smap_)
        cr4 |= (1ULL << 21);
    if (cpu_info__.feat_.has_fsgsbase_)
        cr4 |= (1ULL << 16);
    if (cpu_info__.feat_.has_xsave_)
        cr4 |= (1ULL << 18);
    __asm__ __volatile__("mov %0, %%cr4" : : "r"(cr4));
    if (cpu_info__.feat_.has_xsave_)
    {
        u32 xcr0_lo = 1 | 2;
        u32 xcr0_hi = 0;
        if (cpu_info__.feat_.has_avx_)
            xcr0_lo |= 4;
        __asm__ __volatile__("xsetbv" : : "c"(0), "a"(xcr0_lo), "d"(xcr0_hi));
    }
    __asm__ __volatile__("fninit");
}
void fpu__init_task(void *fpu_state)
{
    if (!fpu_state)
        return;
    memset(fpu_state, 0, 1024);
    if (cpu_info__.feat_.has_xsave_)
    {
        u32 mask_lo = cpu_info__.feat_.has_avx_ ? 7U : 3U;
        __asm__ __volatile__(
            "fninit\n\t"
            "xsave64 (%0)\n\t"
            :
            : "r"(fpu_state), "a"(mask_lo), "d"(0U)
            : "memory");
    }
    else
    {
        __asm__ __volatile__(
            "fninit\n\t"
            "fxsave64 (%0)\n\t"
            :
            : "r"(fpu_state)
            : "memory");
    }
    u32 *mxcsr = (u32 *)((char *)fpu_state + 24);
    *mxcsr = 0x1F80;
}
void fpu__save(void *fpu_state)
{
    if (!fpu_state)
        return;
    if (cpu_info__.feat_.has_xsave_)
    {
        u32 mask_lo = cpu_info__.feat_.has_avx_ ? 7U : 3U;
        __asm__ __volatile__("xsave64 (%0)" : : "r"(fpu_state), "a"(mask_lo), "d"(0U) : "memory");
    }
    else
    {
        __asm__ __volatile__("fxsave64 (%0)" : : "r"(fpu_state) : "memory");
    }
}
void fpu__restore(const void *fpu_state)
{
    if (!fpu_state)
        return;
    if (cpu_info__.feat_.has_xsave_)
    {
        u32 mask_lo = cpu_info__.feat_.has_avx_ ? 7U : 3U;
        __asm__ __volatile__("xrstor64 (%0)" : : "r"(fpu_state), "a"(mask_lo), "d"(0U) : "memory");
    }
    else
    {
        __asm__ __volatile__("fxrstor64 (%0)" : : "r"(fpu_state) : "memory");
    }
}
void cpu__init_features(void)
{
    if (is_cpu_init__)
        return;
    memset(&cpu_info__, 0, sizeof(struct cpu_info));
    u32 eax = 0, ebx = 0, ecx = 0, edx = 0;
    fetch_cpuid_subleaf(0, 0, &eax, &ebx, &ecx, &edx);
    cpu_info__.max_basic_leaf_ = eax;
    memcpy(cpu_info__.vendor_, &ebx, 4);
    memcpy(cpu_info__.vendor_ + 4, &edx, 4);
    memcpy(cpu_info__.vendor_ + 8, &ecx, 4);
    cpu_info__.vendor_[12] = '\0';
    if (cpu_info__.max_basic_leaf_ >= 1)
    {
        fetch_cpuid_subleaf(1, 0, &eax, &ebx, &ecx, &edx);
        u32 stepping = eax & 0xF;
        u32 model = (eax >> 4) & 0xF;
        u32 family = (eax >> 8) & 0xF;
        u32 proc_type = (eax >> 12) & 0x3;
        u32 ext_model = (eax >> 16) & 0xF;
        u32 ext_family = (eax >> 20) & 0xFF;
        if (family == 6 || family == 15)
            model = (ext_model << 4) | model;
        if (family == 15)
            family += ext_family;
        cpu_info__.stepping_ = stepping;
        cpu_info__.model_ = model;
        cpu_info__.family_ = family;
        cpu_info__.type_ = proc_type;
        cpu_info__.logical_cores_ = (ebx >> 16) & 0xFF;
        if (cpu_info__.logical_cores_ == 0)
            cpu_info__.logical_cores_ = 1;
        struct cpu_features *f = &cpu_info__.feat_;
        f->has_fpu_ = (edx & (1U << 0)) != 0;
        f->has_vme_ = (edx & (1U << 1)) != 0;
        f->has_de_ = (edx & (1U << 2)) != 0;
        f->has_pse_ = (edx & (1U << 3)) != 0;
        f->has_tsc_ = (edx & (1U << 4)) != 0;
        f->has_msr_ = (edx & (1U << 5)) != 0;
        f->has_pae_ = (edx & (1U << 6)) != 0;
        f->has_apic_ = (edx & (1U << 9)) != 0;
        f->has_mtrr_ = (edx & (1U << 12)) != 0;
        f->has_pge_ = (edx & (1U << 13)) != 0;
        f->has_cmov_ = (edx & (1U << 15)) != 0;
        f->has_pat_ = (edx & (1U << 16)) != 0;
        f->has_pse36_ = (edx & (1U << 17)) != 0;
        f->has_clfsh_ = (edx & (1U << 19)) != 0;
        f->has_mmx_ = (edx & (1U << 23)) != 0;
        f->has_fxsr_ = (edx & (1U << 24)) != 0;
        f->has_sse_ = (edx & (1U << 25)) != 0;
        f->has_sse2_ = (edx & (1U << 26)) != 0;
        f->has_htt_ = (edx & (1U << 28)) != 0;
        f->has_sse3_ = (ecx & (1U << 0)) != 0;
        f->has_pclmulqdq_ = (ecx & (1U << 1)) != 0;
        f->has_ssse3_ = (ecx & (1U << 9)) != 0;
        f->has_fma_ = (ecx & (1U << 12)) != 0;
        f->has_cx16_ = (ecx & (1U << 13)) != 0;
        f->has_sse4_1_ = (ecx & (1U << 19)) != 0;
        f->has_sse4_2_ = (ecx & (1U << 20)) != 0;
        f->has_x2apic_ = (ecx & (1U << 21)) != 0;
        f->has_movbe_ = (ecx & (1U << 22)) != 0;
        f->has_popcnt_ = (ecx & (1U << 23)) != 0;
        f->has_aes_ = (ecx & (1U << 25)) != 0;
        f->has_xsave_ = (ecx & (1U << 26)) != 0;
        f->has_osxsave_ = (ecx & (1U << 27)) != 0;
        f->has_avx_ = (ecx & (1U << 28)) != 0;
        f->has_f16c_ = (ecx & (1U << 29)) != 0;
        f->has_rdrand_ = (ecx & (1U << 30)) != 0;
    }
    if (cpu_info__.max_basic_leaf_ >= 7)
    {
        fetch_cpuid_subleaf(7, 0, &eax, &ebx, &ecx, &edx);
        struct cpu_features *f = &cpu_info__.feat_;
        f->has_fsgsbase_ = (ebx & (1U << 0)) != 0;
        f->has_bmi1_ = (ebx & (1U << 3)) != 0;
        f->has_hle_ = (ebx & (1U << 4)) != 0;
        f->has_avx2_ = (ebx & (1U << 5)) != 0;
        f->has_smep_ = (ebx & (1U << 7)) != 0;
        f->has_bmi2_ = (ebx & (1U << 8)) != 0;
        f->has_erms_ = (ebx & (1U << 9)) != 0;
        f->has_invpcid_ = (ebx & (1U << 10)) != 0;
        f->has_rtm_ = (ebx & (1U << 11)) != 0;
        f->has_avx512f_ = (ebx & (1U << 16)) != 0;
        f->has_avx512dq_ = (ebx & (1U << 17)) != 0;
        f->has_rdseed_ = (ebx & (1U << 18)) != 0;
        f->has_smap_ = (ebx & (1U << 20)) != 0;
        f->has_avx512bw_ = (ebx & (1U << 30)) != 0;
        f->has_avx512vl_ = (ebx & (1U << 31)) != 0;
    }
    fetch_cpuid_subleaf(0x80000000, 0, &eax, &ebx, &ecx, &edx);
    cpu_info__.max_ext_leaf_ = eax;
    if (cpu_info__.max_ext_leaf_ >= 0x80000001)
    {
        fetch_cpuid_subleaf(0x80000001, 0, &eax, &ebx, &ecx, &edx);
        struct cpu_features *f = &cpu_info__.feat_;
        f->has_syscall_ = (edx & (1U << 11)) != 0;
        f->has_nx_ = (edx & (1U << 20)) != 0;
        f->has_page1gb_ = (edx & (1U << 26)) != 0;
        f->has_rdtscp_ = (edx & (1U << 27)) != 0;
        f->has_lm_ = (edx & (1U << 29)) != 0;
        f->has_lahf_lm_ = (ecx & (1U << 0)) != 0;
        f->has_abm_ = (ecx & (1U << 5)) != 0;
    }
    if (cpu_info__.max_ext_leaf_ >= 0x80000004)
    {
        char brand_raw[49];
        u32 *brand_p = (u32 *)brand_raw;
        fetch_cpuid_subleaf(0x80000002, 0, &brand_p[0], &brand_p[1], &brand_p[2], &brand_p[3]);
        fetch_cpuid_subleaf(0x80000003, 0, &brand_p[4], &brand_p[5], &brand_p[6], &brand_p[7]);
        fetch_cpuid_subleaf(0x80000004, 0, &brand_p[8], &brand_p[9], &brand_p[10], &brand_p[11]);
        brand_raw[48] = '\0';
        const char *p = brand_raw;
        while (*p == ' ')
            p++;
        strncpy(cpu_info__.brand_, p, 48);
        cpu_info__.brand_[48] = '\0';
    }
    else
    {
        strncpy(cpu_info__.brand_, "generic x86-64 compatible processor", 48);
        cpu_info__.brand_[48] = '\0';
    }
    if (cpu_info__.max_ext_leaf_ >= 0x80000008)
    {
        fetch_cpuid_subleaf(0x80000008, 0, &eax, &ebx, &ecx, &edx);
        cpu_info__.phys_addr_bits_ = eax & 0xFF;
        cpu_info__.virt_addr_bits_ = (eax >> 8) & 0xFF;
        cpu_info__.phys_cores_ = (ecx & 0xFF) + 1;
    }
    else
    {
        cpu_info__.phys_addr_bits_ = 36;
        cpu_info__.virt_addr_bits_ = 48;
        cpu_info__.phys_cores_ = cpu_info__.logical_cores_;
    }
    struct cpu_features *f = &cpu_info__.feat_;
    int lvl = CPU_LEVEL_X86_64_V1;
    if (f->has_cx16_ && f->has_lahf_lm_ && f->has_popcnt_ && f->has_sse3_ &&
        f->has_ssse3_ && f->has_sse4_1_ && f->has_sse4_2_)
    {
        lvl = CPU_LEVEL_X86_64_V2;
        if (f->has_avx_ && f->has_avx2_ && f->has_bmi1_ && f->has_bmi2_ &&
            f->has_f16c_ && f->has_fma_ && f->has_abm_ && f->has_movbe_ && f->has_xsave_)
        {
            lvl = CPU_LEVEL_X86_64_V3;
            if (f->has_avx512f_ && f->has_avx512bw_ && f->has_avx512dq_ && f->has_avx512vl_)
                lvl = CPU_LEVEL_X86_64_V4;
        }
    }
    cpu_info__.x86_64_lvl_ = lvl;
    fpu__init_hw();
    is_cpu_init__ = true;
    serial__puts("kernel: CPU: ");
    serial__puts(cpu_info__.brand_);
    serial__puts("\nkernel: CPU level: ");
    serial__puts(cpu__fetch_lvl_name(cpu_info__.x86_64_lvl_));
    serial__puts("\nkernel: features: ");
    if (f->has_fpu_)
        serial__puts("FPU ");
    if (f->has_tsc_)
        serial__puts("TSC ");
    if (f->has_apic_)
        serial__puts("APIC ");
    if (f->has_sse_)
        serial__puts("SSE ");
    if (f->has_sse2_)
        serial__puts("SSE2 ");
    if (f->has_sse3_)
        serial__puts("SSE3 ");
    if (f->has_ssse3_)
        serial__puts("SSSE3 ");
    if (f->has_sse4_1_)
        serial__puts("SSE4.1 ");
    if (f->has_sse4_2_)
        serial__puts("SSE4.2 ");
    if (f->has_avx_)
        serial__puts("AVX ");
    if (f->has_avx2_)
        serial__puts("AVX2 ");
    if (f->has_fsgsbase_)
        serial__puts("FSGSBASE ");
    if (f->has_smep_)
        serial__puts("SMEP ");
    if (f->has_smap_)
        serial__puts("SMAP ");
    if (f->has_rdrand_)
        serial__puts("RDRAND ");
    if (f->has_rdseed_)
        serial__puts("RDSEED ");
    serial__puts("\n");
}

// end