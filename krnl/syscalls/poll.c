// poll.c
// last updated: 27/12/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "core/task.h"
#include "core/wait.h"
#include "fs/vfs.h"
#include "mm/heap.h"
#include "fs/devfs.h"
#include "fs/pipe.h"
#include "fs/ipcfs.h"
#include "drivers/keyboard.h"
#include "drivers/pty.h"
#include "net/socket.h"
struct pollfd
{
    i32 fd_;
    i16 events_;
    i16 revents_;
};
#define POLLIN 0x0001
#define POLLPRI 0x0002
#define POLLOUT 0x0004
#define POLLERR 0x0008
#define POLLHUP 0x0010
#define POLLNVAL 0x0020
#define POLLRDNORM 0x0040
#define POLLWRNORM 0x0100
extern volatile u64 timer_ticks__;
static struct wait_queue poll_wq__ = {SMP_SPINLOCK_INIT, 0};
static volatile u64 poll_gen__ = 0;
void poll__notify(void)
{
    __atomic_add_fetch(&poll_gen__, 1ULL, __ATOMIC_RELEASE);
    if (__atomic_load_n(&poll_wq__.head_, __ATOMIC_ACQUIRE))
        wq__wake_all(&poll_wq__);
}
u64 poll__fetch_gen(void)
{
    return __atomic_load_n(&poll_gen__, __ATOMIC_ACQUIRE);
}
void poll__wait_gen(u64 seen_gen, bool has_timeout, u64 wake_tick)
{
    wq__sleep_seq(&poll_wq__, &poll_gen__, seen_gen, has_timeout, wake_tick);
}
u32 poll__eval_node(struct vfs_node *node, int fd, u32 req_events)
{
    u32 base_req = req_events;
    if (req_events & POLLRDNORM)
        base_req |= POLLIN;
    if (req_events & POLLWRNORM)
        base_req |= POLLOUT;
    u32 rev = 0;
    if (node && node->poll_)
    {
        u32 raw = node->poll_(node);
        rev = raw & (base_req | POLLERR | POLLHUP | POLLNVAL);
    }
    else if (node && node->is_pty_)
    {
        rev = (u32)pty__poll_events(node, (i16)base_req);
    }
    else if (node && node->is_socket_)
    {
        rev = (u32)sock__poll_events(node, (i16)base_req);
    }
    else if (node && is_pipe_node(node))
    {
        rev = (u32)pipe__poll_events(node, (i16)base_req);
    }
    else
    {
        if (base_req & POLLIN)
        {
            if (fd == 0 && !node && !is_vfs_redirected(0))
            {
                if (has_kbd_char())
                    rev |= POLLIN;
            }
            else if (node)
            {
                if (dev__is_tty(node))
                {
                    if (has_kbd_char())
                        rev |= POLLIN;
                }
                else if (has_ipc_data(node))
                {
                    rev |= POLLIN;
                }
                else if (node->read_ && !can_ipc_write(node))
                {
                    rev |= POLLIN;
                }
            }
        }
        if (base_req & POLLOUT)
        {
            if ((fd == 1 || fd == 2) && !node && !is_vfs_redirected(fd))
            {
                rev |= POLLOUT;
            }
            else if (node)
            {
                if (can_ipc_write(node) || node->write_)
                    rev |= POLLOUT;
            }
        }
    }
    if ((rev & POLLIN) && (req_events & POLLRDNORM))
        rev |= POLLRDNORM;
    if ((rev & POLLOUT) && (req_events & POLLWRNORM))
        rev |= POLLWRNORM;
    if (!(req_events & POLLIN))
        rev &= ~(u32)POLLIN;
    if (!(req_events & POLLOUT))
        rev &= ~(u32)POLLOUT;
    return rev;
}
static int check_poll_fds(struct pollfd *fds, u64 nfds, u64 *out_next_tick)
{
    int ready_count = 0;
    for (u64 i = 0; i < nfds; i++)
    {
        fds[i].revents_ = 0;
        int fd = fds[i].fd_;
        if (fd < 0)
            continue;
        if (fd >= MAX_FD)
        {
            fds[i].revents_ = POLLNVAL;
            ready_count++;
            continue;
        }
        struct vfs_node *node = vfs__get_fd(fd);
        if (!node && (fd > 2 || is_vfs_redirected(fd)))
        {
            fds[i].revents_ = POLLNVAL;
            ready_count++;
            continue;
        }
        fds[i].revents_ = (i16)poll__eval_node(node, fd, (u32)(u16)fds[i].events_);
        if (node && out_next_tick)
        {
            u64 t_tick = timerfd__next_wake_tick(node);
            if (t_tick != 0 && (*out_next_tick == 0 || t_tick < *out_next_tick))
                *out_next_tick = t_tick;
        }
        if (node)
            vfs__rel_node(node);
        if (fds[i].revents_)
            ready_count++;
    }
    return ready_count;
}
u64 sys_poll_handler(u64 arg1, u64 arg2, u64 arg3)
{
    struct pollfd *user_fds = (struct pollfd *)arg1;
    u64 nfds = arg2;
    i64 raw_timeout = (i64)arg3;
    if (raw_timeout < -2147483648LL || raw_timeout > 2147483647LL)
        return (u64)-err_inval;
    int timeout_ms = (int)raw_timeout;
    if (nfds > (u64)MAX_FD || !cur_task)
        return (u64)-err_inval;
    struct pollfd stack_fds[64];
    struct pollfd *kfds = stack_fds;
    bool is_heap = false;
    if (nfds > 64)
    {
        kfds = (struct pollfd *)malloc_kern(sizeof(struct pollfd) * nfds);
        if (!kfds)
            return (u64)-err_nomem;
        is_heap = true;
    }
    u64 ret_val = 0;
    if (nfds > 0)
    {
        if (!user_fds || uaccess__from_user(kfds, user_fds, sizeof(struct pollfd) * nfds) != 0)
        {
            ret_val = (u64)-err_fault;
            goto poll_done;
        }
    }
    u64 seen_gen = poll__fetch_gen();
    u64 next_timer = 0;
    int ready = check_poll_fds(kfds, nfds, &next_timer);
    if (ready > 0 || timeout_ms == 0)
    {
        if (nfds > 0 && uaccess__to_user(user_fds, kfds, sizeof(struct pollfd) * nfds) != 0)
            ret_val = (u64)-err_fault;
        else
            ret_val = (u64)ready;
        goto poll_done;
    }
    u64 start_tick = timer_ticks__;
    u64 wait_ticks = (timeout_ms > 0) ? (((u64)(u32)timeout_ms + 3ULL) / 4ULL) : 0ULL;
    u64 deadline = (timeout_ms > 0) ? (start_tick + wait_ticks) : 0ULL;
    while (timeout_ms < 0 || timer_ticks__ < deadline)
    {
        if (task__pending_unblocked(cur_task))
        {
            ret_val = (u64)-err_intr;
            goto poll_done;
        }
        bool has_to = (timeout_ms > 0) || (next_timer != 0);
        u64 wake_t = deadline;
        if (next_timer != 0 && (wake_t == 0 || next_timer < wake_t))
            wake_t = next_timer;
        poll__wait_gen(seen_gen, has_to, wake_t);
        seen_gen = poll__fetch_gen();
        next_timer = 0;
        ready = check_poll_fds(kfds, nfds, &next_timer);
        if (ready > 0)
        {
            if (nfds > 0 && uaccess__to_user(user_fds, kfds, sizeof(struct pollfd) * nfds) != 0)
                ret_val = (u64)-err_fault;
            else
                ret_val = (u64)ready;
            goto poll_done;
        }
    }
    if (nfds > 0 &&
        uaccess__to_user(user_fds, kfds, sizeof(struct pollfd) * nfds) != 0)
        ret_val = (u64)-err_fault;
poll_done:
    if (is_heap)
        mfree_kern(kfds);
    return ret_val;
}

// end