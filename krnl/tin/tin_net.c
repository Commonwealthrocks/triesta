// tin_net.c
// last updated: 21/12/2026
#include "tin/tin_obj.h"
#include "core/task.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "net/net.h"
#include "net/socket.h"
#include "net/tcp.h"
#include "net/udp.h"
#include "posix/errno.h"
#include "syscalls/uaccess.h"
extern volatile u64 timer_ticks__;
#define POLLIN_BIT  0x001
#define POLLOUT_BIT 0x004
#define POLLERR_BIT 0x008
#define POLLHUP_BIT 0x010
enum tin_sock_mode
{
    _tin_sock_tcp_listen = 1,
    _tin_sock_tcp_stream = 2,
    _tin_sock_udp = 3
};
struct tin_sock_obj
{
    struct tin_kobj base_;
    u32 mode_;
    int net_idx_;
    u32 net_gen_;
    u32 local_ip_;
    u16 local_port_;
    u32 remote_ip_;
    u16 remote_port_;
};
static bool has_sig_pending(void)
{
    if (!cur_task)
        return false;
    return task__pending_unblocked(cur_task) != 0;
}
static void tin_sock__destroy(struct tin_kobj *obj)
{
    struct tin_sock_obj *s = (struct tin_sock_obj *)obj;
    if (!s)
        return;
    if (s->net_idx_ >= 0)
    {
        if (s->mode_ == _tin_sock_tcp_listen || s->mode_ == _tin_sock_tcp_stream)
            tcp__sock_close(s->net_idx_, s->net_gen_);
        else if (s->mode_ == _tin_sock_udp)
            udp__sock_close(s->net_idx_, s->net_gen_);
        s->net_idx_ = -1;
        s->net_gen_ = 0;
    }
    mfree_kern(s);
}
static bool tin_sock__is_ready(struct tin_kobj *obj, u64 *out_next_tick)
{
    struct tin_sock_obj *s = (struct tin_sock_obj *)obj;
    if (!s || s->net_idx_ < 0)
        return true;
    net__poll();
    int st = (s->mode_ == _tin_sock_udp) ? udp__sock_poll_state(s->net_idx_, s->net_gen_) : tcp__sock_poll_state(s->net_idx_, s->net_gen_);
    if ((st & (POLLIN_BIT | POLLERR_BIT | POLLHUP_BIT)) != 0)
        return true;
    if (out_next_tick)
        *out_next_tick = timer_ticks__ + 2ULL;
    return false;
}
static const struct tin_kobj_ops tin_sock_ops__ = {
    .destroy_ = tin_sock__destroy,
    .is_ready_ = tin_sock__is_ready};
