// hwfs_cpu.c
// last updated: 01/12/2026
#include "hwfs_internal.h"
#include "posix/errno.h"
#include "arch/cpu.h"
#include "arch/tsc.h"
static const char *const cpu_files__[] = {"vendor", "brand", "level", "cores", "features"};
static bool is_cpu_file(const char *sub)
{
    for (u32 i = 0; i < sizeof(cpu_files__) / sizeof(cpu_files__[0]); i++)
    {
        if (hw__strcasecmp(sub, cpu_files__[i]) == 0)
            return true;
    }
    return false;
}
static void append_feat(struct hw_buf *hb, bool has, const char *flag, bool *first)
{
    if (!has)
        return;
    if (!*first)
        hw__buf_app(hb, " ");
    hw__buf_app(hb, flag);
    *first = false;
}
int hwfs__cpu_read(const char *sub, struct hw_buf *out)
{
    const struct cpu_info *ci = cpu__fetch_info();
    if (!ci)
        return -err_noent;
    if (hw__strcasecmp(sub, "vendor") == 0)
    {
        hw__buf_app(out, ci->vendor_[0] ? ci->vendor_ : "unknown");
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(sub, "brand") == 0)
    {
        hw__buf_app(out, ci->brand_[0] ? ci->brand_ : "unknown");
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(sub, "level") == 0)
    {
        hw__buf_app(out, cpu__fetch_lvl_name(ci->x86_64_lvl_));
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(sub, "cores") == 0)
    {
        hw__buf_app(out, "logical=");
        hw__buf_u64(out, ci->logical_cores_ ? ci->logical_cores_ : 1U, 10, 0, false);
        hw__buf_app(out, " phys=");
        hw__buf_u64(out, ci->phys_cores_ ? ci->phys_cores_ : 1U, 10, 0, false);
        hw__buf_app(out, " tsc_khz=");
        hw__buf_u64(out, tsc__fetch_khz(), 10, 0, false);
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(sub, "features") == 0)
    {
        bool first = true;
        append_feat(out, ci->feat_.has_fpu_, "fpu", &first);
        append_feat(out, ci->feat_.has_tsc_, "tsc", &first);
        append_feat(out, ci->feat_.has_apic_, "apic", &first);
        append_feat(out, ci->feat_.has_sse_, "sse", &first);
        append_feat(out, ci->feat_.has_sse2_, "sse2", &first);
        append_feat(out, ci->feat_.has_sse3_, "sse3", &first);
        append_feat(out, ci->feat_.has_ssse3_, "ssse3", &first);
        append_feat(out, ci->feat_.has_sse4_1_, "sse4.1", &first);
        append_feat(out, ci->feat_.has_sse4_2_, "sse4.2", &first);
        append_feat(out, ci->feat_.has_avx_, "avx", &first);
        append_feat(out, ci->feat_.has_avx2_, "avx2", &first);
        append_feat(out, ci->feat_.has_fsgsbase_, "fsgsbase", &first);
        append_feat(out, ci->feat_.has_smep_, "smep", &first);
        append_feat(out, ci->feat_.has_smap_, "smap", &first);
        append_feat(out, ci->feat_.has_nx_, "nx", &first);
        append_feat(out, ci->feat_.has_rdrand_, "rdrand", &first);
        append_feat(out, ci->feat_.has_rdseed_, "rdseed", &first);
        hw__buf_app(out, "\n");
        return 0;
    }
    return -err_noent;
}
int hwfs__cpu_stat(const char *sub, struct stat *st)
{
    if (!sub || sub[0] == '\0')
    {
        st->is_dir_ = 1;
        st->mode_ = 0040555U;
        return 0;
    }
    if (!is_cpu_file(sub))
        return -err_noent;
    st->is_dir_ = 0;
    st->mode_ = 0100444U;
    return 0;
}
int hwfs__cpu_readdir(const char *sub, struct vfs_dirent *entries, int max_entries)
{
    if (sub && sub[0] != '\0')
        return is_cpu_file(sub) ? -err_notdir : -err_noent;
    int cnt = hw__add_dir_hdr(entries, max_entries);
    for (u32 i = 0; i < sizeof(cpu_files__) / sizeof(cpu_files__[0]); i++)
        hw__add_ent(entries, max_entries, &cnt, cpu_files__[i], false);
    return cnt;
}

// end