// pty.c
// last updated: 27/12/2026
#include "pty.h"
#include "mm/heap.h"
#include "dlib/string.h"
#include "core/task.h"
#include "core/serial.h"
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "tin/tin_obj.h"
#include "posix/errno.h"
static struct pty_pair *ptys__ = 0;
static smp_spinlock_t pty_tbl_lock__ = SMP_SPINLOCK_INIT;
void pty__init(void)
{
    if (!ptys__)
    {
        ptys__ = (struct pty_pair *)malloc_kern(sizeof(struct pty_pair) * (usize)MAX_PTYS);
        if (!ptys__)
            return;
    }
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
static int pty__ring_cnt(int head, int tail)
{
    if (tail >= head)
        return tail - head;
    return (PTY_BUFFER_SIZE - head) + tail;
}
static int pty__ring_free(int head, int tail)
{
    return (PTY_BUFFER_SIZE - 1) - pty__ring_cnt(head, tail);
}
static bool pty__m2s_push(struct pty_pair *pty, u8 byte, bool is_eof)
{
    int next = (pty->m2s_tail_ + 1) % PTY_BUFFER_SIZE;
    if (next == pty->m2s_head_)
        return false;
    pty->m2s_buf_[pty->m2s_tail_] = byte;
    pty->m2s_eof_[pty->m2s_tail_] = is_eof ? 1 : 0;
    pty->m2s_tail_ = next;
    return true;
}
static bool pty__m2s_pop(struct pty_pair *pty, u8 *out_byte, bool *out_eof)
{
    if (pty->m2s_head_ == pty->m2s_tail_)
        return false;
    *out_byte = pty->m2s_buf_[pty->m2s_head_];
    *out_eof = (pty->m2s_eof_[pty->m2s_head_] != 0);
    pty->m2s_head_ = (pty->m2s_head_ + 1) % PTY_BUFFER_SIZE;
    return true;
}
static bool pty__m2s_has_ready(struct pty_pair *pty)
{
    int cur = pty->m2s_head_;
    while (cur != pty->m2s_tail_)
    {
        if (pty->m2s_eof_[cur] != 0 || pty->m2s_buf_[cur] == '\n')
            return true;
        cur = (cur + 1) % PTY_BUFFER_SIZE;
    }
    return false;
}
static int pty__check_bg_read(struct pty_pair *pty)
{
    if (!pty || !cur_task || !cur_task->is_ring3_ || cur_task->pid_ <= 1)
        return 0;
    for (;;)
    {
        irq_flags_t f;
        spin_lock_irqsave(&pty->lock__, &f);
        int fg = pty->fg_pid_;
        int psid = pty->sid_;
        bool is_dead = (pty->master_refs_ <= 0);
        spin_unlock_irqrestore(&pty->lock__, f);
        if (is_dead || fg <= 1 || cur_task->pgid_ <= 1 || cur_task->pgid_ == fg)
            return 0;
        if (psid > 1 && cur_task->sid_ != psid)
            return 0;
        if (psid <= 1 && cur_task->ctty_pty_id_ != pty->id_)
            return 0;
        bool is_ign = (task__sig_handlers(cur_task)[21] == (void (*)(int))1);
        bool is_blk = ((cur_task->blocked_signals_ & (1U << 21)) != 0);
        if (is_ign || is_blk || is_task_pgrp_orphaned(cur_task->pgid_, cur_task->sid_))
            return -err_io;
        task__send_sig_pgrp(cur_task->pgid_, 21);
        if (task__pending_unblocked(cur_task))
            return -err_intr;
    }
}
static int pty__check_bg_write(struct pty_pair *pty)
{
    if (!pty || !cur_task || !cur_task->is_ring3_ || cur_task->pid_ <= 1)
        return 0;
    for (;;)
    {
        irq_flags_t f;
        spin_lock_irqsave(&pty->lock__, &f);
        bool is_tostop = (pty->term_.c_lflag & TOSTOP) != 0;
        int fg = pty->fg_pid_;
        int psid = pty->sid_;
        bool is_dead = (pty->master_refs_ <= 0);
        spin_unlock_irqrestore(&pty->lock__, f);
        if (!is_tostop || is_dead || fg <= 1 || cur_task->pgid_ <= 1 || cur_task->pgid_ == fg)
            return 0;
        if (psid > 1 && cur_task->sid_ != psid)
            return 0;
        if (psid <= 1 && cur_task->ctty_pty_id_ != pty->id_)
            return 0;
        bool is_ign = (task__sig_handlers(cur_task)[22] == (void (*)(int))1);
        bool is_blk = ((cur_task->blocked_signals_ & (1U << 22)) != 0);
        if (is_ign || is_blk)
            return 0;
        if (is_task_pgrp_orphaned(cur_task->pgid_, cur_task->sid_))
            return -err_io;
        task__send_sig_pgrp(cur_task->pgid_, 22);
        if (task__pending_unblocked(cur_task))
            return -err_intr;
    }
}
static int pty__check_bg_tcset(struct pty_pair *pty)
{
    if (!pty || !cur_task || !cur_task->is_ring3_ || cur_task->pid_ <= 1)
        return 0;
    for (;;)
    {
        irq_flags_t f;
        spin_lock_irqsave(&pty->lock__, &f);
        int fg = pty->fg_pid_;
        int psid = pty->sid_;
        bool is_dead = (pty->master_refs_ <= 0);
        spin_unlock_irqrestore(&pty->lock__, f);
        if (is_dead || fg <= 1 || cur_task->pgid_ <= 1 || cur_task->pgid_ == fg)
            return 0;
        if (psid > 1 && cur_task->sid_ != psid)
            return 0;
        if (psid <= 1 && cur_task->ctty_pty_id_ != pty->id_)
            return 0;
        bool is_ign = (task__sig_handlers(cur_task)[22] == (void (*)(int))1);
        bool is_blk = ((cur_task->blocked_signals_ & (1U << 22)) != 0);
        if (is_ign || is_blk)
            return 0;
        if (is_task_pgrp_orphaned(cur_task->pgid_, cur_task->sid_))
            return -err_io;
        task__send_sig_pgrp(cur_task->pgid_, 22);
        if (task__pending_unblocked(cur_task))
            return -err_intr;
    }
}
int pty__ioctl(struct vfs_node *node, u64 req, void *arg)
{
    if (!node || !node->ptr_)
        return -err_inval;
    struct pty_pair *pty = (struct pty_pair *)node->ptr_;
    int winch_pid = -1;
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
        {
            const struct winsize *ws = (const struct winsize *)arg;
            if (ws->ws_row > 0 && ws->ws_col > 0)
            {
                if (pty->ws_.ws_row != ws->ws_row || pty->ws_.ws_col != ws->ws_col)
                    winch_pid = pty->fg_pid_;
                pty->ws_ = *ws;
            }
        }
        spin_unlock_irqrestore(&pty->lock__, flags);
        if (winch_pid > 0 && task__send_sig_pgrp(winch_pid, 28) < 0)
            task__send_sig_pid(winch_pid, 28);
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
    case TCSETSF:
        if (!arg)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_fault;
        }
        if (node->is_pty_ == 2)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            int bg_rc = pty__check_bg_tcset(pty);
            if (bg_rc < 0)
                return bg_rc;
            spin_lock_irqsave(&pty->lock__, &flags);
        }
        pty->m2s_head_ = 0;
        pty->m2s_tail_ = 0;
        wq__wake_all(&pty->master_wait_);
        pty->term_ = *(struct termios *)arg;
        if ((pty->term_.c_iflag & IXON) == 0 && pty->is_output_paused_)
        {
            pty->is_output_paused_ = false;
            wq__wake_all(&pty->slave_wait_);
            wq__wake_all(&pty->master_wait_);
        }
        spin_unlock_irqrestore(&pty->lock__, flags);
        return 0;
    case TCSETS:
    case TCSETSW:
        if (!arg)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_fault;
        }
        if (node->is_pty_ == 2)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            int bg_rc = pty__check_bg_tcset(pty);
            if (bg_rc < 0)
                return bg_rc;
            spin_lock_irqsave(&pty->lock__, &flags);
        }
        pty->term_ = *(struct termios *)arg;
        if ((pty->term_.c_iflag & IXON) == 0 && pty->is_output_paused_)
        {
            pty->is_output_paused_ = false;
            wq__wake_all(&pty->slave_wait_);
            wq__wake_all(&pty->master_wait_);
        }
        spin_unlock_irqrestore(&pty->lock__, flags);
        return 0;
    case TCXONC:
    {
        if (node->is_pty_ == 2)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            int bg_rc = pty__check_bg_tcset(pty);
            if (bg_rc < 0)
                return bg_rc;
            spin_lock_irqsave(&pty->lock__, &flags);
        }
        int act = (int)(u64)arg;
        if (act == 0)
            pty->is_output_paused_ = true;
        else if (act == 1)
        {
            pty->is_output_paused_ = false;
            wq__wake_all(&pty->slave_wait_);
            wq__wake_all(&pty->master_wait_);
        }
        spin_unlock_irqrestore(&pty->lock__, flags);
        return 0;
    }
    case TCFLSH:
    {
        if (node->is_pty_ == 2)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            int bg_rc = pty__check_bg_tcset(pty);
            if (bg_rc < 0)
                return bg_rc;
            spin_lock_irqsave(&pty->lock__, &flags);
        }
        int sel = (int)(u64)arg;
        if (sel == TCIFLUSH || sel == TCIOFLUSH)
        {
            pty->m2s_head_ = 0;
            pty->m2s_tail_ = 0;
            wq__wake_all(&pty->master_wait_);
        }
        if (sel == TCOFLUSH || sel == TCIOFLUSH)
        {
            pty->s2m_head_ = 0;
            pty->s2m_tail_ = 0;
            wq__wake_all(&pty->slave_wait_);
        }
        spin_unlock_irqrestore(&pty->lock__, flags);
        return 0;
    }
    case TIOCSCTTY:
        if (node->is_pty_ == 2 && cur_task)
        {
            if (cur_task->is_ring3_ && cur_task->euid_ != 0 && cur_task->sid_ != cur_task->pid_)
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return -err_perm;
            }
            cur_task->ctty_pty_id_ = pty->id_;
            pty->sid_ = (cur_task->sid_ > 0) ? cur_task->sid_ : cur_task->pid_;
            pty->fg_pid_ = (cur_task->pgid_ > 1) ? cur_task->pgid_ : cur_task->pid_;
        }
        spin_unlock_irqrestore(&pty->lock__, flags);
        return 0;
    case TIOCSPGRP:
    {
        if (!arg)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_fault;
        }
        int target_pgid = *(int *)arg;
        spin_unlock_irqrestore(&pty->lock__, flags);
        if (target_pgid <= 1)
            return -err_inval;
        if (node->is_pty_ == 2)
        {
            int bg_rc = pty__check_bg_tcset(pty);
            if (bg_rc < 0)
                return bg_rc;
        }
        if (!is_task_pgrp_settable(cur_task, target_pgid))
            return -err_perm;
        spin_lock_irqsave(&pty->lock__, &flags);
        pty->fg_pid_ = target_pgid;
        if (pty->sid_ <= 1 && cur_task && cur_task->sid_ > 1)
            pty->sid_ = cur_task->sid_;
        spin_unlock_irqrestore(&pty->lock__, flags);
        return 0;
    }
    case TIOCGPGRP:
        if (!arg)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_fault;
        }
        *(int *)arg = pty->fg_pid_;
        spin_unlock_irqrestore(&pty->lock__, flags);
        return 0;
    case FIONREAD:
        if (!arg)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_fault;
        }
        *(int *)arg = (node->is_pty_ == 1) ? pty__ring_cnt(pty->s2m_head_, pty->s2m_tail_) : pty__ring_cnt(pty->m2s_head_, pty->m2s_tail_);
        spin_unlock_irqrestore(&pty->lock__, flags);
        return 0;
    case FIONBIO:
        if (!arg)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_fault;
        }
        if (*(int *)arg)
            node->flags_ |= O_NONBLOCK;
        else
            node->flags_ &= ~O_NONBLOCK;
        spin_unlock_irqrestore(&pty->lock__, flags);
        return 0;
    case TIOCGPTN:
        if (!arg)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_fault;
        }
        *(unsigned int *)arg = (unsigned int)pty->id_;
        spin_unlock_irqrestore(&pty->lock__, flags);
        return 0;
    case TIOCSPTLCK:
        if (node->is_pty_ != 1)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_notty;
        }
        if (!arg)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_fault;
        }
        pty->is_locked_ = (*(const int *)arg != 0);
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
    while (pty__ring_cnt(pty->s2m_head_, pty->s2m_tail_) == 0 || pty->is_output_paused_)
    {
        bool is_hup = pty->has_slave_opened_ && (pty->slave_refs_ <= 0);
        if (is_hup)
        {
            if (pty__ring_cnt(pty->s2m_head_, pty->s2m_tail_) > 0)
                break;
            spin_unlock_irqrestore(&pty->lock__, flags);
            return 0;
        }
        if (node->flags_ & O_NONBLOCK)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_again;
        }
        if (cur_task && task__pending_unblocked(cur_task))
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_intr;
        }
        wq__sleep_unlock(&pty->master_wait_, &pty->lock__, &flags);
        if (cur_task && cur_task->state_ == _task_dead)
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_perm;
        }
        if (cur_task && task__pending_unblocked(cur_task))
        {
            spin_unlock_irqrestore(&pty->lock__, flags);
            return -err_intr;
        }
    }
    int avail = pty__ring_cnt(pty->s2m_head_, pty->s2m_tail_);
    u32 cnt = ((u32)avail < sz) ? (u32)avail : sz;
    if (cnt > 0)
    {
        u32 first = (u32)(PTY_BUFFER_SIZE - pty->s2m_head_);
        if (first > cnt)
            first = cnt;
        memcpy(buf, pty->s2m_buf_ + pty->s2m_head_, (usize)first);
        u32 second = cnt - first;
        if (second > 0)
            memcpy(buf + first, pty->s2m_buf_, (usize)second);
        pty->s2m_head_ = (pty->s2m_head_ + (int)cnt) % PTY_BUFFER_SIZE;
        wq__wake_all(&pty->slave_wait_);
    }
    spin_unlock_irqrestore(&pty->lock__, flags);
    if (cnt > 0)
        poll__notify();
    return (int)cnt;
}
static void pty__echo_bs(struct pty_pair *pty)
{
    if ((pty->term_.c_lflag & (ECHO | ECHOE)) == (ECHO | ECHOE) &&
        pty__ring_free(pty->s2m_head_, pty->s2m_tail_) >= 3)
    {
        pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\b');
        pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, ' ');
        pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\b');
    }
}
static int pty__master_write(struct vfs_node *node, u64 off, u32 sz, const u8 *buf)
{
    (void)off;
    if (!node || !node->ptr_ || !buf || sz == 0)
        return 0;
    struct pty_pair *pty = (struct pty_pair *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&pty->lock__, &flags);
    if (pty->has_slave_opened_ && pty->slave_refs_ <= 0)
    {
        spin_unlock_irqrestore(&pty->lock__, flags);
        return -err_io;
    }
    u32 written = 0;
    for (u32 i = 0; i < sz; i++)
    {
        u8 c = buf[i];
        if ((pty->term_.c_iflag & IGNCR) && c == '\r')
        {
            written++;
            continue;
        }
        if ((pty->term_.c_iflag & ICRNL) && c == '\r')
            c = '\n';
        else if ((pty->term_.c_iflag & INLCR) && c == '\n')
            c = '\r';
        bool is_canon = (pty->term_.c_lflag & ICANON) != 0;
        u8 intr_ch = pty->term_.c_cc[VINTR];
        u8 quit_ch = pty->term_.c_cc[VQUIT];
        u8 susp_ch = pty->term_.c_cc[VSUSP];
        u8 erase_ch = pty->term_.c_cc[VERASE];
        u8 kill_ch = pty->term_.c_cc[VKILL];
        u8 eof_ch = pty->term_.c_cc[VEOF];
        u8 werase_ch = pty->term_.c_cc[VWERASE];
        int pty_sig = 0;
        char sig_echo_ch = 0;
        if ((pty->term_.c_lflag & ISIG) && c != 0)
        {
            if (intr_ch && c == intr_ch)
            {
                pty_sig = 2;
                sig_echo_ch = 'C';
            }
            else if (quit_ch && c == quit_ch)
            {
                pty_sig = 3;
                sig_echo_ch = '\\';
            }
            else if (susp_ch && c == susp_ch)
            {
                pty_sig = 20;
                sig_echo_ch = 'Z';
            }
        }
        if ((pty->term_.c_iflag & IXON) != 0 && c != 0)
        {
            u8 vstop = pty->term_.c_cc[VSTOP];
            u8 vstart = pty->term_.c_cc[VSTART];
            if (vstop && c == vstop)
            {
                pty->is_output_paused_ = true;
                written++;
                continue;
            }
            if (vstart && c == vstart)
            {
                pty->is_output_paused_ = false;
                wq__wake_all(&pty->slave_wait_);
                wq__wake_all(&pty->master_wait_);
                written++;
                continue;
            }
        }
        if (pty_sig != 0)
        {
            int target_pid = pty->fg_pid_;
            if ((pty->term_.c_lflag & NOFLSH) == 0)
            {
                pty->m2s_head_ = 0;
                pty->m2s_tail_ = 0;
            }
            if (pty->term_.c_lflag & ECHO)
            {
                pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '^');
                pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, (u8)sig_echo_ch);
                if ((pty->term_.c_oflag & (OPOST | ONLCR)) == (OPOST | ONLCR))
                    pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\r');
                pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\n');
            }
            if (target_pid > 0)
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                if (task__send_sig_pgrp(target_pid, pty_sig) < 0)
                    task__send_sig_pid(target_pid, pty_sig);
                spin_lock_irqsave(&pty->lock__, &flags);
            }
            else
            {
                pty->m2s_head_ = pty->m2s_tail_;
                pty__m2s_push(pty, is_canon ? '\n' : c, false);
            }
            wq__wake_all(&pty->slave_wait_);
            wq__wake_all(&pty->master_wait_);
            written++;
            continue;
        }
        if (is_canon && (c == 0x7F || c == '\b' || (erase_ch && c == erase_ch)))
        {
            if (pty->m2s_tail_ != pty->m2s_head_)
            {
                int prev = (pty->m2s_tail_ + PTY_BUFFER_SIZE - 1) % PTY_BUFFER_SIZE;
                if (pty->m2s_eof_[prev] == 0 && pty->m2s_buf_[prev] != '\n')
                {
                    pty->m2s_tail_ = prev;
                    pty__echo_bs(pty);
                }
            }
            written++;
            continue;
        }
        if (is_canon && ((kill_ch && c == kill_ch) || c == 0x15))
        {
            while (pty->m2s_tail_ != pty->m2s_head_)
            {
                int prev = (pty->m2s_tail_ + PTY_BUFFER_SIZE - 1) % PTY_BUFFER_SIZE;
                if (pty->m2s_eof_[prev] != 0 || pty->m2s_buf_[prev] == '\n')
                    break;
                pty->m2s_tail_ = prev;
                pty__echo_bs(pty);
            }
            written++;
            continue;
        }
        if (is_canon && ((werase_ch && c == werase_ch) || c == 0x17))
        {
            while (pty->m2s_tail_ != pty->m2s_head_)
            {
                int prev = (pty->m2s_tail_ + PTY_BUFFER_SIZE - 1) % PTY_BUFFER_SIZE;
                u8 pc = pty->m2s_buf_[prev];
                if (pty->m2s_eof_[prev] != 0 || pc == '\n' || (pc != ' ' && pc != '\t'))
                    break;
                pty->m2s_tail_ = prev;
                pty__echo_bs(pty);
            }
            while (pty->m2s_tail_ != pty->m2s_head_)
            {
                int prev = (pty->m2s_tail_ + PTY_BUFFER_SIZE - 1) % PTY_BUFFER_SIZE;
                u8 pc = pty->m2s_buf_[prev];
                if (pty->m2s_eof_[prev] != 0 || pc == '\n' || pc == ' ' || pc == '\t')
                    break;
                pty->m2s_tail_ = prev;
                pty__echo_bs(pty);
            }
            written++;
            continue;
        }
        if (is_canon && eof_ch && c == eof_ch)
        {
            if (pty__m2s_push(pty, 0, true))
            {
                wq__wake_all(&pty->slave_wait_);
                written++;
            }
            continue;
        }
        while (pty__ring_free(pty->m2s_head_, pty->m2s_tail_) < 1)
        {
            if (pty->has_slave_opened_ && pty->slave_refs_ <= 0)
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return written > 0 ? (int)written : -err_io;
            }
            if (node->flags_ & O_NONBLOCK)
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return written > 0 ? (int)written : -err_again;
            }
            if (written > 0 && (!is_canon || pty__m2s_has_ready(pty)))
                wq__wake_all(&pty->slave_wait_);
            wq__sleep_unlock(&pty->master_wait_, &pty->lock__, &flags);
            if (cur_task && task__pending_unblocked(cur_task))
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return written > 0 ? (int)written : -err_intr;
            }
        }
        if (!pty__m2s_push(pty, c, false))
            break;
        if (pty->term_.c_lflag & ECHO)
        {
            if (c == '\n')
            {
                if ((pty->term_.c_oflag & (OPOST | ONLCR)) == (OPOST | ONLCR))
                {
                    if (pty__ring_free(pty->s2m_head_, pty->s2m_tail_) >= 2)
                    {
                        pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\r');
                        pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\n');
                    }
                }
                else
                {
                    pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\n');
                }
            }
            else if (c >= 32 || c == '\t')
            {
                pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, c);
            }
        }
        else if (is_canon && c == '\n' && (pty->term_.c_lflag & ECHONL))
        {
            if ((pty->term_.c_oflag & (OPOST | ONLCR)) == (OPOST | ONLCR))
            {
                if (pty__ring_free(pty->s2m_head_, pty->s2m_tail_) >= 2)
                {
                    pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\r');
                    pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\n');
                }
            }
            else
            {
                pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\n');
            }
        }
        written++;
    }
    if (written > 0)
    {
        if (!(pty->term_.c_lflag & ICANON) || pty__m2s_has_ready(pty))
            wq__wake_all(&pty->slave_wait_);
        if (pty__ring_cnt(pty->s2m_head_, pty->s2m_tail_) > 0 && !pty->is_output_paused_)
            wq__wake_all(&pty->master_wait_);
    }
    spin_unlock_irqrestore(&pty->lock__, flags);
    if (written > 0)
    {
        poll__notify();
        tin_wait__pulse(0);
    }
    return (int)written;
}
static void pty__master_close(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return;
    struct pty_pair *pty = (struct pty_pair *)node->ptr_;
    irq_flags_t tflags;
    spin_lock_irqsave(&pty_tbl_lock__, &tflags);
    irq_flags_t flags;
    spin_lock_irqsave(&pty->lock__, &flags);
    int hup_pgrp = 0;
    if (pty->master_refs_ > 0)
        pty->master_refs_--;
    if (pty->master_refs_ == 0 && pty->fg_pid_ > 1)
        hup_pgrp = pty->fg_pid_;
    wq__wake_all(&pty->slave_wait_);
    if (pty->master_refs_ <= 0 && pty->slave_refs_ <= 0)
        pty->is_used_ = false;
    spin_unlock_irqrestore(&pty->lock__, flags);
    spin_unlock_irqrestore(&pty_tbl_lock__, tflags);
    poll__notify();
    tin_wait__pulse(0);
    if (hup_pgrp > 1)
    {
        if (task__send_sig_pgrp(hup_pgrp, 1) < 0)
            task__send_sig_pid(hup_pgrp, 1);
        if (task__send_sig_pgrp(hup_pgrp, 18) < 0)
            task__send_sig_pid(hup_pgrp, 18);
    }
}
static int pty__slave_read(struct vfs_node *node, u64 off, u32 sz, u8 *buf)
{
    (void)off;
    if (!node || !node->ptr_ || !buf || sz == 0)
        return 0;
    struct pty_pair *pty = (struct pty_pair *)node->ptr_;
    int bg_rc = pty__check_bg_read(pty);
    if (bg_rc < 0)
        return bg_rc;
    irq_flags_t flags;
    spin_lock_irqsave(&pty->lock__, &flags);
    if (pty->term_.c_lflag & ICANON)
    {
        while (!pty__m2s_has_ready(pty))
        {
            if (pty->master_refs_ <= 0)
                break;
            if (node->flags_ & O_NONBLOCK)
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return -err_again;
            }
            if (cur_task && task__pending_unblocked(cur_task))
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return -err_intr;
            }
            wq__sleep_unlock(&pty->slave_wait_, &pty->lock__, &flags);
            if (cur_task && cur_task->state_ == _task_dead)
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return -err_perm;
            }
            if (cur_task && task__pending_unblocked(cur_task))
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return -err_intr;
            }
        }
        u32 cnt = 0;
        while (cnt < sz)
        {
            u8 c = 0;
            bool is_eof = false;
            if (!pty__m2s_pop(pty, &c, &is_eof))
                break;
            if (is_eof)
                break;
            buf[cnt++] = c;
            if (c == '\n')
                break;
        }
        if (cnt > 0 && pty->m2s_head_ != pty->m2s_tail_ && pty->m2s_eof_[pty->m2s_head_] != 0)
        {
            u8 dummy_c = 0;
            bool is_dummy_eof = false;
            pty__m2s_pop(pty, &dummy_c, &is_dummy_eof);
        }
        wq__wake_all(&pty->master_wait_);
        spin_unlock_irqrestore(&pty->lock__, flags);
        poll__notify();
        return (int)cnt;
    }
    int vmin = pty->term_.c_cc[VMIN];
    int vtime = pty->term_.c_cc[VTIME];
    if (vmin == 0 && vtime == 0)
    {
        if (pty__ring_cnt(pty->m2s_head_, pty->m2s_tail_) == 0)
        {
            bool eof = (pty->master_refs_ <= 0);
            spin_unlock_irqrestore(&pty->lock__, flags);
            if (eof)
                return 0;
            return (node->flags_ & O_NONBLOCK) ? -err_again : 0;
        }
    }
    else if (vmin == 0 && vtime > 0)
    {
        extern volatile u64 timer_ticks__;
        u64 timeout_ticks = (u64)vtime * 25ULL;
        u64 start_tick = timer_ticks__;
        while (pty__ring_cnt(pty->m2s_head_, pty->m2s_tail_) == 0)
        {
            if (pty->master_refs_ <= 0 || (timer_ticks__ - start_tick >= timeout_ticks))
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return 0;
            }
            if (node->flags_ & O_NONBLOCK)
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return -err_again;
            }
            if (cur_task && task__pending_unblocked(cur_task))
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return -err_intr;
            }
            spin_unlock_irqrestore(&pty->lock__, flags);
            task__sleep(4);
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
            if (pty->master_refs_ <= 0)
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return 0;
            }
            if (node->flags_ & O_NONBLOCK)
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return -err_again;
            }
            if (cur_task && task__pending_unblocked(cur_task))
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return -err_intr;
            }
            wq__sleep_unlock(&pty->slave_wait_, &pty->lock__, &flags);
            if (cur_task && cur_task->state_ == _task_dead)
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return -err_perm;
            }
            if (cur_task && task__pending_unblocked(cur_task))
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                return -err_intr;
            }
        }
    }
    u32 cnt = 0;
    while (cnt < sz)
    {
        u8 c = 0;
        bool is_eof = false;
        if (!pty__m2s_pop(pty, &c, &is_eof))
            break;
        if (is_eof)
            continue;
        buf[cnt++] = c;
    }
    if (cnt > 0)
        wq__wake_all(&pty->master_wait_);
    spin_unlock_irqrestore(&pty->lock__, flags);
    if (cnt > 0)
        poll__notify();
    return (int)cnt;
}
static int pty__slave_write(struct vfs_node *node, u64 off, u32 sz, const u8 *buf)
{
    (void)off;
    if (!node || !node->ptr_ || !buf || sz == 0)
        return 0;
    struct pty_pair *pty = (struct pty_pair *)node->ptr_;
    int bg_rc = pty__check_bg_write(pty);
    if (bg_rc < 0)
        return bg_rc;
    irq_flags_t flags;
    spin_lock_irqsave(&pty->lock__, &flags);
    if (pty->master_refs_ <= 0)
    {
        spin_unlock_irqrestore(&pty->lock__, flags);
        return -err_io;
    }
    u32 written = 0;
    bool has_onlcr = ((pty->term_.c_oflag & (OPOST | ONLCR)) == (OPOST | ONLCR));
    if (!has_onlcr)
    {
        while (written < sz)
        {
            if (pty->master_refs_ <= 0)
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                if (written > 0)
                {
                    poll__notify();
                    tin_wait__pulse(0);
                }
                return written > 0 ? (int)written : -err_io;
            }
            int free_sp = pty__ring_free(pty->s2m_head_, pty->s2m_tail_);
            if (free_sp <= 0)
            {
                if (node->flags_ & O_NONBLOCK)
                {
                    spin_unlock_irqrestore(&pty->lock__, flags);
                    if (written > 0)
                    {
                        poll__notify();
                        tin_wait__pulse(0);
                    }
                    return written > 0 ? (int)written : -err_again;
                }
                wq__wake_all(&pty->master_wait_);
                wq__sleep_unlock(&pty->slave_wait_, &pty->lock__, &flags);
                if (cur_task && task__pending_unblocked(cur_task))
                {
                    spin_unlock_irqrestore(&pty->lock__, flags);
                    return written > 0 ? (int)written : -err_intr;
                }
                continue;
            }
            u32 take = sz - written;
            if (take > (u32)free_sp)
                take = (u32)free_sp;
            u32 first = (u32)(PTY_BUFFER_SIZE - pty->s2m_tail_);
            if (first > take)
                first = take;
            memcpy(pty->s2m_buf_ + pty->s2m_tail_, buf + written, (usize)first);
            u32 second = take - first;
            if (second > 0)
                memcpy(pty->s2m_buf_, buf + written + first, (usize)second);
            pty->s2m_tail_ = (pty->s2m_tail_ + (int)take) % PTY_BUFFER_SIZE;
            written += take;
        }
    }
    else
    {
        for (u32 i = 0; i < sz; i++)
        {
            if (pty->master_refs_ <= 0)
            {
                spin_unlock_irqrestore(&pty->lock__, flags);
                if (written > 0)
                {
                    poll__notify();
                    tin_wait__pulse(0);
                }
                return written > 0 ? (int)written : -err_io;
            }
            u8 c = buf[i];
            bool do_onlcr = (c == '\n');
            int need = do_onlcr ? 2 : 1;
            while (pty__ring_free(pty->s2m_head_, pty->s2m_tail_) < need)
            {
                if (pty->master_refs_ <= 0)
                {
                    spin_unlock_irqrestore(&pty->lock__, flags);
                    return written > 0 ? (int)written : -err_io;
                }
                if (node->flags_ & O_NONBLOCK)
                {
                    spin_unlock_irqrestore(&pty->lock__, flags);
                    return written > 0 ? (int)written : -err_again;
                }
                wq__wake_all(&pty->master_wait_);
                wq__sleep_unlock(&pty->slave_wait_, &pty->lock__, &flags);
                if (cur_task && task__pending_unblocked(cur_task))
                {
                    spin_unlock_irqrestore(&pty->lock__, flags);
                    return written > 0 ? (int)written : -err_intr;
                }
            }
            if (do_onlcr)
                pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, '\r');
            if (!pty__ring_push(pty->s2m_buf_, &pty->s2m_tail_, pty->s2m_head_, c))
                break;
            written++;
        }
    }
    if (written > 0)
        wq__wake_all(&pty->master_wait_);
    spin_unlock_irqrestore(&pty->lock__, flags);
    if (written > 0)
    {
        poll__notify();
        tin_wait__pulse(0);
    }
    return (int)written;
}
static void pty__slave_close(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return;
    struct pty_pair *pty = (struct pty_pair *)node->ptr_;
    irq_flags_t tflags;
    spin_lock_irqsave(&pty_tbl_lock__, &tflags);
    irq_flags_t flags;
    spin_lock_irqsave(&pty->lock__, &flags);
    if (pty->slave_refs_ > 0)
        pty->slave_refs_--;
    wq__wake_all(&pty->master_wait_);
    if (pty->master_refs_ <= 0 && pty->slave_refs_ <= 0)
        pty->is_used_ = false;
    spin_unlock_irqrestore(&pty->lock__, flags);
    spin_unlock_irqrestore(&pty_tbl_lock__, tflags);
    poll__notify();
    tin_wait__pulse(0);
}
static struct pty_pair *pty__alloc_slot(int init_slave_refs, bool is_locked)
{
    if (!ptys__)
        pty__init();
    if (!ptys__)
        return 0;
    irq_flags_t flags;
    spin_lock_irqsave(&pty_tbl_lock__, &flags);
    int slot = -1;
    for (int i = 0; i < MAX_PTYS; i++)
    {
        if (!ptys__[i].is_used_)
        {
            slot = i;
            break;
        }
    }
    if (slot == -1)
    {
        spin_unlock_irqrestore(&pty_tbl_lock__, flags);
        return 0;
    }
    struct pty_pair *pty = &ptys__[slot];
    memset(pty, 0, sizeof(struct pty_pair));
    pty->is_used_ = true;
    pty->id_ = slot;
    pty->master_refs_ = 1;
    pty->slave_refs_ = init_slave_refs;
    pty->has_slave_opened_ = (init_slave_refs > 0);
    pty->is_locked_ = is_locked;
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
    pty->term_.c_cc[VSTART] = 17;
    pty->term_.c_cc[VSTOP] = 19;
    pty->term_.c_cc[VWERASE] = 23;
    pty->term_.c_cc[VSUSP] = 26;
    pty->term_.c_cc[VLNEXT] = 22;
    spin_unlock_irqrestore(&pty_tbl_lock__, flags);
    return pty;
}
static void pty__abort_slot(struct pty_pair *pty)
{
    irq_flags_t flags;
    spin_lock_irqsave(&pty_tbl_lock__, &flags);
    pty->master_refs_ = 0;
    pty->slave_refs_ = 0;
    pty->is_used_ = false;
    spin_unlock_irqrestore(&pty_tbl_lock__, flags);
}
static struct vfs_node *pty__mk_master_node(struct pty_pair *pty)
{
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node)
        return 0;
    memset(node, 0, sizeof(struct vfs_node));
    strcpy(node->name_, "ptm");
    node->flags_ = O_RDWR;
    node->mode_ = 0020666;
    node->read_ = pty__master_read;
    node->write_ = pty__master_write;
    node->close_ = pty__master_close;
    node->ioctl_ = pty__ioctl;
    node->is_pty_ = 1;
    node->refcount_ = 1;
    node->ptr_ = pty;
    return node;
}
int pty__alloc_ptmx(struct vfs_node **out_master_node)
{
    if (!out_master_node)
        return -err_inval;
    struct pty_pair *pty = pty__alloc_slot(0, true);
    if (!pty)
        return -err_nospc;
    struct vfs_node *master_node = pty__mk_master_node(pty);
    if (!master_node)
    {
        pty__abort_slot(pty);
        return -err_nomem;
    }
    *out_master_node = master_node;
    return 0;
}
bool is_pty_active(int id)
{
    if (!ptys__ || id < 0 || id >= MAX_PTYS)
        return false;
    irq_flags_t flags;
    spin_lock_irqsave(&pty_tbl_lock__, &flags);
    bool active = ptys__[id].is_used_ && (ptys__[id].slave_refs_ > 0 || ptys__[id].master_refs_ > 0);
    spin_unlock_irqrestore(&pty_tbl_lock__, flags);
    return active;
}
bool is_pty_slave_unlocked(int id)
{
    if (!ptys__ || id < 0 || id >= MAX_PTYS)
        return false;
    irq_flags_t flags;
    spin_lock_irqsave(&pty_tbl_lock__, &flags);
    bool ok = ptys__[id].is_used_ && !ptys__[id].is_locked_ && (ptys__[id].master_refs_ > 0 || ptys__[id].slave_refs_ > 0);
    spin_unlock_irqrestore(&pty_tbl_lock__, flags);
    return ok;
}
struct pty_pair *pty__fetch_by_id(int id)
{
    if (!ptys__ || id < 0 || id >= MAX_PTYS)
        return 0;
    return ptys__[id].is_used_ ? &ptys__[id] : 0;
}
struct vfs_node *mk_pty_slave_node(int id)
{
    if (!ptys__ || id < 0 || id >= MAX_PTYS)
        return 0;
    struct vfs_node *slave_node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!slave_node)
        return 0;
    irq_flags_t tflags;
    spin_lock_irqsave(&pty_tbl_lock__, &tflags);
    struct pty_pair *pty = &ptys__[id];
    irq_flags_t pflags;
    spin_lock_irqsave(&pty->lock__, &pflags);
    if (!pty->is_used_ || pty->is_locked_ || (pty->slave_refs_ <= 0 && pty->master_refs_ <= 0) || (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 && (u32)cur_task->euid_ != pty->owner_uid_))
    {
        spin_unlock_irqrestore(&pty->lock__, pflags);
        spin_unlock_irqrestore(&pty_tbl_lock__, tflags);
        mfree_kern(slave_node);
        return 0;
    }
    pty->slave_refs_++;
    pty->has_slave_opened_ = true;
    spin_unlock_irqrestore(&pty->lock__, pflags);
    spin_unlock_irqrestore(&pty_tbl_lock__, tflags);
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
        bool is_hup = pty->has_slave_opened_ && (pty->slave_refs_ <= 0);
        if ((events & 0x0001) && !pty->is_output_paused_ && pty__ring_cnt(pty->s2m_head_, pty->s2m_tail_) > 0)
            rev |= 0x0001;
        if ((events & 0x0004) && !is_hup && pty__ring_cnt(pty->m2s_head_, pty->m2s_tail_) < (PTY_BUFFER_SIZE - 1))
            rev |= 0x0004;
        if (is_hup)
        {
            rev |= 0x0010;
            if (events & 0x0001)
                rev |= 0x0001;
        }
    }
    else if (node->is_pty_ == 2)
    {
        bool avail = (pty->term_.c_lflag & ICANON) ? pty__m2s_has_ready(pty) : (pty__ring_cnt(pty->m2s_head_, pty->m2s_tail_) > 0);
        if ((events & 0x0001) && avail)
            rev |= 0x0001;
        if ((events & 0x0004) && pty->master_refs_ > 0 && pty__ring_cnt(pty->s2m_head_, pty->s2m_tail_) < (PTY_BUFFER_SIZE - 1))
            rev |= 0x0004;
        if (pty->master_refs_ <= 0)
        {
            rev |= 0x0010;
            if (events & 0x0001)
                rev |= 0x0001;
        }
    }
    spin_unlock_irqrestore(&pty->lock__, flags);
    return rev;
}

// end