static struct tin_sock_obj *alloc_sock_obj(u32 mode, int idx, u32 gen)
{
    struct tin_sock_obj *s = (struct tin_sock_obj *)malloc_kern(sizeof(*s));
    if (!s)
        return 0;
    memset(s, 0, sizeof(*s));
    s->base_.kind_ = _tin_kind_sock;
    s->base_.refcount_ = 1;
    s->base_.ops_ = &tin_sock_ops__;
    s->mode_ = mode;
    s->net_idx_ = idx;
    s->net_gen_ = gen;
    return s;
}
int tin_sock__io_rw(struct tin_kobj *obj, bool is_write, bool is_nonblock, void *user_buf, usize len, usize *out_n)
{
    if (!obj || obj->kind_ != _tin_kind_sock || !out_n)
        return -err_badf;
    struct tin_sock_obj *s = (struct tin_sock_obj *)obj;
    if (s->mode_ != _tin_sock_tcp_stream || s->net_idx_ < 0)
        return -err_notsock;
    if (len == 0)
    {
        *out_n = 0;
        return 0;
    }
    usize chunk = len > 4096U ? 4096U : len;
    u8 kbuf[4096];
    if (!is_write)
    {
        for (;;)
        {
            net__poll();
            int r = tcp__sock_recv_nb(s->net_idx_, s->net_gen_, kbuf, (u16)chunk, false);
            if (r >= 0)
            {
                if (r > 0 && uaccess__to_user(user_buf, kbuf, (u64)r) != 0)
                    return -err_fault;
                *out_n = (usize)r;
                return 0;
            }
            if (r != -err_again)
                return r;
            if (is_nonblock)
                return -err_again;
            if (has_sig_pending())
                return -err_intr;
            task__sleep(1);
        }
    }
    if (uaccess__from_user(kbuf, user_buf, chunk) != 0)
        return -err_fault;
    for (;;)
    {
        net__poll();
        int r = tcp__sock_send_nb(s->net_idx_, s->net_gen_, kbuf, (u16)chunk, is_nonblock);
        if (r >= 0)
        {
            *out_n = (usize)r;
            return 0;
        }
        if (r != -err_again || is_nonblock)
            return r;
        if (has_sig_pending())
            return -err_intr;
        task__sleep(1);
    }
}
u64 sys_tin__net_tcp_listen(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_net_listen_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if ((req.flags_ & ~TIN_ABI_FLAG_NONBLOCK) != 0)
        return (u64)-err_inval;
    if (!req.addr_ || !req.out_h_)
        return (u64)-err_fault;
    struct tin_net_addr_data addr;
    rc = uaccess__copy_ext(&addr, sizeof(addr), req.addr_, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_nomem;
    u32 gen = 0;
    int idx = tcp__sock_listen(addr.port_, &gen);
    if (idx < 0)
        return (u64)idx;
    struct tin_sock_obj *s = alloc_sock_obj(_tin_sock_tcp_listen, idx, gen);
    if (!s)
    {
        tcp__sock_close(idx, gen);
        return (u64)-err_nomem;
    }
    tcp__sock_fetch_addr(idx, gen, false, &s->local_ip_, &s->local_port_);
    tin_rights rights = TIN_RIGHT_READ | TIN_RIGHT_STAT | TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER | TIN_RIGHT_WAIT;
    tin_handle out_h = TIN_HANDLE_INVALID;
    rc = hnd__alloc(tbl, &s->base_, rights, req.flags_, &out_h);
    tin_kobj__unref(&s->base_);
    if (rc != 0)
        return (u64)rc;
    if (uaccess__to_user(req.out_h_, &out_h, sizeof(out_h)) != 0)
    {
        hnd__close(tbl, out_h);
        return (u64)-err_fault;
    }
    return 0;
}
u64 sys_tin__net_tcp_accept(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_net_accept_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if ((req.flags_ & ~TIN_ABI_FLAG_NONBLOCK) != 0)
        return (u64)-err_inval;
    if (!req.out_h_)
        return (u64)-err_fault;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    u32 lflags = 0;
    rc = hnd__get(tbl, req.listen_h_, _tin_kind_sock, TIN_RIGHT_READ, &obj, 0, &lflags);
    if (rc != 0)
        return (u64)rc;
    struct tin_sock_obj *ls = (struct tin_sock_obj *)obj;
    if (ls->mode_ != _tin_sock_tcp_listen || ls->net_idx_ < 0)
    {
        tin_kobj__unref(obj);
        return (u64)-err_inval;
    }
    bool nb = ((lflags | req.flags_) & TIN_ABI_FLAG_NONBLOCK) != 0;
    u32 cip = 0;
    u16 cport = 0;
    u32 cgen = 0;
    int child_idx = -1;
    for (;;)
    {
        net__poll();
        child_idx = tcp__sock_accept_nb(ls->net_idx_, ls->net_gen_, &cip, &cport, &cgen);
        if (child_idx >= 0)
            break;
        if (child_idx != -err_again || nb)
        {
            tin_kobj__unref(obj);
            return (u64)child_idx;
        }
        if (has_sig_pending())
        {
            tin_kobj__unref(obj);
            return (u64)-err_intr;
        }
        task__sleep(2);
    }
    tin_kobj__unref(obj);
    struct tin_sock_obj *cs = alloc_sock_obj(_tin_sock_tcp_stream, child_idx, cgen);
    if (!cs)
    {
        tcp__sock_close(child_idx, cgen);
        return (u64)-err_nomem;
    }
    cs->remote_ip_ = cip;
    cs->remote_port_ = cport;
    tcp__sock_fetch_addr(child_idx, cgen, false, &cs->local_ip_, &cs->local_port_);
    tin_rights rights = TIN_RIGHT_READ | TIN_RIGHT_WRITE | TIN_RIGHT_STAT | TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER | TIN_RIGHT_WAIT;
    tin_handle out_h = TIN_HANDLE_INVALID;
    rc = hnd__alloc(tbl, &cs->base_, rights, req.flags_, &out_h);
    tin_kobj__unref(&cs->base_);
    if (rc != 0)
        return (u64)rc;
    if (req.out_peer_)
    {
        struct tin_net_addr_data peer;
        memset(&peer, 0, sizeof(peer));
        peer.size_ = sizeof(peer);
        peer.ip_ = cip;
        peer.port_ = cport;
        if (uaccess__to_user(req.out_peer_, &peer, sizeof(peer)) != 0)
        {
            hnd__close(tbl, out_h);
            return (u64)-err_fault;
        }
    }
    if (uaccess__to_user(req.out_h_, &out_h, sizeof(out_h)) != 0)
    {
        hnd__close(tbl, out_h);
        return (u64)-err_fault;
    }
    return 0;
}
u64 sys_tin__net_tcp_connect(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_net_connect_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if ((req.flags_ & ~TIN_ABI_FLAG_NONBLOCK) != 0)
        return (u64)-err_inval;
    if (!req.addr_ || !req.out_h_)
        return (u64)-err_fault;
    struct tin_net_addr_data addr;
    rc = uaccess__copy_ext(&addr, sizeof(addr), req.addr_, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (addr.ip_ == 0 || addr.port_ == 0)
        return (u64)-err_inval;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_nomem;
    u32 gen = 0;
    int idx = tcp__sock_connect(addr.ip_, addr.port_, 0, &gen);
    if (idx < 0)
        return (u64)idx;
    if (!(req.flags_ & TIN_ABI_FLAG_NONBLOCK))
    {
        u64 start = timer_ticks__;
        bool conn_ok = false;
        while ((timer_ticks__ - start) < 2500ULL)
        {
            net__poll();
            int st = tcp__sock_poll_state(idx, gen);
            if (st & POLLERR_BIT)
            {
                int e = tcp__sock_fetch_so_error(idx, gen, true);
                tcp__sock_close(idx, gen);
                return (u64)-(e > 0 ? e : err_connrefused);
            }
            if (st & POLLOUT_BIT)
            {
                conn_ok = true;
                break;
            }
            if (has_sig_pending())
            {
                tcp__sock_close(idx, gen);
                return (u64)-err_intr;
            }
            task__sleep(1);
        }
        if (!conn_ok)
        {
            tcp__sock_close(idx, gen);
            return (u64)-err_timedout;
        }
    }
    struct tin_sock_obj *s = alloc_sock_obj(_tin_sock_tcp_stream, idx, gen);
    if (!s)
    {
        tcp__sock_close(idx, gen);
        return (u64)-err_nomem;
    }
    s->remote_ip_ = addr.ip_;
    s->remote_port_ = addr.port_;
    tcp__sock_fetch_addr(idx, gen, false, &s->local_ip_, &s->local_port_);
    tin_rights rights = TIN_RIGHT_READ | TIN_RIGHT_WRITE | TIN_RIGHT_STAT | TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER | TIN_RIGHT_WAIT;
    tin_handle out_h = TIN_HANDLE_INVALID;
    rc = hnd__alloc(tbl, &s->base_, rights, req.flags_, &out_h);
    tin_kobj__unref(&s->base_);
    if (rc != 0)
        return (u64)rc;
    if (uaccess__to_user(req.out_h_, &out_h, sizeof(out_h)) != 0)
    {
        hnd__close(tbl, out_h);
        return (u64)-err_fault;
    }
    return 0;
}
u64 sys_tin__net_udp_open(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_net_udp_open_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if ((req.flags_ & ~TIN_ABI_FLAG_NONBLOCK) != 0)
        return (u64)-err_inval;
    if (!req.out_h_)
        return (u64)-err_fault;
    u16 port = 0;
    u32 lip = 0;
    if (req.bind_addr_)
    {
        struct tin_net_addr_data addr;
        rc = uaccess__copy_ext(&addr, sizeof(addr), req.bind_addr_, 4096ULL);
        if (rc != 0)
            return (u64)rc;
        port = addr.port_;
        lip = addr.ip_;
    }
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_nomem;
    u32 ugen = 0;
    int idx = udp__sock_bind(-1, 0, port, &ugen);
    if (idx < 0)
        return (u64)idx;
    struct tin_sock_obj *s = alloc_sock_obj(_tin_sock_udp, idx, ugen);
    if (!s)
    {
        udp__sock_close(idx, ugen);
        return (u64)-err_nomem;
    }
    s->local_ip_ = lip ? lip : net__fetch_ip();
    s->local_port_ = udp__sock_fetch_port(idx, ugen);
    tin_rights rights = TIN_RIGHT_READ | TIN_RIGHT_WRITE | TIN_RIGHT_STAT | TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER | TIN_RIGHT_WAIT;
    tin_handle out_h = TIN_HANDLE_INVALID;
    rc = hnd__alloc(tbl, &s->base_, rights, req.flags_, &out_h);
    tin_kobj__unref(&s->base_);
    if (rc != 0)
        return (u64)rc;
    if (uaccess__to_user(req.out_h_, &out_h, sizeof(out_h)) != 0)
    {
        hnd__close(tbl, out_h);
        return (u64)-err_fault;
    }
    return 0;
}
u64 sys_tin__net_udp_sendto(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_net_dgram_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if ((req.flags_ & ~TIN_ABI_FLAG_NONBLOCK) != 0)
        return (u64)-err_inval;
    if (req.len_ > 1472U)
        return (u64)-err_msgsize;
    if ((req.len_ > 0 && !req.buf_) || !req.out_n_)
        return (u64)-err_fault;
    if (req.addr_.ip_ == 0 || req.addr_.port_ == 0)
        return (u64)-err_destaddrreq;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    rc = hnd__get(tbl, req.sock_, _tin_kind_sock, TIN_RIGHT_WRITE, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_sock_obj *s = (struct tin_sock_obj *)obj;
    if (s->mode_ != _tin_sock_udp || s->net_idx_ < 0)
    {
        tin_kobj__unref(obj);
        return (u64)-err_opnotsupp;
    }
    u8 kbuf[1500];
    if (req.len_ > 0 && uaccess__from_user(kbuf, req.buf_, req.len_) != 0)
    {
        tin_kobj__unref(obj);
        return (u64)-err_fault;
    }
    i64 sr = udp__sys_send(req.addr_.ip_, req.addr_.port_, s->local_port_, kbuf, (u16)req.len_);
    tin_kobj__unref(obj);
    if (sr < 0)
        return (u64)sr;
    usize sent = (usize)sr;
    if (uaccess__to_user(req.out_n_, &sent, sizeof(sent)) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_tin__net_udp_recvfrom(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_net_dgram_req *user_req = (struct tin_net_dgram_req *)arg1;
    struct tin_net_dgram_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), user_req, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if ((req.flags_ & ~TIN_ABI_FLAG_NONBLOCK) != 0)
        return (u64)-err_inval;
    if ((req.len_ > 0 && !req.buf_) || !req.out_n_)
        return (u64)-err_fault;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    u32 sflags = 0;
    rc = hnd__get(tbl, req.sock_, _tin_kind_sock, TIN_RIGHT_READ, &obj, 0, &sflags);
    if (rc != 0)
        return (u64)rc;
    struct tin_sock_obj *s = (struct tin_sock_obj *)obj;
    if (s->mode_ != _tin_sock_udp || s->net_idx_ < 0)
    {
        tin_kobj__unref(obj);
        return (u64)-err_opnotsupp;
    }
    bool nb = ((sflags | req.flags_) & TIN_ABI_FLAG_NONBLOCK) != 0;
    usize want = req.len_ > 1500U ? 1500U : req.len_;
    u8 kbuf[1500];
    u32 sip = 0;
    u16 sport = 0;
    int rr = -err_again;
    for (;;)
    {
        net__poll();
        rr = udp__sock_recv_nb(s->net_idx_, s->net_gen_, kbuf, (u16)want, &sip, &sport, false);
        if (rr >= 0 || rr != -err_again)
            break;
        if (nb)
            break;
        if (has_sig_pending())
        {
            rr = -err_intr;
            break;
        }
        task__sleep(1);
    }
    tin_kobj__unref(obj);
    if (rr < 0)
        return (u64)rr;
    if (rr > 0 && uaccess__to_user(req.buf_, kbuf, (u64)rr) != 0)
        return (u64)-err_fault;
    usize got = (usize)rr;
    if (uaccess__to_user(req.out_n_, &got, sizeof(got)) != 0)
        return (u64)-err_fault;
    struct tin_net_addr_data peer;
    memset(&peer, 0, sizeof(peer));
    peer.size_ = sizeof(peer);
    peer.ip_ = sip;
    peer.port_ = sport;
    if (req.size_ >= sizeof(req) && uaccess__to_user(&user_req->addr_, &peer, sizeof(peer)) != 0)
        return (u64)-err_fault;
    return 0;
}

// end
