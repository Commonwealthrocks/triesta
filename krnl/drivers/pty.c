// pty.c
// last updated: 17/11/2026
#include "pty.h"
#include "mm/heap.h"
#include "dlib/string.h"
#include "core/task.h"
#include "core/serial.h"
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
static struct pty_pair ptys__[MAX_PTYS];
static smp_spinlock_t pty_tbl_lock__ = SMP_SPINLOCK_INIT;
void pty__init(void)
{
    for (int i = 0; i < MAX_PTYS; i++)
    {
        memset(&ptys__[i], 0, sizeof(struct pty_pair));
        ptys__[i].id_ = i;
        ptys__[i].lock__ = SMP_SPINLOCK_INIT;
        wq__init(&ptys__[i].slave_wait_);
        wq__init(&ptys__[i].master_wait_);
    }
}
static bool pty__ring_push(u8 *buf, int *tail, int head, u8 byte)
{
    int next = (*tail + 1) % PTY_BUFFER_SIZE;
    if (next == head)
        return false;
    buf[*tail] = byte;
    *tail = next;
    return true;
}
static bool pty__ring_pop(u8 *buf, int *head, int tail, u8 *out_byte)
{
    if (*head == tail)
        return false;
    *out_byte = buf[*head];
    *head = (*head + 1) % PTY_BUFFER_SIZE;
    return true;
}
static bool pty__ring_has_char(u8 *buf, int head, int tail, u8 target)
{
    int cur = head;
    while (cur != tail)
    {
        if (buf[cur] == target)
            return true;
        cur = (cur + 1) % PTY_BUFFER_SIZE;
    }
    return false;
}
static int pty__ring_cnt(int head, int tail)
{
    if (tail >= head)
        return tail - head;
    return (PTY_BUFFER_SIZE - head) + tail;
}
int pty__ioctl(struct vfs_node *node, u64 req, void *arg)
{
    if (!node || !node->ptr_)
        return -err_inval;
    struct pty_pair *pty = (struct pty_pair *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&pty->lock__, &flags);
    switch (req)
    {
    case TIOCGWINSZ:
        if (!arg)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_fault;
        }
        *(struct winsize *)arg = pty->ws_;
        spin_unlock_irqrestore(&pty->lock__, flags);
        return 0;
    case TIOCSWINSZ:
        if (!arg)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_fault;
        }
        pty->ws_ = *(struct winsize *)arg;
        spin_unlock_irqrestore(&pty->lock__, flags);
        return 0;
    case TCGETS:
        if (!arg)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_fault;
        }
        *(struct termios *)arg = pty->term_;
        spin_unlock_irqrestore(&pty->lock__, flags);
        return 0;
    case TCSETS:
    case 0x5403:
    case 0x5404:
        if (!arg)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_fault;
        }
        pty->term_ = *(struct termios *)arg;
        spin_unlock_irqrestore(&pty->lock__, flags);
        return 0;
    case TIOCSPGRP:
        if (!arg)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_fault;
        }
        pty->fg_pid_ = *(int *)arg;
        spin_unlock_irqrestore(&pty->lock__, flags);
        return 0;
    case TIOCGPGRP:
        if (!arg)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_fault;
        }
        *(int *)arg = pty->fg_pid_;
        spin_unlock_irqrestore(&pty->lock__, flags);
        return 0;
    default:
        spin_unlock_irqrestore(&pty->lock__, flags);
        return -err_notty;
    }
}
static int pty__master_read(struct vfs_node *node, u64 off, u32 sz, u8 *buf)
{
    (void)off;
    if (!node || !node->ptr_ || !buf || sz == 0)
        return 0;
    struct pty_pair *pty = (struct pty_pair *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&pty->lock__, &flags);
    u32 cnt = 0;
    while (cnt < sz)
    {
        u8 c;
        if (!pty__ring_pop(pty->s2m_buf_, &pty->s2m_head_, pty->s2m_tail_, &c))
            break;
        buf[cnt++] = c;
    }
    if (cnt == 0)
    {
        bool eof = pty->is_slave_closed_;
        spin_unlock_irqrestore(&pty->lock__, flags);
        return eof ? 0 : -err_noent;
    }
    spin_unlock_irqrestore(&pty->lock__, flags);
    return (int)cnt;
}
static int pty__master_write(struct vfs_node *node, u64 off, u32 sz, const u8 *buf)
{
    (void)off;
    if (!node || !node->ptr_ || !buf || sz == 0)
        return 0;
    struct pty_pair *pty = (struct pty_pair *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&pty->lock__, &flags);
    u32 written = 0;
    for (u32 i = 0; i < sz; i++)
    {
        u8 c = buf[i];
        if ((pty->term_.c_iflag & ICRNL) && c == '\r')
            c = '\n';
        bool is_canon = (pty->term_.c_lflag & ICANON) != 0;
        if ((pty->term_.c_lflag & ISIG) && c == 0x03)
        {
            int target_pid = pty->fg_pid_;
            bool signaled = false;
            if (target_pid > 0 && task__send_sig_pid(target_pid, 2) == 0)
            {
                signaled = true;
            }
            else if (fg_task__ && fg_task__->state_ != _task_dead)
            {
                task__send_sig(fg_task__, 2);
                signaled = true;
            }
            if (pty->term_.c_lflag & ECHO)
            {
                pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '^');
                pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, 'C');
                pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\r');
                pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\n');
            }
            if (!signaled)
            {
                pty->m2s_head_ = pty->m2s_tail_;
                pty__ring_push(pty->m2s_buf_, &pty->m2s_tail_, pty->m2s_head_, is_canon ? '\n' : 0x03);
            }
            wq__wake_all(&pty->slave_wait_);
            written++;
            continue;
        }
        if (is_canon && (c == 0x7F || c == '\b'))
        {
            if (pty->m2s_tail_ != pty->m2s_head_)
            {
                int prev = (pty->m2s_tail_ + PTY_BUFFER_SIZE - 1) % PTY_BUFFER_SIZE;
                if (pty->m2s_buf_[prev] != '\n')
                {
                    pty->m2s_tail_ = prev;
                    if (pty->term_.c_lflag & ECHO)
                    {
                        pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\b');
                        pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, ' ');
                        pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\b');
                    }
                }
            }
            written++;
            continue;
        }
        if (is_canon && c == 0x15)
        {
            while (pty->m2s_tail_ != pty->m2s_head_)
            {
                int prev = (pty->m2s_tail_ + PTY_BUFFER_SIZE - 1) % PTY_BUFFER_SIZE;
                if (pty->m2s_buf_[prev] == '\n')
                    break;
                pty->m2s_tail_ = prev;
                if (pty->term_.c_lflag & ECHO)
                {
                    pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\b');
                    pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, ' ');
                    pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\b');
                }
            }
            written++;
            continue;
        }
        if (is_canon && c == 0x04)
        {
            wq__wake_all(&pty->slave_wait_);
            written++;
            continue;
        }
        if (pty->term_.c_lflag & ECHO)
        {
            if (c == '\n')
            {
                if (pty->term_.c_oflag & ONLCR)
                    pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\r');
                pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\n');
            }
            else
            {
                pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, c);
            }
        }
        if (!pty__ring_push(pty->m2s_buf_, &pty->m2s_tail_, pty->m2s_head_, c))
            break;
        written++;
    }
    if (written > 0)
    {
        if (!(pty->term_.c_lflag & ICANON) ||
            pty__ring_has_char(pty->m2s_buf_, pty->m2s_head_, pty->m2s_tail_, '\n'))
            wq__wake_all(&pty->slave_wait_);
    }
    spin_unlock_irqrestore(&pty->lock__, flags);
    return (int)written;
}
static void pty__master_close(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return;
    struct pty_pair *pty = (struct pty_pair *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&pty->lock__, &flags);
    pty->is_master_closed_ = true;
    wq__wake_all(&pty->slave_wait_);
    if (pty->is_slave_closed_)
        pty->is_used_ = false;
    spin_unlock_irqrestore(&pty->lock__, flags);
}
static int pty__slave_read(struct vfs_node *node, u64 off, u32 sz, u8 *buf)
{
    (void)off;
    if (!node || !node->ptr_ || !buf || sz == 0)
        return 0;
    struct pty_pair *pty = (struct pty_pair *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&pty->lock__, &flags);
    if (pty->term_.c_lflag & ICANON)
    {
        while (!pty__ring_has_char(pty->m2s_buf_, pty->m2s_head_, pty->m2s_tail_, '\n'))
        {
            if (pty->is_master_closed_)
                break;
            wq__sleep_unlock(&pty->slave_wait_, &pty->lock__, &flags);
            if (cur_task && cur_task->state_ == _task_dead)
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return -err_perm;
            }
        }
        u32 cnt = 0;
        while (cnt < sz)
        {
            u8 c;
            if (!pty__ring_pop(pty->m2s_buf_, &pty->m2s_head_, pty->m2s_tail_, &c))
                break;
            buf[cnt++] = c;
            if (c == '\n')
                break;
        }
        spin_unlock_irqrestore(&pty->lock__, flags);
        return (int)cnt;
    }
    int vmin = pty->term_.c_cc[VMIN];
    int vtime = pty->term_.c_cc[VTIME];
    if (vmin == 0 && vtime == 0)
    {
        if (pty__ring_cnt(pty->m2s_head_, pty->m2s_tail_) == 0)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return 0;
        }
    }
    else if (vmin == 0 && vtime > 0)
    {
        extern volatile u64 timer_ticks__;
        u64 timeout_ticks = (u64)vtime * 25;
        u64 start_tick = timer_ticks__;
        while (pty__ring_cnt(pty->m2s_head_, pty->m2s_tail_) == 0)
        {
            if (pty->is_master_closed_ || (timer_ticks__ - start_tick >= timeout_ticks))
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return 0;
            }
            spin_unlock_irqrestore(&pty->lock__, flags);
            __asm__ __volatile__("sti\n\thlt");
            spin_lock_irqsave(&pty->lock__, &flags);
            if (cur_task && cur_task->state_ == _task_dead)
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return -err_perm;
            }
        }
    }
    else
    {
        while (pty__ring_cnt(pty->m2s_head_, pty->m2s_tail_) == 0)
        {
            if (pty->is_master_closed_)
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return 0;
            }
            wq__sleep_unlock(&pty->slave_wait_, &pty->lock__, &flags);
            if (cur_task && cur_task->state_ == _task_dead)
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return -err_perm;
            }
        }
    }
    u32 cnt = 0;
    while (cnt < sz)
    {
        u8 c;
        if (!pty__ring_pop(pty->m2s_buf_, &pty->m2s_head_, pty->m2s_tail_, &c))
            break;
        buf[cnt++] = c;
    }
    spin_unlock_irqrestore(&pty->lock__, flags);
    return (int)cnt;
}
static int pty__slave_write(struct vfs_node *node, u64 off, u32 sz, const u8 *buf)
{
    (void)off;
    if (!node || !node->ptr_ || !buf || sz == 0)
        return 0;
    struct pty_pair *pty = (struct pty_pair *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&pty->lock__, &flags);
    u32 written = 0;
    for (u32 i = 0; i < sz; i++)
    {
        u8 c = buf[i];
        if ((pty->term_.c_oflag & ONLCR) && c == '\n')
            pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\r');
        if (!pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, c))
            break;
        written++;
    }
    if (written > 0)
        wq__wake_all(&pty->master_wait_);
    spin_unlock_irqrestore(&pty->lock__, flags);
    return (int)written;
}
static void pty__slave_close(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return;
    struct pty_pair *pty = (struct pty_pair *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&pty->lock__, &flags);
    pty->is_slave_closed_ = true;
    wq__wake_all(&pty->master_wait_);
    if (pty->is_master_closed_)
        pty->is_used_ = false;
    spin_unlock_irqrestore(&pty->lock__, flags);
}
int mk_pty(int *out_master_fd, int *out_slave_fd)
{
    if (!out_master_fd || !out_slave_fd)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&pty_tbl_lock__, &flags);
    int slot = -1;
    for (int i = 0; i < MAX_PTYS; i++)
    {
        if (!ptys__[i].is_used_)
        {
            slot = i;
            ptys__[i].is_used_ = true;
            break;
        }
    }
    spin_unlock_irqrestore(&pty_tbl_lock__, flags);
    if (slot == -1)
        return -err_nospc;
    struct pty_pair *pty = &ptys__[slot];
    memset(pty, 0, sizeof(struct pty_pair));
    pty->is_used_ = true;
    pty->id_ = slot;
    pty->owner_uid_ = cur_task ? (u32)cur_task->euid_ : 0U;
    pty->lock__ = SMP_SPINLOCK_INIT;
    wq__init(&pty->slave_wait_);
    wq__init(&pty->master_wait_);
    pty->ws_.ws_row = 25;
    pty->ws_.ws_col = 80;
    pty->term_.c_iflag = ICRNL | IXON;
    pty->term_.c_oflag = OPOST | ONLCR;
    pty->term_.c_cflag = CS8 | CREAD;
    pty->term_.c_lflag = ICANON | ECHO | ECHOE | ECHOK | ISIG | IEXTEN;
    pty->term_.c_cc[VINTR] = 3;
    pty->term_.c_cc[VQUIT] = 28;
    pty->term_.c_cc[VERASE] = 127;
    pty->term_.c_cc[VKILL] = 21;
    pty->term_.c_cc[VEOF] = 4;
    pty->term_.c_cc[VTIME] = 0;
    pty->term_.c_cc[VMIN] = 1;
    pty->term_.c_cc[VWERASE] = 23;
    struct vfs_node *master_node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!master_node)
    {
        pty->is_used_ = false;
        return -err_nomem;
    }
    memset(master_node, 0, sizeof(struct vfs_node));
    strcpy(master_node->name_, "ptm");
    master_node->flags_ = O_RDWR;
    master_node->read_ = pty__master_read;
    master_node->write_ = pty__master_write;
    master_node->close_ = pty__master_close;
    master_node->ioctl_ = pty__ioctl;
    master_node->is_pty_ = 1;
    master_node->refcount_ = 1;
    master_node->ptr_ = pty;
    struct vfs_node *slave_node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!slave_node)
    {
        mfree_kern(master_node);
        pty->is_used_ = false;
        return -err_nomem;
    }
    memset(slave_node, 0, sizeof(struct vfs_node));
    strcpy(slave_node->name_, "pts");
    slave_node->flags_ = O_RDWR;
    slave_node->read_ = pty__slave_read;
    slave_node->write_ = pty__slave_write;
    slave_node->close_ = pty__slave_close;
    slave_node->ioctl_ = pty__ioctl;
    slave_node->is_pty_ = 2;
    slave_node->refcount_ = 1;
    slave_node->ptr_ = pty;
    int mfd = vfs__alloc_fd(master_node);
    if (mfd < 0)
    {
        mfree_kern(master_node);
        mfree_kern(slave_node);
        pty->is_used_ = false;
        return -err_mfile;
    }
    int sfd = vfs__alloc_fd(slave_node);
    if (sfd < 0)
    {
        vfs__close(mfd);
        mfree_kern(slave_node);
        pty->is_used_ = false;
        return -err_mfile;
    }
    *out_master_fd = mfd;
    *out_slave_fd = sfd;
    return 0;
}
u64 sys_openpty_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    int *amaster = (int *)arg1;
    int *aslave = (int *)arg2;
    if (!amaster || !aslave)
        return (u64)-err_fault;
    int mfd = -1, sfd = -1;
    int res = mk_pty(&mfd, &sfd);
    if (res != 0)
        return (u64)res;
    if (uaccess__to_user(amaster, &mfd, sizeof(int)) != 0 ||
        uaccess__to_user(aslave, &sfd, sizeof(int)) != 0)
    {
        vfs__close(mfd);
        vfs__close(sfd);
        return (u64)-err_fault;
    }
    return 0;
}
bool is_pty_active(int id)
{
    if (id < 0 || id >= MAX_PTYS)
        return false;
    return ptys__[id].is_used_ && !ptys__[id].is_slave_closed_;
}
struct pty_pair *pty__fetch_by_id(int id)
{
    if (id < 0 || id >= MAX_PTYS || !ptys__[id].is_used_)
        return 0;
    return &ptys__[id];
}
struct vfs_node *mk_pty_slave_node(int id)
{
    if (id < 0 || id >= MAX_PTYS || !ptys__[id].is_used_)
        return 0;
    struct vfs_node *slave_node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!slave_node)
        return 0;
    memset(slave_node, 0, sizeof(struct vfs_node));
    strcpy(slave_node->name_, "pts");
    slave_node->flags_ = O_RDWR;
    slave_node->read_ = pty__slave_read;
    slave_node->write_ = pty__slave_write;
    slave_node->close_ = pty__slave_close;
    slave_node->ioctl_ = pty__ioctl;
    slave_node->is_pty_ = 2;
    slave_node->refcount_ = 1;
    slave_node->ptr_ = &ptys__[id];
    return slave_node;
}
i16 pty__poll_events(struct vfs_node *node, i16 events)
{
    if (!node || !node->ptr_ || !node->is_pty_)
        return 0;
    struct pty_pair *pty = (struct pty_pair *)node->ptr_;
    i16 rev = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&pty->lock__, &flags);
    if (node->is_pty_ == 1)
    {
        if ((events & 0x0001) && pty__ring_cnt(pty->s2m_head_, pty->s2m_tail_) > 0)
            rev |= 0x0001;
        if ((events & 0x0004) && pty__ring_cnt(pty->m2s_head_, pty->m2s_tail_) < (PTY_BUFFER_SIZE - 1))
            rev |= 0x0004;
        if (pty->is_slave_closed_)
            rev |= 0x0011;
    }
    else if (node->is_pty_ == 2)
    {
        bool avail = (pty->term_.c_lflag & ICANON)
                         ? pty__ring_has_char(pty->m2s_buf_, pty->m2s_head_, pty->m2s_tail_, '\n')
                         : (pty__ring_cnt(pty->m2s_head_, pty->m2s_tail_) > 0);
        if ((events & 0x0001) && avail)
            rev |= 0x0001;
        if ((events & 0x0004) && pty__ring_cnt(pty->s2m_head_, pty->s2m_tail_) < (PTY_BUFFER_SIZE - 1))
            rev |= 0x0004;
        if (pty->is_master_closed_)
            rev |= 0x0011;
    }
    spin_unlock_irqrestore(&pty->lock__, flags);
    return rev;
}

// end