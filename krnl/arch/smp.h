// smp.h
// last updated: 23/12/2026
#pragma once
#include "types.h"
#include "acpi.h"
#include "core/gdt.h"
struct task;
typedef volatile i32 smp_spinlock_t;
#define SMP_SPINLOCK_INIT 0
// first 6 fields have fixed ABI offsets used by boot/isr.asm (%gs)
struct per_cpu
{
    i32 cpu_id_;
    i32 lapic_id_;
    volatile i32 is_bsp_;
    volatile i32 is_online_;
    u64 kern_stack_;
    u64 user_rsp_scratch_;
    struct task *run_task_;
    struct task *idle_task_;
    u64 tick_cnt_;
    struct tss_entry tss_;
    u64 gdt_[8];
    u8 ist_stacks_[3][8192] __attribute__((aligned(16)));
    struct task *run_queue_;
    // locked: protects run_queue_ and task_cnt_ on this core ->
    smp_spinlock_t queue_lock__;
    volatile i32 task_cnt_;
    // locked: saved IRQ flags while queue_lock__ spans switch ->
    u64 pend_qlock_flags__;
    volatile i32 has_pend_qlock__;
    struct task *prev_leaving_;
    u64 pmm_mag_[64];
    int pmm_mag_cnt_;
    volatile i32 preempt_cnt_;
};
struct ap_mailbox
{
    u8 jmp_code_[8];
    u64 target_stack_;
    u64 target_cpu_id_;
    u64 entry_fn_;
    volatile u64 is_ap_ready_;
    u64 pml4_;
} __attribute__((packed));
#define AP_TRAMPOLINE_ADDR 0x70000ULL
static inline void smp__lock(smp_spinlock_t *lock)
{
    while (__sync_lock_test_and_set(lock, 1))
    {
        while (*lock)
            __asm__ __volatile__("pause");
    }
}
static inline int smp__trylock(smp_spinlock_t *lock)
{
    return __sync_lock_test_and_set(lock, 1) == 0;
}
static inline void smp__unlock(smp_spinlock_t *lock)
{
    __sync_lock_release(lock);
}
#define IPI_RESCHEDULE 0xFD
#define IPI_TLB_SHOOTDOWN 0xFE
void smp__init(void);
int smp__fetch_cpu_id(void);
struct per_cpu *smp__fetch_cur_cpu(void);
struct task **smp__fetch_cur_task_ptr(void);
int smp__fetch_online_cpus(void);
int smp__fetch_total_cpus(void);
struct per_cpu *smp__fetch_cpu(int cpu_id);
void smp__ap_main(u64 cpu_id);
void smp__send_ipi(int target_cpu_id, u8 vector);
void smp__broadcast_ipi(u8 vector, int include_self);
void smp__tlb_shootdown(u64 target_cr3, u64 vaddr);
void smp__tlb_shootdown_range(u64 target_cr3, u64 vaddr, u64 num_pages);
void smp__broadcast_tlb(u64 vaddr);
void preempt__disable(void);
void preempt__enable(void);

// end