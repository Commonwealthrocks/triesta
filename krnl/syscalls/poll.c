// poll.c
// last updated: 13/12/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "core/task.h"
#include "fs/vfs.h"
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
extern volatile u64 timer_ticks__;
u32 poll__eval_node(struct vfs_node *node, int fd, u32 req_events)
{
    if (node && node->poll_)
    {
        u32 raw = node->poll_(node);
        return raw & (req_events | POLLERR | POLLHUP | POLLNVAL);
    }
    if (node && node->is_pty_)
        return (u32)pty__poll_events(node, (i16)req_events);
    if (node && node->is_socket_)
        return (u32)sock__poll_events(node, (i16)req_events);
    if (node && is_pipe_node(node))
        return (u32)pipe__poll_events(node, (i16)req_events);
    u32 rev = 0;
    if (req_events & POLLIN)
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
    if (req_events & POLLOUT)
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
    return rev;
}
static int check_poll_fds(struct pollfd *fds, u64 nfds)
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
    if (nfds > 128 || !cur_task)
        return (u64)-err_inval;
    struct pollfd kfds[128];
    if (nfds > 0)
    {
        if (!user_fds || uaccess__from_user(kfds, user_fds, sizeof(struct pollfd) * nfds) != 0)
            return (u64)-err_fault;
    }
    int ready = check_poll_fds(kfds, nfds);
    if (ready > 0 || timeout_ms == 0)
    {
        if (nfds > 0 && uaccess__to_user(user_fds, kfds, sizeof(struct pollfd) * nfds) != 0)
            return (u64)-err_fault;
        return (u64)ready;
    }
    u64 start_tick = timer_ticks__;
    u64 wait_ticks = (timeout_ms > 0) ? (((u64)(u32)timeout_ms + 3ULL) / 4ULL) : 0ULL;
    while (timeout_ms < 0 || (timer_ticks__ - start_tick) < wait_ticks)
    {
        if (task__pending_unblocked(cur_task))
            return (u64)-err_intr;
        task__yield();
        ready = check_poll_fds(kfds, nfds);
        if (ready > 0)
        {
            if (nfds > 0 && uaccess__to_user(user_fds, kfds, sizeof(struct pollfd) * nfds) != 0)
                return (u64)-err_fault;
            return (u64)ready;
        }
    }
    if (nfds > 0 &&
        uaccess__to_user(user_fds, kfds, sizeof(struct pollfd) * nfds) != 0)
        return (u64)-err_fault;
    return 0;
}

// end