// procfs_sys.c
// last updated: 27/12/2026
#include "procfs_internal.h"
#include "arch/cpu.h"
#include "dlib/string.h"
#include "drivers/blkdev.h"
#include "drivers/bcache.h"
#include "drivers/terminal.h"
#include "exec/elf.h"
#include "mm/heap.h"
#include "mm/page_cache.h"
#include "mm/pmm.h"
#include "mm/slab.h"
#include "version.h"
static void proc__append(char *dst, int *pos, int cap, const char *s)
{
    while (*s && *pos < cap - 1)
        dst[(*pos)++] = *s++;
    dst[*pos] = '\0';
}
char *proc__gen_meminfo(u32 *out_len)
{
    char *buf = (char *)malloc_kern(2048);
    if (!buf)
        return 0;
    u64 total_bytes = pmm__fetch_total_mem();
    u64 total_pages = pmm__fetch_total_pages();
    u64 used_pages = pmm__fetch_used_pages();
    u64 free_pages = total_pages > used_pages ? (total_pages - used_pages) : 0;
    u64 pc_pages = (u64)page_cache__count();
    u64 bc_pages = (u64)bcache__block_count();
    u64 elf_pages = elf__exec_cache_pages() + elf__dyn_cache_pages();
    u64 slab_empty = slab__empty_pages();
    u64 reclaimable = pc_pages + bc_pages + elf_pages + slab_empty;
    u64 low_wm = pmm__fetch_low_watermark();
    u64 reclaimed = pmm__fetch_reclaimed_pages();
    u64 oom_kills = task__oom_kill_count();
    u32 total_mb = (u32)(total_bytes / 1024 / 1024);
    u32 free_mb = (u32)(free_pages * 4096 / 1024 / 1024);
    u32 used_mb = total_mb > free_mb ? (total_mb - free_mb) : 0;
    buf[0] = '\0';
    strcat(buf, "TriestaOS physical memory information\n");
    strcat(buf, "--\n");
    char num[32];
    proc__itoa(total_mb, num, 10);
    strcat(buf, "Total RAM:   ");
    strcat(buf, num);
    strcat(buf, "MB(s) (");
    proc__itoa((u32)total_pages, num, 10);
    strcat(buf, num);
    strcat(buf, " pages)\n");
    proc__itoa(used_mb, num, 10);
    strcat(buf, "Used RAM:    ");
    strcat(buf, num);
    strcat(buf, "MB(s) (");
    proc__itoa((u32)used_pages, num, 10);
    strcat(buf, num);
    strcat(buf, " pages)\n");
    proc__itoa(free_mb, num, 10);
    strcat(buf, "Free RAM:    ");
    strcat(buf, num);
    strcat(buf, " MB(s) (");
    proc__itoa((u32)free_pages, num, 10);
    strcat(buf, num);
    strcat(buf, " pages)\n");
    proc__itoa(pc_pages * 4ULL, num, 10);
    strcat(buf, "PageCache:   ");
    strcat(buf, num);
    strcat(buf, " KB (");
    proc__itoa(pc_pages, num, 10);
    strcat(buf, num);
    strcat(buf, " pages)\n");
    proc__itoa(bc_pages * 4ULL, num, 10);
    strcat(buf, "BlockCache:  ");
    strcat(buf, num);
    strcat(buf, " KB (");
    proc__itoa(bc_pages, num, 10);
    strcat(buf, num);
    strcat(buf, " pages)\n");
    proc__itoa(elf_pages * 4ULL, num, 10);
    strcat(buf, "ElfCache:    ");
    strcat(buf, num);
    strcat(buf, " KB (");
    proc__itoa(elf_pages, num, 10);
    strcat(buf, num);
    strcat(buf, " pages)\n");
    proc__itoa(slab_empty * 4ULL, num, 10);
    strcat(buf, "SlabEmpty:   ");
    strcat(buf, num);
    strcat(buf, " KB (");
    proc__itoa(slab_empty, num, 10);
    strcat(buf, num);
    strcat(buf, " pages)\n");
    proc__itoa(reclaimable * 4ULL, num, 10);
    strcat(buf, "Reclaimable: ");
    strcat(buf, num);
    strcat(buf, " KB (");
    proc__itoa(reclaimable, num, 10);
    strcat(buf, num);
    strcat(buf, " pages)\n");
    proc__itoa(low_wm * 4ULL, num, 10);
    strcat(buf, "LowWater:    ");
    strcat(buf, num);
    strcat(buf, " KB (");
    proc__itoa(low_wm, num, 10);
    strcat(buf, num);
    strcat(buf, " pages)\n");
    proc__itoa(reclaimed, num, 10);
    strcat(buf, "Reclaimed:   ");
    strcat(buf, num);
    strcat(buf, " pages\n");
    proc__itoa(oom_kills, num, 10);
    strcat(buf, "OOMKills:    ");
    strcat(buf, num);
    strcat(buf, "\n");
    strcat(buf, "Page size:   4096 byte(s)\n");
    strcat(buf, "Architecture: x86-64 long mode with 4-lvl paging (PML4)\n");
    *out_len = (u32)strlen(buf);
    return buf;
}
char *proc__gen_cpuinfo(u32 *out_len)
{
    char *buf = (char *)malloc_kern(2048);
    if (!buf)
        return 0;
    const struct cpu_info *ci = cpu__fetch_info();
    const struct cpu_features *f = &ci->feat_;
    buf[0] = '\0';
    strcat(buf, "cpuinfo:\n");
    strcat(buf, "  Model name:     ");
    strcat(buf, ci->brand_);
    strcat(buf, "\n");
    strcat(buf, "  Vendor ID:      ");
    strcat(buf, ci->vendor_);
    strcat(buf, "\n");
    char num[32];
    proc__itoa(ci->family_, num, 10);
    strcat(buf, "  CPU family:     ");
    strcat(buf, num);
    strcat(buf, "\n");
    proc__itoa(ci->model_, num, 10);
    strcat(buf, "  Model:          ");
    strcat(buf, num);
    strcat(buf, "\n");
    proc__itoa(ci->stepping_, num, 10);
    strcat(buf, "  Stepping:       ");
    strcat(buf, num);
    strcat(buf, "\n");
    strcat(buf, "  Architecture:   x86-64 (AMD64 / Intel 64)\n");
    strcat(buf, "  Microarch tier: ");
    strcat(buf, cpu__fetch_lvl_name(ci->x86_64_lvl_));
    strcat(buf, "\n");
    extern int smp__fetch_total_cpus(void);
    extern int smp__fetch_online_cpus(void);
    int total_cpus = smp__fetch_total_cpus();
    int online_cpus = smp__fetch_online_cpus();
    proc__itoa((u64)(total_cpus > 0 ? total_cpus : (int)ci->logical_cores_), num, 10);
    strcat(buf, "  Logical cores:  ");
    strcat(buf, num);
    strcat(buf, "\n");
    proc__itoa((u64)(online_cpus > 0 ? online_cpus : 1), num, 10);
    strcat(buf, "  Online cores:   ");
    strcat(buf, num);
    strcat(buf, "\n");
    proc__itoa(ci->phys_cores_, num, 10);
    strcat(buf, "  Physical cores: ");
    strcat(buf, num);
    strcat(buf, "\n");
    proc__itoa(ci->phys_addr_bits_, num, 10);
    strcat(buf, "  Address sizes:  ");
    strcat(buf, num);
    strcat(buf, " bits physical, ");
    proc__itoa(ci->virt_addr_bits_, num, 10);
    strcat(buf, num);
    strcat(buf, " bits virtual\n");
    strcat(buf, "  Mode:           64-bit ring 0 kernel / ring 3 usrland\n");
    strcat(buf, "  Security:      ");
    if (f->has_smep_)
        strcat(buf, " SMEP");
    if (f->has_smap_)
        strcat(buf, " SMAP");
    if (f->has_nx_)
        strcat(buf, " NX/XD");
    strcat(buf, " W^X-enforced user isolation\n");
    strcat(buf, "  Features:      ");
    if (f->has_fpu_)
        strcat(buf, " fpu");
    if (f->has_vme_)
        strcat(buf, " vme");
    if (f->has_de_)
        strcat(buf, " de");
    if (f->has_pse_)
        strcat(buf, " pse");
    if (f->has_tsc_)
        strcat(buf, " tsc");
    if (f->has_msr_)
        strcat(buf, " msr");
    if (f->has_pae_)
        strcat(buf, " pae");
    if (f->has_apic_)
        strcat(buf, " apic");
    if (f->has_mtrr_)
        strcat(buf, " mtrr");
    if (f->has_pge_)
        strcat(buf, " pge");
    if (f->has_cmov_)
        strcat(buf, " cmov");
    if (f->has_pat_)
        strcat(buf, " pat");
    if (f->has_pse36_)
        strcat(buf, " pse36");
    if (f->has_clfsh_)
        strcat(buf, " clflush");
    if (f->has_mmx_)
        strcat(buf, " mmx");
    if (f->has_fxsr_)
        strcat(buf, " fxsr");
    if (f->has_sse_)
        strcat(buf, " sse");
    if (f->has_sse2_)
        strcat(buf, " sse2");
    if (f->has_htt_)
        strcat(buf, " ht");
    if (f->has_syscall_)
        strcat(buf, " syscall");
    if (f->has_nx_)
        strcat(buf, " nx");
    if (f->has_sse3_)
        strcat(buf, " sse3");
    if (f->has_pclmulqdq_)
        strcat(buf, " pclmulqdq");
    if (f->has_ssse3_)
        strcat(buf, " ssse3");
    if (f->has_fma_)
        strcat(buf, " fma");
    if (f->has_cx16_)
        strcat(buf, " cx16");
    if (f->has_sse4_1_)
        strcat(buf, " sse4_1");
    if (f->has_sse4_2_)
        strcat(buf, " sse4_2");
    if (f->has_movbe_)
        strcat(buf, " movbe");
    if (f->has_popcnt_)
        strcat(buf, " popcnt");
    if (f->has_aes_)
        strcat(buf, " aes");
    if (f->has_xsave_)
        strcat(buf, " xsave");
    if (f->has_osxsave_)
        strcat(buf, " osxsave");
    if (f->has_avx_)
        strcat(buf, " avx");
    if (f->has_f16c_)
        strcat(buf, " f16c");
    if (f->has_rdrand_)
        strcat(buf, " rdrand");
    if (f->has_fsgsbase_)
        strcat(buf, " fsgsbase");
    if (f->has_bmi1_)
        strcat(buf, " bmi1");
    if (f->has_avx2_)
        strcat(buf, " avx2");
    if (f->has_smep_)
        strcat(buf, " smep");
    if (f->has_bmi2_)
        strcat(buf, " bmi2");
    if (f->has_erms_)
        strcat(buf, " erms");
    if (f->has_invpcid_)
        strcat(buf, " invpcid");
    if (f->has_rdseed_)
        strcat(buf, " rdseed");
    if (f->has_smap_)
        strcat(buf, " smap");
    if (f->has_lahf_lm_)
        strcat(buf, " lahf_lm");
    if (f->has_abm_)
        strcat(buf, " abm");
    strcat(buf, "\n\n");
    *out_len = (u32)strlen(buf);
    return buf;
}
char *proc__gen_current(u32 *out_len)
{
    struct proc_buf pb = {0, 0, 0};
    if (proc__buf_ensure(&pb, 512) != 0)
        return 0;
    proc__buf_append(&pb, "current >>\n");
    if (!cur_task)
    {
        proc__buf_append(&pb, "No task currently running\n\n");
    }
    else
    {
        proc__buf_append(&pb, "State:       ");
        if (cur_task->state_ == _task_running)
            proc__buf_append(&pb, "RUNNING\n");
        else if (cur_task->state_ == _task_sleeping)
            proc__buf_append(&pb, "SLEEPING\n");
        else if (cur_task->state_ == _task_waiting)
            proc__buf_append(&pb, "WAITING\n");
        else if (cur_task->state_ == _task_blocked)
            proc__buf_append(&pb, "BLOCKED\n");
        else
            proc__buf_append(&pb, "DEAD\n");
        proc__buf_append(&pb, "Ring:        ");
        proc__buf_append(&pb, cur_task->is_ring3_ ? "Ring 3 (user)\n" : "Ring 0 (kernel)\n");
        if (cur_task->euid_ == 0)
        {
            proc__buf_append(&pb, "PML4 (CR3):  0x");
            proc__buf_append_num(&pb, (u64)(u32)cur_task->cr3_, 16);
            proc__buf_append(&pb, "\nKernel stack:0x");
            proc__buf_append_num(&pb, (u64)(u32)cur_task->kernel_stack_, 16);
            proc__buf_append(&pb, "\nHeap break:  0x");
            proc__buf_append_num(&pb, (u64)(u32)task__heap_end(cur_task), 16);
            proc__buf_append(&pb, "\n");
        }
        else
        {
            proc__buf_append(&pb, "PML4 (CR3):  [redacted]\nKernel stack:[redacted]\nHeap break:  0x");
            proc__buf_append_num(&pb, (u64)(u32)task__heap_end(cur_task), 16);
            proc__buf_append(&pb, "\n");
        }
        proc__buf_append(&pb, "Command:     ");
        if (cur_task->cmdline_[0])
        {
            proc__buf_append(&pb, cur_task->cmdline_);
            proc__buf_append(&pb, "\n");
        }
        else
        {
            proc__buf_append(&pb, "[kernel/main]\n");
        }
    }
    if (out_len)
        *out_len = pb.len_;
    return pb.data_;
}
char *proc__gen_tasks(u32 *out_len)
{
    struct proc_buf pb = {0, 0, 0};
    if (proc__buf_ensure(&pb, 4096) != 0)
        return 0;
    proc__buf_append(&pb, "PID   PPID  PGID  USER      STATE     RING  COMMAND\n");
    proc__buf_append(&pb, "----  ----  ----  --------  --------  ----  ------------------\n");
    proc__buf_append(&pb, "0     0     0     root      RUNNING   R0    [swapper]\n");
    extern smp_spinlock_t global_task_lock__;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (task_queue__)
    {
        struct task *t = task_queue__;
        do
        {
            if (t->pid_ > 0)
            {
                char num[32];
                proc__itoa((u64)t->pid_, num, 10);
                proc__buf_append(&pb, num);
                for (int k = (int)strlen(num); k < 6; k++)
                    proc__buf_append(&pb, " ");
                proc__itoa((u64)t->ppid_, num, 10);
                proc__buf_append(&pb, num);
                for (int k = (int)strlen(num); k < 6; k++)
                    proc__buf_append(&pb, " ");
                proc__itoa((u64)(t->pgid_ > 0 ? t->pgid_ : t->pid_), num, 10);
                proc__buf_append(&pb, num);
                for (int k = (int)strlen(num); k < 6; k++)
                    proc__buf_append(&pb, " ");
                const char *uname = (t->username_[0] != '\0') ? t->username_ : (t->uid_ == 0 ? "root" : "user");
                proc__buf_append(&pb, uname);
                for (int k = (int)strlen(uname); k < 10; k++)
                    proc__buf_append(&pb, " ");
                if (t->state_ == _task_dead)
                    proc__buf_append(&pb, "DEAD      ");
                else if (t->is_stopped_)
                    proc__buf_append(&pb, "STOPPED   ");
                else if (t->state_ == _task_running)
                    proc__buf_append(&pb, "RUNNING   ");
                else if (t->state_ == _task_sleeping)
                    proc__buf_append(&pb, "SLEEPING  ");
                else if (t->state_ == _task_waiting)
                    proc__buf_append(&pb, "WAITING   ");
                else if (t->state_ == _task_blocked)
                    proc__buf_append(&pb, "BLOCKED   ");
                else
                    proc__buf_append(&pb, "DEAD      ");
                proc__buf_append(&pb, t->is_ring3_ ? "R3    " : "R0    ");
                proc__buf_append(&pb, t->cmdline_[0] ? t->cmdline_ : "[unknown]");
                proc__buf_append(&pb, "\n");
            }
            t = t->global_next_;
        } while (t != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
    if (out_len)
        *out_len = pb.len_;
    return pb.data_;
}
char *proc__gen_version(u32 *out_len)
{
    struct proc_buf pb = {0, 0, 0};
    proc__buf_append(&pb, _OS_NAME " version " _TVER_STR " (" KERNEL_REL ") (" EDITION_ ") " TRIESTA_BUILD_STRING " " TRIESTA_ARCH "\n");
    if (out_len)
        *out_len = pb.len_;
    return pb.data_;
}
char *proc__gen_uptime(u32 *out_len)
{
    extern volatile u64 timer_ticks__;
    u64 ticks = timer_ticks__;
    u64 secs = ticks / 250ULL;
    u64 csec = ((ticks % 250ULL) * 100ULL) / 250ULL;
    struct proc_buf pb = {0, 0, 0};
    proc__buf_append_num(&pb, secs, 10);
    proc__buf_append(&pb, ".");
    if (csec < 10ULL)
        proc__buf_append(&pb, "0");
    proc__buf_append_num(&pb, csec, 10);
    proc__buf_append(&pb, "\n");
    if (out_len)
        *out_len = pb.len_;
    return pb.data_;
}
char *proc__gen_mounts(u32 *out_len)
{
    struct vfs_mount *mounts[64];
    int n = vfs__fetch_mounts_ref(mounts, 64);
    struct proc_buf pb = {0, 0, 0};
    if (proc__buf_ensure(&pb, 512) != 0)
    {
        for (int i = 0; i < n; i++)
            vfs__mount_dec_ref(mounts[i]);
        return 0;
    }
    for (int i = 0; i < n; i++)
    {
        struct vfs_mount *m = mounts[i];
        if (!m)
            continue;
        const char *fsname = (m->ops_ && m->ops_->name_) ? m->ops_->name_ : "unknown";
        const struct blk_dev *bd = (m->drive_ >= 0) ? blk__fetch_dev(m->drive_) : 0;
        if (bd && bd->name_[0])
        {
            proc__buf_append(&pb, "/dev/");
            proc__buf_append(&pb, bd->name_);
        }
        else
        {
            proc__buf_append(&pb, fsname);
        }
        proc__buf_append(&pb, " ");
        proc__buf_append(&pb, m->mount_point_[0] ? m->mount_point_ : "/");
        proc__buf_append(&pb, " ");
        proc__buf_append(&pb, fsname);
        proc__buf_append(&pb, (m->flags_ & MNT_RDONLY) ? " ro" : " rw");
        if (m->flags_ & MNT_NOSUID)
            proc__buf_append(&pb, ",nosuid");
        if (m->flags_ & MNT_NOEXEC)
            proc__buf_append(&pb, ",noexec");
        if (m->flags_ & MNT_NODEV)
            proc__buf_append(&pb, ",nodev");
        proc__buf_append(&pb, " 0 0\n");
    }
    for (int i = 0; i < n; i++)
        vfs__mount_dec_ref(mounts[i]);
    if (out_len)
        *out_len = pb.len_;
    return pb.data_;
}
char *proc__gen_console(u32 *out_len)
{
    char *buf = (char *)malloc_kern(512);
    if (!buf)
        return 0;
    int len = term__format_info(buf, 512);
    if (out_len)
        *out_len = (len > 0) ? (u32)len : 0U;
    return buf;
}

// end