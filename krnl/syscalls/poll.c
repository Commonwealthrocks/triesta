// poll.c
// last updated: 29/11/2026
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
        if (!node && fd != 0 && fd != 1 && fd != 2)
        {
            fds[i].revents_ = POLLNVAL;
            ready_count++;
            continue;
        }
        if (node && node->is_pty_)
        {
            fds[i].revents_ |= (i16)pty__poll_events(node, fds[i].events_);
            vfs__rel_node(node);
            if (fds[i].revents_)
                ready_count++;
            continue;
        }
        if (node && node->is_socket_)
        {
            fds[i].revents_ |= (i16)sock__poll_events(node, fds[i].events_);
            vfs__rel_node(node);
            if (fds[i].revents_)
                ready_count++;
            continue;
        }
        if (node && is_pipe_node(node))
        {
            fds[i].revents_ |= (i16)pipe__poll_events(node, fds[i].events_);
            vfs__rel_node(node);
            if (fds[i].revents_)
                ready_count++;
            continue;
        }
        if (fds[i].events_ & POLLIN)
        {
            if (fd == 0 && !is_vfs_redirected(0))
            {
                if (has_kbd_char())
                    fds[i].revents_ |= POLLIN;
            }
            else if (node)
            {
                if (dev__is_tty(node))
                {
                    if (has_kbd_char())
                        fds[i].revents_ |= POLLIN;
                }
                else if (has_ipc_data(node))
                {
                    fds[i].revents_ |= POLLIN;
                }
                else if (node->read_ && !can_ipc_write(node))
                {
                    fds[i].revents_ |= POLLIN;
                }
            }
        }
        if (fds[i].events_ & POLLOUT)
        {
            if ((fd == 1 || fd == 2) && !is_vfs_redirected(fd))
            {
                fds[i].revents_ |= POLLOUT;
            }
            else if (node)
            {
                if (can_ipc_write(node) || node->write_)
                    fds[i].revents_ |= POLLOUT;
            }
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
    int timeout_ms = (int)arg3;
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
        if (cur_task->pending_signals_ & ~cur_task->blocked_signals_)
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