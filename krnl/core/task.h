// task.h
// last updated: 27/12/2026
#pragma once
#include "types.h"
#include "arch/smp.h"
#include "core/lock.h"
enum task_state
{
    _task_running = 0,
    _task_blocked = 1,
    _task_dead = 2,
    _task_sleeping = 3,
    _task_waiting = 4
};
#define KSTACK_SIZE 32768
#define TASK_MAX_FD 1024
#define TASK_PATH_MAX 4096
#define TASK_MAX_GROUPS 64
#define TASK_MAX_UNVEIL 128
struct vfs_node;
struct hnd_table;
struct tin_proc_obj;
struct tin_thread_obj;
struct tin_vm_region;
struct mmap_shared_region;
#define VMA_FLAG_LAZY_ANON (1U << 0)
#define VMA_FLAG_SHARED (1U << 1)
#define VMA_FLAG_TIN (1U << 2)
#define VMA_FLAG_LAZY_FILE (1U << 3)
#define VMA_FLAG_NOEXEC (1U << 4)
struct vm_area
{
    u64 start_;
    u64 end_;
    u32 prot_;
    u32 flags_;
    struct vfs_node *file_node_;
    u64 file_off_;
    u64 file_len_;
    struct vm_area *next_;
};
struct task_vm
{
    int refcount_;
    int tgid_;
    smp_spinlock_t vm_lock__;
    smp_spinlock_t fd_lock__;
    smp_spinlock_t sig_lock__;
    smp_spinlock_t sandbox_lock__;
    u64 cr3_;
    u64 heap_end_;
    u64 mmap_end_;
    struct vfs_node *fds_[TASK_MAX_FD];
    u8 fd_flags_[TASK_MAX_FD];
    struct hnd_table *handles_;
    struct tin_vm_region *tin_regions_;
    struct mmap_shared_region *mmap_shared_;
    struct vm_area *vmas_;
    u64 tin_sysinfo_va_;
    bool is_unveil_active_;
    bool is_unveil_locked_;
    int unveil_count_;
    char **unveil_paths_;
    u32 unveil_perms_[TASK_MAX_UNVEIL];
    bool is_exec_in_progress_;
    void (*sig_handlers_[32])(int);
    void (*sig_restorers_[32])(void);
    u32 sig_action_masks_[32];
    int sig_action_flags_[32];
    u32 shared_pending_signals_;
    int group_exit_sig_;
    u64 itimer_real_due_ns_;
    u64 itimer_real_interval_ns_;
};
struct task
{
    u64 rsp_;
    u64 stack_base_;
    u64 kernel_stack_;
    void (*entry_)(void);
    bool is_ring3_;
    int pid_;
    int ppid_;
    u64 cr3_;
    u64 heap_end_;
    char cmdline_[1024];
    char exe_path_[TASK_PATH_MAX];
    int state_;
    u64 wake_tick_;
    struct vfs_node *fds_[TASK_MAX_FD];
    u8 fd_flags_[TASK_MAX_FD];
    char cwd_[TASK_PATH_MAX];
    int exit_code_;
    int exit_signal_;
    int uid_;
    int gid_;
    int euid_;
    int egid_;
    int suid_;
    int sgid_;
    int sid_;
    int pgid_;
    int ctty_pty_id_;
    int ngroups_;
    u32 groups_[TASK_MAX_GROUPS];
    char root_dir_[TASK_PATH_MAX];
    char username_[32];
    bool is_posix_allowed_;
    u32 umask_;
    u64 mmap_end_;
    void (*sig_handlers_[32])(int);
    void (*sig_restorers_[32])(void);
    u32 sig_action_masks_[32];
    int sig_action_flags_[32];
    u32 pending_signals_;
    u32 blocked_signals_;
    int sig_depth_;
    u64 *syscall_frame_;
    u64 sigret_rcx_;
    u64 sigret_r11_;
    bool is_sigret_iretq_;
    bool is_pledge_active_;
    u32 pledge_flags_;
    bool has_exec_pledge_;
    u32 exec_pledge_flags_;
    bool is_unveil_active_;
    bool is_unveil_locked_;
    int unveil_count_;
    char **unveil_paths_;
    u32 unveil_perms_[TASK_MAX_UNVEIL];
    u8 fpu_state_[1024] __attribute__((aligned(64)));
    u64 user_fs_base_;
    u64 user_gs_base_;
    int assigned_cpu_;
    bool is_posix_oz_;
    bool is_thread_;
    bool is_tin_proc_;
    int tgid_;
    u64 clear_tid_ptr_;
    struct task_vm *vm_;
    struct tin_proc_obj *proc_obj_;
    struct tin_thread_obj *thread_obj_;
    u32 tin_slots_[32];
    bool has_tin_spawn_slots_;
    u8 *tin_blob_;
    u32 tin_blob_len_;
    u32 tin_argc_;
    u32 tin_envc_;
    volatile u32 wake_seq_;
    volatile i32 on_cpu_;
    volatile u64 uaccess_recover_rip_;
    bool is_stopped_;
    int stop_sig_;
    bool stop_reported_;
    bool is_cont_pending_;
    bool is_auto_reap_;
    bool is_being_reaped_;
    bool is_exec_killed_;
    int epoll_poll_depth_;
    u64 last_syscall_num_;
    bool syscall_restartable_;
    struct task *next_;
    struct task *rq_prev_;
    struct task *global_next_;
};
static inline struct vfs_node **task__fds(struct task *t)
{
    return (t && t->vm_) ? t->vm_->fds_ : (t ? t->fds_ : 0);
}
static inline u8 *task__fd_flags(struct task *t)
{
    return (t && t->vm_) ? t->vm_->fd_flags_ : (t ? t->fd_flags_ : 0);
}
static inline u64 task__heap_end(const struct task *t)
{
    return (t && t->vm_) ? t->vm_->heap_end_ : (t ? t->heap_end_ : 0);
}
static inline u64 task__mmap_end(const struct task *t)
{
    return (t && t->vm_) ? t->vm_->mmap_end_ : (t ? t->mmap_end_ : 0);
}
static inline void (**task__sig_handlers(struct task *t))(int)
{
    return (t && t->vm_) ? t->vm_->sig_handlers_ : (t ? t->sig_handlers_ : 0);
}
static inline void (**task__sig_restorers(struct task *t))(void)
{
    return (t && t->vm_) ? t->vm_->sig_restorers_ : (t ? t->sig_restorers_ : 0);
}
static inline u32 *task__sig_action_masks(struct task *t)
{
    return (t && t->vm_) ? t->vm_->sig_action_masks_ : (t ? t->sig_action_masks_ : 0);
}
static inline int *task__sig_action_flags(struct task *t)
{
    return (t && t->vm_) ? t->vm_->sig_action_flags_ : (t ? t->sig_action_flags_ : 0);
}
static inline u32 task__all_pending_sigs(const struct task *t)
{
    if (!t)
        return 0;
    u32 p = __atomic_load_n(&t->pending_signals_, __ATOMIC_ACQUIRE);
    if (t->vm_)
        p |= __atomic_load_n(&t->vm_->shared_pending_signals_, __ATOMIC_ACQUIRE);
    return p;
}
static inline u32 task__pending_unblocked(const struct task *t)
{
    if (!t)
        return 0;
    return task__all_pending_sigs(t) & ~t->blocked_signals_;
}
int task__pop_deliverable_sig(struct task *t);
void task__fatal_sig(int signum);
void task__stop_cur(int signum);
int task__exec_quiesce_threads(void);
void task__sync_tgid_creds(const struct task *src);
void task__sync_tgid_fs(const struct task *src);
void task__sync_tgid_sandbox(const struct task *src);
int task__clone_unveil(struct task *dst, struct task *src);
int task__enq_thread_synced(struct task *th, struct task *src);
int task__send_sig_tgkill(int tgid, int tid, int signum);
struct task_vm *task_vm__create(u64 cr3, int tgid, u64 heap_end, u64 mmap_end);
void task_vm__put(struct task_vm *vm);
void task_vm__release(struct task *t);
void task__reap_dead_threads(void);
void task__kill_thread_group(int tgid, struct task *except);
extern u64 cur_kern_stack__;
#define cur_task (*smp__fetch_cur_task_ptr())
extern struct task *fg_task__;
extern smp_spinlock_t global_task_lock__;
extern struct task *task_queue__;
extern struct task *kbd_wait_task__;
struct task *mk_task(void (*entry_point)(), int is_ring3, u64 custom_stack, u64 cr3);
struct task *mk_kthread(void (*entry_point)(), const char *name);
int task__alloc_pid(void);
void task__enq(struct task *t);
void task__block(void);
void task__sleep(u32 ms);
void sched__arm_sleep_tick(u64 wake_tick);
void sched__arm_itimer_ns(u64 due_ns);
int task__send_sig_group_locked_async(int tgid, int signum);
void task__yield(void);
void task__unlink_locked(struct task *t);
void rm_task_unlinked(struct task *t);
void rm_task(struct task *t);
int task__kill(struct task *task);
int task__kill_pid(int pid);
int task__oom_kill_largest(void);
u64 task__oom_kill_count(void);
int task__send_sig(struct task *task, int signum);
int task__send_sig_async(struct task *task, int signum);
int task__send_sig_pid(int pid, int signum);
int task__send_sig_pgrp(int pgid, int signum);
int task__send_sig_pgrp_async(int pgid, int signum);
int task__send_sig_fg_async(int signum);
bool task__pgrp_accepts_sig(int pgid, int signum);
bool is_task_pgrp_settable(const struct task *caller, int pgid);
bool is_task_pgrp_orphaned(int pgid, int sid);
bool is_task_pid_alive_unstopped(int pid);
void task__restore_fg_pid(int prev_pid, const struct task *exclude);
int sig__deliver_frame(struct task *task, u64 *frame, int is_irq, int sig, void (*handler)(int));
void task__terminate_cur(int exit_code, int exit_signal);
static inline bool is_sig_fatal_default(int sig)
{
    return (sig == 1 || sig == 2 || sig == 3 || sig == 4 || sig == 5 || sig == 6 || sig == 7 || sig == 8 || sig == 9 || sig == 10 || sig == 11 || sig == 12 || sig == 13 || sig == 14 || sig == 15 || sig == 16 || sig == 24 || sig == 25 || sig == 26 || sig == 27 || sig == 29 || sig == 30 || sig == 31);
}
void sched__init(void);

// end