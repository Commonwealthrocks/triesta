// sock_unix.c
// last updated: 23/12/2026
#include "sock_internal.h"
#include "mm/heap.h"
#include "dlib/string.h"
#include "security/sandbox.h"
static smp_spinlock_t unix_reg_lock__ = SMP_SPINLOCK_INIT;
static struct unix_listener *unix_listeners__ = 0;
static void unix__rel_listener(struct unix_listener *ul)
{
    if (!ul)
        return;
    if (__sync_sub_and_fetch(&ul->refcount_, 1) <= 0)
    {
        if (ul->marker_node_)
            vfs__rel_node(ul->marker_node_);
        mfree_kern(ul);
    }
}
static int unix__norm_sun_path(const char *sun_path, usize path_len, char *out_safe, int out_cap)
{
    if (!sun_path || path_len == 0 || !out_safe || out_cap < 4)
        return -err_inval;
    char raw[112];
    usize n = path_len;
    if (n > 108)
        n = 108;
    usize len = 0;
    while (len < n && sun_path[len] != '\0')
    {
        raw[len] = sun_path[len];
        len++;
    }
    raw[len] = '\0';
    if (len == 0)
        return -err_inval;
    vfs__norm_task_path(raw, vfs__fetch_cur_cwd(), out_safe, out_cap);
    if (out_safe[0] == '\0')
        return -err_inval;
    return 0;
}
// locked: caller must hold pair->lock__ ->
int unix__buf_used__(const struct unix_buf *b)
{
    int u = b->tail_ - b->head_;
    if (u < 0)
        u += UNIX_SOCK_BUF_SIZE;
    return u;
}
static int fetch_buf_free(const struct unix_buf *b)
{
    return (UNIX_SOCK_BUF_SIZE - 1) - unix__buf_used__(b);
}
static bool has_fd_queue_space(const struct unix_buf *b)
{
    return ((b->fd_tail_ + 1) % UNIX_MAX_FD_MSGS) != b->fd_head_;
}
void sock__rel_fd_batch(struct vfs_node **nodes, int count)
{
    for (int i = 0; i < count; i++)
    {
        if (nodes[i])
            vfs__rel_node(nodes[i]);
    }
}
int unix__read(struct krnl_socket *ks, u8 *out_buf, int count, bool is_nonblock, bool is_peek, struct vfs_node **out_nodes, int max_nodes, int *out_count, bool *out_ctrunc)
{
    irq_flags_t kflags;
    spin_lock_irqsave(&ks->lock__, &kflags);
    struct unix_pair *pair = ks->unix_pair_;
    int side = ks->unix_side_;
    spin_unlock_irqrestore(&ks->lock__, kflags);
    if (!pair)
        return -err_notconn;
    if (out_count)
        *out_count = 0;
    if (out_ctrunc)
        *out_ctrunc = false;
    int other = 1 - side;
    struct vfs_node *discard[UNIX_MAX_PASS_FDS];
    int discard_cnt = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&pair->lock__, &flags);
    while (1)
    {
        struct unix_buf *rb = &pair->end_[side];
        struct unix_buf *peer = &pair->end_[other];
        bool is_peer_closed = !(pair->open_mask_ & (1 << other));
        if (rb->is_shut_rd_)
        {
            spin_unlock_irqrestore(&pair->lock__, flags);
            return 0;
        }
        if (rb->head_ != rb->tail_)
        {
            int limit = count;
            bool should_pop_fds = false;
            if (rb->fd_head_ != rb->fd_tail_)
            {
                struct unix_fd_msg *m0 = &rb->fd_msgs_[rb->fd_head_];
                if (rb->rd_seq_ < m0->byte_pos_)
                {
                    u64 before = m0->byte_pos_ - rb->rd_seq_;
                    if (before < (u64)limit)
                        limit = (int)before;
                }
                else
                {
                    should_pop_fds = true;
                    int nxt = (rb->fd_head_ + 1) % UNIX_MAX_FD_MSGS;
                    if (nxt != rb->fd_tail_)
                    {
                        struct unix_fd_msg *m1 = &rb->fd_msgs_[nxt];
                        if (m1->byte_pos_ > rb->rd_seq_)
                        {
                            u64 span = m1->byte_pos_ - rb->rd_seq_;
                            if (span < (u64)limit)
                                limit = (int)span;
                        }
                    }
                }
            }
            int avail = unix__buf_used__(rb);
            int copied = (avail < limit) ? avail : limit;
            int first = UNIX_SOCK_BUF_SIZE - rb->head_;
            if (first > copied)
                first = copied;
            if (first > 0)
                memcpy(out_buf, rb->data_ + rb->head_, (usize)first);
            int second = copied - first;
            if (second > 0)
                memcpy(out_buf + first, rb->data_, (usize)second);
            int pos = (rb->head_ + copied) % UNIX_SOCK_BUF_SIZE;
            if (!is_peek)
            {
                rb->head_ = pos;
                rb->rd_seq_ += (u64)copied;
                if (should_pop_fds && rb->fd_head_ != rb->fd_tail_)
                {
                    struct unix_fd_msg *m = &rb->fd_msgs_[rb->fd_head_];
                    int keep = 0;
                    for (int i = 0; i < m->count_; i++)
                    {
                        if (out_nodes && keep < max_nodes)
                            out_nodes[keep++] = m->nodes_[i];
                        else
                        {
                            if (out_ctrunc)
                                *out_ctrunc = true;
                            if (discard_cnt < UNIX_MAX_PASS_FDS)
                                discard[discard_cnt++] = m->nodes_[i];
                        }
                        m->nodes_[i] = 0;
                    }
                    m->count_ = 0;
                    m->byte_pos_ = 0;
                    rb->fd_head_ = (rb->fd_head_ + 1) % UNIX_MAX_FD_MSGS;
                    if (out_count)
                        *out_count = keep;
                }
                wq__wake_all(&pair->wq_);
                spin_unlock_irqrestore(&pair->lock__, flags);
                poll__notify();
                sock__rel_fd_batch(discard, discard_cnt);
                return copied;
            }
            else if (should_pop_fds && rb->fd_head_ != rb->fd_tail_)
            {
                struct unix_fd_msg *m = &rb->fd_msgs_[rb->fd_head_];
                int keep = 0;
                for (int i = 0; i < m->count_; i++)
                {
                    if (out_nodes && keep < max_nodes && m->nodes_[i])
                    {
                        __sync_add_and_fetch(&m->nodes_[i]->refcount_, 1);
                        out_nodes[keep++] = m->nodes_[i];
                    }
                    else if (out_ctrunc)
                    {
                        *out_ctrunc = true;
                    }
                }
                if (out_count)
                    *out_count = keep;
            }
            spin_unlock_irqrestore(&pair->lock__, flags);
            sock__rel_fd_batch(discard, discard_cnt);
            return copied;
        }
        if (is_peer_closed || peer->is_shut_wr_)
        {
            spin_unlock_irqrestore(&pair->lock__, flags);
            return 0;
        }
        if (is_nonblock)
        {
            spin_unlock_irqrestore(&pair->lock__, flags);
            return -err_again;
        }
        if (has_sock_signal())
        {
            spin_unlock_irqrestore(&pair->lock__, flags);
            return -err_intr;
        }
        wq__sleep_unlock(&pair->wq_, &pair->lock__, &flags);
    }
}
int unix__write(struct krnl_socket *ks, const u8 *buf, int count, bool is_nonblock, bool is_nosig, struct vfs_node **pass_nodes, int num_fds)
{
    irq_flags_t kflags;
    spin_lock_irqsave(&ks->lock__, &kflags);
    struct unix_pair *pair = ks->unix_pair_;
    int side = ks->unix_side_;
    spin_unlock_irqrestore(&ks->lock__, kflags);
    if (!pair)
        return -err_notconn;
    if (count == 0 && num_fds == 0)
        return 0;
    if (num_fds > 0 && count == 0)
        return -err_inval;
    for (int i = 0; i < num_fds; i++)
    {
        if (pass_nodes[i] && pass_nodes[i]->is_socket_ && pass_nodes[i]->ptr_)
        {
            struct krnl_socket *pks = (struct krnl_socket *)pass_nodes[i]->ptr_;
            if (pks->domain_ == KRNL_AF_UNIX)
                return -err_inval;
        }
    }
    int other = 1 - side;
    irq_flags_t flags;
    spin_lock_irqsave(&pair->lock__, &flags);
    while (1)
    {
        struct unix_buf *sb = &pair->end_[side];
        struct unix_buf *peer_rx = &pair->end_[other];
        bool is_peer_closed = !(pair->open_mask_ & (1 << other));
        if (sb->is_shut_wr_ || is_peer_closed || peer_rx->is_shut_rd_)
        {
            spin_unlock_irqrestore(&pair->lock__, flags);
            if (!is_nosig)
                sock__raise_sigpipe();
            return -err_pipe;
        }
        int free_sp = fetch_buf_free(peer_rx);
        bool is_fd_ok = (num_fds == 0) || has_fd_queue_space(peer_rx);
        if (free_sp > 0 && is_fd_ok)
        {
            u64 attach_pos = peer_rx->wr_seq_;
            int n = count < free_sp ? count : free_sp;
            int first = UNIX_SOCK_BUF_SIZE - peer_rx->tail_;
            if (first > n)
                first = n;
            if (first > 0)
                memcpy(peer_rx->data_ + peer_rx->tail_, buf, (usize)first);
            int second = n - first;
            if (second > 0)
                memcpy(peer_rx->data_, buf + first, (usize)second);
            peer_rx->tail_ = (peer_rx->tail_ + n) % UNIX_SOCK_BUF_SIZE;
            peer_rx->wr_seq_ += (u64)n;
            if (num_fds > 0)
            {
                struct unix_fd_msg *m = &peer_rx->fd_msgs_[peer_rx->fd_tail_];
                m->count_ = num_fds;
                m->byte_pos_ = attach_pos;
                for (int i = 0; i < num_fds; i++)
                {
                    __sync_add_and_fetch(&pass_nodes[i]->refcount_, 1);
                    m->nodes_[i] = pass_nodes[i];
                }
                peer_rx->fd_tail_ = (peer_rx->fd_tail_ + 1) % UNIX_MAX_FD_MSGS;
            }
            wq__wake_all(&pair->wq_);
            spin_unlock_irqrestore(&pair->lock__, flags);
            poll__notify();
            return n;
        }
        if (is_nonblock)
        {
            spin_unlock_irqrestore(&pair->lock__, flags);
            return -err_again;
        }
        if (has_sock_signal())
        {
            spin_unlock_irqrestore(&pair->lock__, flags);
            return -err_intr;
        }
        wq__sleep_unlock(&pair->wq_, &pair->lock__, &flags);
    }
}
static void unix__drop_pair_side(struct unix_pair *pair, int side)
{
    if (!pair)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&pair->lock__, &flags);
    pair->open_mask_ &= ~(1 << side);
    wq__wake_all(&pair->wq_);
    bool should_free_pair = (pair->open_mask_ == 0);
    spin_unlock_irqrestore(&pair->lock__, flags);
    poll__notify();
    if (should_free_pair)
    {
        for (int e = 0; e < 2; e++)
        {
            struct unix_buf *ub = &pair->end_[e];
            while (ub->fd_head_ != ub->fd_tail_)
            {
                struct unix_fd_msg *m = &ub->fd_msgs_[ub->fd_head_];
                sock__rel_fd_batch(m->nodes_, m->count_);
                ub->fd_head_ = (ub->fd_head_ + 1) % UNIX_MAX_FD_MSGS;
            }
        }
        mfree_kern(pair);
    }
}
void unix__close(struct krnl_socket *ks)
{
    irq_flags_t kflags;
    spin_lock_irqsave(&ks->lock__, &kflags);
    struct unix_listener *ul = ks->unix_listener_;
    ks->unix_listener_ = 0;
    struct unix_pair *pair = ks->unix_pair_;
    int side = ks->unix_side_;
    ks->unix_pair_ = 0;
    spin_unlock_irqrestore(&ks->lock__, kflags);
    if (ul)
    {
        irq_flags_t rflags;
        spin_lock_irqsave(&unix_reg_lock__, &rflags);
        struct unix_listener **pp = &unix_listeners__;
        while (*pp)
        {
            if (*pp == ul)
            {
                *pp = ul->next_;
                ul->next_ = 0;
                break;
            }
            pp = &(*pp)->next_;
        }
        spin_unlock_irqrestore(&unix_reg_lock__, rflags);
        struct unix_pair *orphans[UNIX_BACKLOG_MAX];
        int n_orphans = 0;
        irq_flags_t lflags;
        spin_lock_irqsave(&ul->lock__, &lflags);
        ul->is_closed_ = true;
        while (ul->q_cnt_ > 0 && n_orphans < UNIX_BACKLOG_MAX)
        {
            orphans[n_orphans++] = ul->queue_[ul->q_head_];
            ul->queue_[ul->q_head_] = 0;
            ul->q_head_ = (ul->q_head_ + 1) % UNIX_BACKLOG_MAX;
            ul->q_cnt_--;
        }
        wq__wake_all(&ul->accept_wq_);
        wq__wake_all(&ul->connect_wq_);
        spin_unlock_irqrestore(&ul->lock__, lflags);
        for (int i = 0; i < n_orphans; i++)
            unix__drop_pair_side(orphans[i], 0);
        unix__rel_listener(ul);
    }
    if (pair)
        unix__drop_pair_side(pair, side);
}
int unix__bind(struct krnl_socket *ks, const char *sun_path, usize path_len)
{
    if (!ks)
        return -err_inval;
    irq_flags_t kflags;
    spin_lock_irqsave(&ks->lock__, &kflags);
    bool is_busy = (ks->is_bound_ || ks->unix_pair_ || ks->unix_listener_);
    spin_unlock_irqrestore(&ks->lock__, kflags);
    if (is_busy)
        return -err_inval;
    char safe_path[256];
    int nrc = unix__norm_sun_path(sun_path, path_len, safe_path, sizeof(safe_path));
    if (nrc < 0)
        return nrc;
    int uerr = -err_acces;
    if (cur_task && !is_unveil_canon_ok(cur_task, safe_path, false, UNVEIL_CREATE | UNVEIL_WRITE, &uerr))
        return uerr;
    struct stat st;
    if (vfs__stat(safe_path, &st) == 0)
        return -err_addrinuse;
    struct vfs_node *marker = vfs__open_node_detached(safe_path, O_CREAT | O_EXCL | O_RDWR);
    if (!marker)
        return -err_acces;
    u32 smode = 0777U & ~(cur_task ? (cur_task->umask_ & 0777U) : 0022U);
    if (marker->fchmod_)
        (void)marker->fchmod_(marker, smode);
    else
        (void)vfs__chmod(safe_path, smode);
    struct stat mst;
    memset(&mst, 0, sizeof(mst));
    if (vfs__stat(safe_path, &mst) != 0)
    {
        vfs__rel_node(marker);
        vfs__unlink(safe_path);
        return -err_io;
    }
    struct unix_listener *ul = (struct unix_listener *)malloc_kern(sizeof(struct unix_listener));
    if (!ul)
    {
        vfs__rel_node(marker);
        vfs__unlink(safe_path);
        return -err_nomem;
    }
    memset(ul, 0, sizeof(*ul));
    ul->lock__ = SMP_SPINLOCK_INIT;
    strncpy(ul->path_, safe_path, sizeof(ul->path_) - 1);
    ul->path_[sizeof(ul->path_) - 1] = '\0';
    ul->dev_ = mst.st_dev_;
    ul->ino_ = mst.st_ino_;
    // pin marker inode while listener lives to prevent inode-number recycling
    ul->marker_node_ = marker;
    ul->refcount_ = 1;
    ul->backlog_ = 8;
    if (cur_task)
    {
        ul->cred_.pid_ = cur_task->tgid_ ? cur_task->tgid_ : cur_task->pid_;
        ul->cred_.uid_ = (u32)cur_task->euid_;
        ul->cred_.gid_ = (u32)cur_task->egid_;
    }
    wq__init(&ul->accept_wq_);
    wq__init(&ul->connect_wq_);
    spin_lock_irqsave(&ks->lock__, &kflags);
    if (ks->is_bound_ || ks->unix_pair_ || ks->unix_listener_)
    {
        spin_unlock_irqrestore(&ks->lock__, kflags);
        vfs__rel_node(ul->marker_node_);
        mfree_kern(ul);
        vfs__unlink(safe_path);
        return -err_inval;
    }
    irq_flags_t rflags;
    spin_lock_irqsave(&unix_reg_lock__, &rflags);
    ul->next_ = unix_listeners__;
    unix_listeners__ = ul;
    spin_unlock_irqrestore(&unix_reg_lock__, rflags);
    ks->unix_listener_ = ul;
    ks->is_bound_ = true;
    spin_unlock_irqrestore(&ks->lock__, kflags);
    return 0;
}
int unix__listen(struct krnl_socket *ks, int backlog)
{
    if (!ks)
        return -err_inval;
    irq_flags_t kflags;
    spin_lock_irqsave(&ks->lock__, &kflags);
    struct unix_listener *ul = ks->unix_listener_;
    if (ul)
        __sync_add_and_fetch(&ul->refcount_, 1);
    spin_unlock_irqrestore(&ks->lock__, kflags);
    if (!ul)
        return -err_inval;
    if (backlog < 1)
        backlog = 1;
    if (backlog > UNIX_BACKLOG_MAX)
        backlog = UNIX_BACKLOG_MAX;
    irq_flags_t flags;
    spin_lock_irqsave(&ul->lock__, &flags);
    ul->backlog_ = backlog;
    ul->is_listening_ = true;
    spin_unlock_irqrestore(&ul->lock__, flags);
    unix__rel_listener(ul);
    return 0;
}
int unix__connect(struct krnl_socket *ks, const char *sun_path, usize path_len, bool is_nonblock)
{
    if (!ks)
        return -err_inval;
    irq_flags_t kflags;
    spin_lock_irqsave(&ks->lock__, &kflags);
    bool has_list = (ks->unix_listener_ != 0);
    bool has_pair = (ks->unix_pair_ != 0);
    spin_unlock_irqrestore(&ks->lock__, kflags);
    if (has_list)
        return -err_inval;
    if (has_pair)
        return -err_isconn;
    char safe_path[256];
    int nrc = unix__norm_sun_path(sun_path, path_len, safe_path, sizeof(safe_path));
    if (nrc < 0)
        return nrc;
    int uerr = -err_acces;
    if (cur_task && !is_unveil_canon_ok(cur_task, safe_path, true, UNVEIL_READ | UNVEIL_WRITE, &uerr))
        return uerr;
    struct stat st;
    if (vfs__stat(safe_path, &st) != 0)
        return -err_noent;
    if (st.is_dir_)
        return -err_connrefused;
    if (cur_task && cur_task->is_ring3_ && vfs__access_abs(safe_path, 2) != 0)
        return -err_acces;
    struct unix_listener *ul = 0;
    irq_flags_t rflags;
    spin_lock_irqsave(&unix_reg_lock__, &rflags);
    for (struct unix_listener *cur = unix_listeners__; cur; cur = cur->next_)
    {
        bool is_match = (cur->ino_ != 0 && st.st_ino_ != 0) ? (cur->dev_ == st.st_dev_ && cur->ino_ == st.st_ino_) : (strcmp(cur->path_, safe_path) == 0);
        if (is_match)
        {
            __sync_add_and_fetch(&cur->refcount_, 1);
            ul = cur;
            break;
        }
    }
    spin_unlock_irqrestore(&unix_reg_lock__, rflags);
    if (!ul)
        return -err_connrefused;
    struct unix_pair *pair = (struct unix_pair *)malloc_kern(sizeof(struct unix_pair));
    if (!pair)
    {
        unix__rel_listener(ul);
        return -err_nomem;
    }
    memset(pair, 0, sizeof(*pair));
    wq__init(&pair->wq_);
    pair->open_mask_ = 0x3;
    pair->cred_[0] = ul->cred_;
    if (cur_task)
    {
        pair->cred_[1].pid_ = cur_task->tgid_ ? cur_task->tgid_ : cur_task->pid_;
        pair->cred_[1].uid_ = (u32)cur_task->euid_;
        pair->cred_[1].gid_ = (u32)cur_task->egid_;
    }
    irq_flags_t lflags;
    spin_lock_irqsave(&ul->lock__, &lflags);
    while (1)
    {
        if (ul->is_closed_ || !ul->is_listening_)
        {
            spin_unlock_irqrestore(&ul->lock__, lflags);
            mfree_kern(pair);
            unix__rel_listener(ul);
            return -err_connrefused;
        }
        if (ul->q_cnt_ < ul->backlog_ && ul->q_cnt_ < UNIX_BACKLOG_MAX)
            break;
        if (is_nonblock)
        {
            spin_unlock_irqrestore(&ul->lock__, lflags);
            mfree_kern(pair);
            unix__rel_listener(ul);
            return -err_again;
        }
        if (has_sock_signal())
        {
            spin_unlock_irqrestore(&ul->lock__, lflags);
            mfree_kern(pair);
            unix__rel_listener(ul);
            return -err_intr;
        }
        wq__sleep_unlock(&ul->connect_wq_, &ul->lock__, &lflags);
    }
    ul->queue_[ul->q_tail_] = pair;
    ul->q_tail_ = (ul->q_tail_ + 1) % UNIX_BACKLOG_MAX;
    ul->q_cnt_++;
    wq__wake_all(&ul->accept_wq_);
    spin_unlock_irqrestore(&ul->lock__, lflags);
    poll__notify();
    spin_lock_irqsave(&ks->lock__, &kflags);
    if (ks->unix_pair_ || ks->unix_listener_)
    {
        spin_unlock_irqrestore(&ks->lock__, kflags);
        unix__drop_pair_side(pair, 1);
        unix__rel_listener(ul);
        return -err_isconn;
    }
    ks->unix_side_ = 1;
    ks->unix_pair_ = pair;
    ks->is_connected_ = true;
    strncpy(ks->unix_peer_path_, safe_path, sizeof(ks->unix_peer_path_) - 1);
    ks->unix_peer_path_[sizeof(ks->unix_peer_path_) - 1] = '\0';
    spin_unlock_irqrestore(&ks->lock__, kflags);
    unix__rel_listener(ul);
    return 0;
}
int unix__accept(struct krnl_socket *ks, bool is_nonblock, struct krnl_socket **out_client)
{
    if (!ks || !out_client)
        return -err_inval;
    irq_flags_t kflags;
    spin_lock_irqsave(&ks->lock__, &kflags);
    struct unix_listener *ul = ks->unix_listener_;
    if (ul)
        __sync_add_and_fetch(&ul->refcount_, 1);
    spin_unlock_irqrestore(&ks->lock__, kflags);
    if (!ul)
        return -err_inval;
    struct unix_pair *pair = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&ul->lock__, &flags);
    if (!ul->is_listening_)
    {
        spin_unlock_irqrestore(&ul->lock__, flags);
        unix__rel_listener(ul);
        return -err_inval;
    }
    while (ul->q_cnt_ == 0)
    {
        if (ul->is_closed_)
        {
            spin_unlock_irqrestore(&ul->lock__, flags);
            unix__rel_listener(ul);
            return -err_inval;
        }
        if (is_nonblock)
        {
            spin_unlock_irqrestore(&ul->lock__, flags);
            unix__rel_listener(ul);
            return -err_again;
        }
        if (has_sock_signal())
        {
            spin_unlock_irqrestore(&ul->lock__, flags);
            unix__rel_listener(ul);
            return -err_intr;
        }
        wq__sleep_unlock(&ul->accept_wq_, &ul->lock__, &flags);
    }
    pair = ul->queue_[ul->q_head_];
    ul->queue_[ul->q_head_] = 0;
    ul->q_head_ = (ul->q_head_ + 1) % UNIX_BACKLOG_MAX;
    ul->q_cnt_--;
    wq__wake_all(&ul->connect_wq_);
    spin_unlock_irqrestore(&ul->lock__, flags);
    unix__rel_listener(ul);
    if (cur_task)
    {
        irq_flags_t pf;
        spin_lock_irqsave(&pair->lock__, &pf);
        pair->cred_[0].pid_ = cur_task->tgid_ ? cur_task->tgid_ : cur_task->pid_;
        pair->cred_[0].uid_ = (u32)cur_task->euid_;
        pair->cred_[0].gid_ = (u32)cur_task->egid_;
        spin_unlock_irqrestore(&pair->lock__, pf);
    }
    struct krnl_socket *cks = (struct krnl_socket *)malloc_kern(sizeof(struct krnl_socket));
    if (!cks)
    {
        unix__drop_pair_side(pair, 0);
        return -err_nomem;
    }
    memset(cks, 0, sizeof(*cks));
    cks->domain_ = KRNL_AF_UNIX;
    cks->type_ = KRNL_SOCK_STREAM;
    cks->net_idx_ = -1;
    cks->unix_pair_ = pair;
    cks->unix_side_ = 0;
    cks->is_connected_ = true;
    *out_client = cks;
    return 0;
}
int unix__poll_events(struct krnl_socket *ks, i16 requested_events)
{
    irq_flags_t kflags;
    spin_lock_irqsave(&ks->lock__, &kflags);
    struct unix_listener *ul = ks->unix_listener_;
    if (ul)
        __sync_add_and_fetch(&ul->refcount_, 1);
    struct unix_pair *pair = ks->unix_pair_;
    int side = ks->unix_side_;
    spin_unlock_irqrestore(&ks->lock__, kflags);
    if (ul)
    {
        int rev = 0;
        irq_flags_t flags;
        spin_lock_irqsave(&ul->lock__, &flags);
        if (ul->q_cnt_ > 0 && (requested_events & POLLIN_BIT))
            rev |= POLLIN_BIT;
        if (ul->is_closed_)
            rev |= POLLHUP_BIT;
        spin_unlock_irqrestore(&ul->lock__, flags);
        unix__rel_listener(ul);
        return rev;
    }
    if (!pair)
        return 0;
    int other = 1 - side;
    int rev = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&pair->lock__, &flags);
    struct unix_buf *rb = &pair->end_[side];
    struct unix_buf *sb = &pair->end_[side];
    struct unix_buf *peer = &pair->end_[other];
    bool is_peer_closed = !(pair->open_mask_ & (1 << other));
    bool has_data = (rb->head_ != rb->tail_);
    bool has_space = (fetch_buf_free(peer) > 0);
    if (has_data || is_peer_closed || peer->is_shut_wr_ || rb->is_shut_rd_)
    {
        if (requested_events & POLLIN_BIT)
            rev |= POLLIN_BIT;
    }
    if (!is_peer_closed && !sb->is_shut_wr_ && !peer->is_shut_rd_ && has_space)
    {
        if (requested_events & POLLOUT_BIT)
            rev |= POLLOUT_BIT;
    }
    if (is_peer_closed || (peer->is_shut_wr_ && sb->is_shut_wr_))
        rev |= POLLHUP_BIT;
    if ((is_peer_closed || peer->is_shut_wr_) && (requested_events & POLLRDHUP_BIT))
        rev |= POLLRDHUP_BIT;
    spin_unlock_irqrestore(&pair->lock__, flags);
    return rev;
}
int unix__shutdown(struct krnl_socket *ks, int how)
{
    irq_flags_t kflags;
    spin_lock_irqsave(&ks->lock__, &kflags);
    struct unix_pair *pair = ks->unix_pair_;
    int side = ks->unix_side_;
    spin_unlock_irqrestore(&ks->lock__, kflags);
    if (!pair)
        return 0;
    irq_flags_t flags;
    spin_lock_irqsave(&pair->lock__, &flags);
    if (how == KRNL_SHUT_RD || how == KRNL_SHUT_RDWR)
        pair->end_[side].is_shut_rd_ = true;
    if (how == KRNL_SHUT_WR || how == KRNL_SHUT_RDWR)
        pair->end_[side].is_shut_wr_ = true;
    wq__wake_all(&pair->wq_);
    spin_unlock_irqrestore(&pair->lock__, flags);
    poll__notify();
    return 0;
}
u64 sys_socketpair_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct sys_socketpair_args kargs;
    if (uaccess__from_user(&kargs, (const void *)arg1, sizeof(kargs)) != 0)
        return (u64)-err_fault;
    if (!kargs.sv_)
        return (u64)-err_fault;
    int base_type = kargs.type_ & 0xF;
    if (kargs.domain_ != KRNL_AF_UNIX)
        return (u64)-err_afnosupport;
    if (base_type != KRNL_SOCK_STREAM && base_type != KRNL_SOCK_DGRAM)
        return (u64)-err_socktnosupport;
    struct unix_pair *pair = (struct unix_pair *)malloc_kern(sizeof(struct unix_pair));
    if (!pair)
        return (u64)-err_nomem;
    memset(pair, 0, sizeof(struct unix_pair));
    wq__init(&pair->wq_);
    pair->open_mask_ = 0x3;
    if (cur_task)
    {
        int cred_pid = cur_task->tgid_ ? cur_task->tgid_ : cur_task->pid_;
        for (int i = 0; i < 2; i++)
        {
            pair->cred_[i].pid_ = cred_pid;
            pair->cred_[i].uid_ = (u32)cur_task->euid_;
            pair->cred_[i].gid_ = (u32)cur_task->egid_;
        }
    }
    struct krnl_socket *ks0 = (struct krnl_socket *)malloc_kern(sizeof(struct krnl_socket));
    struct krnl_socket *ks1 = (struct krnl_socket *)malloc_kern(sizeof(struct krnl_socket));
    if (!ks0 || !ks1)
    {
        if (ks0)
            mfree_kern(ks0);
        if (ks1)
            mfree_kern(ks1);
        mfree_kern(pair);
        return (u64)-err_nomem;
    }
    memset(ks0, 0, sizeof(struct krnl_socket));
    memset(ks1, 0, sizeof(struct krnl_socket));
    ks0->domain_ = ks1->domain_ = KRNL_AF_UNIX;
    ks0->type_ = ks1->type_ = KRNL_SOCK_STREAM;
    ks0->net_idx_ = ks1->net_idx_ = -1;
    ks0->unix_pair_ = ks1->unix_pair_ = pair;
    ks0->unix_side_ = 0;
    ks1->unix_side_ = 1;
    int sv[2] = {-1, -1};
    int r0 = sock__alloc_fd(ks0, kargs.type_, &sv[0]);
    if (r0 < 0)
    {
        mfree_kern(ks0);
        mfree_kern(ks1);
        mfree_kern(pair);
        return (u64)r0;
    }
    int r1 = sock__alloc_fd(ks1, kargs.type_, &sv[1]);
    if (r1 < 0)
    {
        vfs__close(sv[0]);
        unix__close(ks1);
        mfree_kern(ks1);
        return (u64)r1;
    }
    if (uaccess__to_user(kargs.sv_, sv, sizeof(sv)) != 0)
    {
        vfs__close(sv[0]);
        vfs__close(sv[1]);
        return (u64)-err_fault;
    }
    return 0;
}

// end