// sock_inet.c
// last updated: 27/12/2026
#include "sock_internal.h"
#include "net/tcp.h"
#include "net/udp.h"
#include "net/net.h"
#include "mm/heap.h"
#include "dlib/string.h"
extern volatile u64 timer_ticks__;
u64 sys_bind_handler(u64 arg1, u64 arg2, u64 arg3)
{
    int fd = (int)arg1;
    u32 addrlen = (u32)arg3;
    struct vfs_node *node = 0;
    int serr = -err_badf;
    struct krnl_socket *ks = sock__fetch_by_fd(fd, &node, &serr);
    if (!ks || !node)
        return (u64)serr;
    u64 rc = (u64)-err_opnotsupp;
    if (ks->domain_ == KRNL_AF_UNIX)
    {
        if (!arg2 || addrlen <= 2)
        {
            rc = (u64)-err_inval;
            goto cleanup;
        }
        struct krnl_sockaddr_un sun;
        memset(&sun, 0, sizeof(sun));
        u32 copy_len = addrlen > sizeof(sun) ? (u32)sizeof(sun) : addrlen;
        if (uaccess__from_user(&sun, (const void *)arg2, copy_len) != 0)
        {
            rc = (u64)-err_fault;
            goto cleanup;
        }
        if (sun.sun_family_ != KRNL_AF_UNIX)
        {
            rc = (u64)-err_afnosupport;
            goto cleanup;
        }
        rc = (u64)unix__bind(ks, sun.sun_path_, copy_len - 2U);
        goto cleanup;
    }
    if (ks->domain_ != KRNL_AF_INET)
    {
        rc = (u64)-err_afnosupport;
        goto cleanup;
    }
    if (!arg2 || addrlen < sizeof(struct krnl_sockaddr_in))
    {
        rc = (u64)-err_inval;
        goto cleanup;
    }
    struct krnl_sockaddr_in sin;
    if (uaccess__from_user(&sin, (const void *)arg2, sizeof(sin)) != 0)
    {
        rc = (u64)-err_fault;
        goto cleanup;
    }
    if (sin.sin_family_ != KRNL_AF_INET)
    {
        rc = (u64)-err_afnosupport;
        goto cleanup;
    }
    u16 port = net__ntohs(sin.sin_port_);
    if (port > 0 && port < 1024 && cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
    {
        rc = (u64)-err_acces;
        goto cleanup;
    }
    if (ks->type_ == KRNL_SOCK_STREAM)
    {
        irq_flags_t kflags;
        spin_lock_irqsave(&ks->lock__, &kflags);
        if (ks->is_bound_ || ks->net_idx_ >= 0)
        {
            spin_unlock_irqrestore(&ks->lock__, kflags);
            rc = (u64)-err_inval;
            goto cleanup;
        }
        spin_unlock_irqrestore(&ks->lock__, kflags);
        if (port == 0)
        {
            port = tcp__reserve_ephem_port();
            if (port == 0)
            {
                rc = (u64)-err_addrnotavail;
                goto cleanup;
            }
        }
        else if (is_tcp_port_busy_ip(sin.sin_addr_, port))
        {
            rc = (u64)-err_addrinuse;
            goto cleanup;
        }
        spin_lock_irqsave(&ks->lock__, &kflags);
        if (ks->is_bound_ || ks->net_idx_ >= 0)
        {
            spin_unlock_irqrestore(&ks->lock__, kflags);
            rc = (u64)-err_inval;
            goto cleanup;
        }
        ks->local_ip_ = sin.sin_addr_;
        ks->local_port_ = port;
        ks->is_bound_ = true;
        spin_unlock_irqrestore(&ks->lock__, kflags);
        rc = 0;
        goto cleanup;
    }
    if (ks->type_ == KRNL_SOCK_DGRAM)
    {
        irq_flags_t kflags;
        spin_lock_irqsave(&ks->lock__, &kflags);
        int cur_idx = ks->net_idx_;
        u32 cur_gen = ks->net_gen_;
        bool is_reuse = ks->is_reuseaddr_;
        spin_unlock_irqrestore(&ks->lock__, kflags);
        u32 new_gen = 0;
        int b = udp__sock_bind_ex(cur_idx, cur_gen, port, is_reuse, &new_gen);
        if (b < 0)
        {
            rc = (u64)b;
            goto cleanup;
        }
        spin_lock_irqsave(&ks->lock__, &kflags);
        if (ks->net_idx_ >= 0 && ks->net_idx_ != cur_idx)
        {
            spin_unlock_irqrestore(&ks->lock__, kflags);
            if (b != cur_idx)
                udp__sock_close(b, new_gen);
            rc = (u64)-err_inval;
            goto cleanup;
        }
        ks->net_idx_ = b;
        ks->net_gen_ = new_gen;
        ks->local_ip_ = sin.sin_addr_ ? sin.sin_addr_ : net__fetch_ip();
        ks->local_port_ = udp__sock_fetch_port(b, new_gen);
        ks->is_bound_ = true;
        spin_unlock_irqrestore(&ks->lock__, kflags);
        rc = 0;
        goto cleanup;
    }
cleanup:
    vfs__rel_node(node);
    return rc;
}
u64 sys_listen_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    int fd = (int)arg1;
    struct vfs_node *node = 0;
    int serr = -err_badf;
    struct krnl_socket *ks = sock__fetch_by_fd(fd, &node, &serr);
    if (!ks || !node)
        return (u64)serr;
    u64 rc = 0;
    if (ks->domain_ == KRNL_AF_UNIX)
    {
        rc = (u64)unix__listen(ks, (int)arg2);
        goto cleanup;
    }
    if (ks->domain_ != KRNL_AF_INET || ks->type_ != KRNL_SOCK_STREAM)
    {
        rc = (u64)-err_opnotsupp;
        goto cleanup;
    }
    irq_flags_t kflags;
    spin_lock_irqsave(&ks->lock__, &kflags);
    if (ks->net_idx_ >= 0)
    {
        spin_unlock_irqrestore(&ks->lock__, kflags);
        rc = (u64)-err_inval;
        goto cleanup;
    }
    u16 listen_port = ks->local_port_;
    u32 listen_ip = ks->is_bound_ ? ks->local_ip_ : 0;
    spin_unlock_irqrestore(&ks->lock__, kflags);
    u32 gen = 0;
    int idx = tcp__sock_listen_ip(listen_ip, listen_port, &gen);
    if (idx < 0)
    {
        rc = (u64)idx;
        goto cleanup;
    }
    spin_lock_irqsave(&ks->lock__, &kflags);
    if (ks->net_idx_ >= 0)
    {
        spin_unlock_irqrestore(&ks->lock__, kflags);
        tcp__sock_close(idx, gen);
        rc = (u64)-err_inval;
        goto cleanup;
    }
    ks->net_idx_ = idx;
    ks->net_gen_ = gen;
    ks->is_bound_ = true;
    u32 bound_ip = 0;
    u16 bound_port = 0;
    spin_unlock_irqrestore(&ks->lock__, kflags);
    tcp__sock_fetch_addr(idx, gen, false, &bound_ip, &bound_port);
    spin_lock_irqsave(&ks->lock__, &kflags);
    if (ks->local_ip_ == 0)
        ks->local_ip_ = bound_ip;
    ks->local_port_ = bound_port;
    spin_unlock_irqrestore(&ks->lock__, kflags);
cleanup:
    vfs__rel_node(node);
    return rc;
}
static u64 accept_core(int fd, void *user_addr, u32 *user_len, int accept_flags)
{
    if ((accept_flags & ~(KRNL_SOCK_NONBLOCK | KRNL_SOCK_CLOEXEC)) != 0)
        return (u64)-err_inval;
    struct vfs_node *lnode = 0;
    int serr = -err_badf;
    struct krnl_socket *ks = sock__fetch_by_fd(fd, &lnode, &serr);
    if (!ks || !lnode)
        return (u64)serr;
    if (ks->domain_ == KRNL_AF_UNIX)
    {
        bool is_nonblock = (lnode->flags_ & O_NONBLOCK) != 0;
        struct krnl_socket *cks = 0;
        int arc = unix__accept(ks, is_nonblock, &cks);
        vfs__rel_node(lnode);
        if (arc < 0)
            return (u64)arc;
        int new_fd = -1;
        int frc = sock__alloc_fd(cks, accept_flags, &new_fd);
        if (frc < 0)
        {
            unix__close(cks);
            mfree_kern(cks);
            return (u64)frc;
        }
        if (user_addr && user_len)
        {
            u32 ulen = 0;
            if (uaccess__from_user(&ulen, user_len, sizeof(u32)) == 0)
            {
                u16 fam = KRNL_AF_UNIX;
                u32 to_copy = ulen < 2 ? ulen : 2;
                if (to_copy > 0)
                    uaccess__to_user(user_addr, &fam, to_copy);
                u32 outl = 2;
                uaccess__to_user(user_len, &outl, sizeof(u32));
            }
        }
        return (u64)new_fd;
    }
    irq_flags_t kflags;
    spin_lock_irqsave(&ks->lock__, &kflags);
    int listen_idx = ks->net_idx_;
    u32 listen_gen = ks->net_gen_;
    spin_unlock_irqrestore(&ks->lock__, kflags);
    if (ks->domain_ != KRNL_AF_INET || ks->type_ != KRNL_SOCK_STREAM || listen_idx < 0)
    {
        vfs__rel_node(lnode);
        return (u64)-err_inval;
    }
    bool is_nonblock = (lnode->flags_ & O_NONBLOCK) != 0;
    u32 cip = 0;
    u16 cport = 0;
    u32 child_gen = 0;
    int child_tcp = -1;
    while (1)
    {
        u64 seen_gen = net__fetch_gen();
        child_tcp = tcp__sock_accept_nb(listen_idx, listen_gen, &cip, &cport, &child_gen);
        if (child_tcp >= 0)
            break;
        if (child_tcp != -err_again)
        {
            vfs__rel_node(lnode);
            return (u64)child_tcp;
        }
        if (is_nonblock)
        {
            vfs__rel_node(lnode);
            return (u64)-err_again;
        }
        if (has_sock_signal())
        {
            vfs__rel_node(lnode);
            return (u64)-err_intr;
        }
        net__wait_gen(seen_gen, true, timer_ticks__ + 5ULL);
    }
    vfs__rel_node(lnode);
    struct krnl_socket *cks = (struct krnl_socket *)malloc_kern(sizeof(struct krnl_socket));
    if (!cks)
    {
        tcp__sock_close(child_tcp, child_gen);
        return (u64)-err_nomem;
    }
    memset(cks, 0, sizeof(struct krnl_socket));
    cks->domain_ = KRNL_AF_INET;
    cks->type_ = KRNL_SOCK_STREAM;
    cks->net_idx_ = child_tcp;
    cks->net_gen_ = child_gen;
    cks->is_connected_ = true;
    cks->remote_ip_ = cip;
    cks->remote_port_ = cport;
    tcp__sock_fetch_addr(child_tcp, child_gen, false, &cks->local_ip_, &cks->local_port_);
    int new_fd = -1;
    int rc = sock__alloc_fd(cks, accept_flags, &new_fd);
    if (rc < 0)
    {
        tcp__sock_close(child_tcp, child_gen);
        mfree_kern(cks);
        return (u64)rc;
    }
    if (user_addr && user_len)
    {
        u32 ulen = 0;
        if (uaccess__from_user(&ulen, user_len, sizeof(u32)) != 0)
        {
            vfs__close(new_fd);
            return (u64)-err_fault;
        }
        struct krnl_sockaddr_in sin;
        memset(&sin, 0, sizeof(sin));
        sin.sin_family_ = KRNL_AF_INET;
        sin.sin_port_ = net__htons(cport);
        sin.sin_addr_ = cip;
        u32 to_copy = ulen < sizeof(sin) ? ulen : (u32)sizeof(sin);
        if (to_copy > 0 && uaccess__to_user(user_addr, &sin, to_copy) != 0)
        {
            vfs__close(new_fd);
            return (u64)-err_fault;
        }
        u32 full_len = (u32)sizeof(sin);
        uaccess__to_user(user_len, &full_len, sizeof(u32));
    }
    return (u64)new_fd;
}
u64 sys_accept_handler(u64 arg1, u64 arg2, u64 arg3)
{
    return accept_core((int)arg1, (void *)arg2, (u32 *)arg3, 0);
}
u64 sys_accept4_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct sys_accept4_args kargs;
    if (!arg1 || uaccess__from_user(&kargs, (const void *)arg1, sizeof(kargs)) != 0)
        return (u64)-err_fault;
    return accept_core(kargs.fd_, kargs.addr_, kargs.addrlen_, kargs.flags_);
}
u64 sys_connect_handler(u64 arg1, u64 arg2, u64 arg3)
{
    int fd = (int)arg1;
    u32 addrlen = (u32)arg3;
    struct vfs_node *node = 0;
    int serr = -err_badf;
    struct krnl_socket *ks = sock__fetch_by_fd(fd, &node, &serr);
    if (!ks || !node)
        return (u64)serr;
    u64 rc = 0;
    if (ks->domain_ == KRNL_AF_UNIX)
    {
        if (!arg2 || addrlen <= 2)
        {
            rc = (u64)-err_inval;
            goto cleanup;
        }
        struct krnl_sockaddr_un sun;
        memset(&sun, 0, sizeof(sun));
        u32 copy_len = addrlen > sizeof(sun) ? (u32)sizeof(sun) : addrlen;
        if (uaccess__from_user(&sun, (const void *)arg2, copy_len) != 0)
        {
            rc = (u64)-err_fault;
            goto cleanup;
        }
        if (sun.sun_family_ != KRNL_AF_UNIX)
        {
            rc = (u64)-err_afnosupport;
            goto cleanup;
        }
        rc = (u64)unix__connect(ks, sun.sun_path_, copy_len - 2U, (node->flags_ & O_NONBLOCK) != 0);
        goto cleanup;
    }
    if (ks->domain_ != KRNL_AF_INET)
    {
        rc = (u64)-err_afnosupport;
        goto cleanup;
    }
    if (!arg2 || addrlen < sizeof(struct krnl_sockaddr_in))
    {
        rc = (u64)-err_inval;
        goto cleanup;
    }
    struct krnl_sockaddr_in sin;
    if (uaccess__from_user(&sin, (const void *)arg2, sizeof(sin)) != 0)
    {
        rc = (u64)-err_fault;
        goto cleanup;
    }
    if (sin.sin_family_ != KRNL_AF_INET)
    {
        rc = (u64)-err_afnosupport;
        goto cleanup;
    }
    u32 dip = sin.sin_addr_;
    u16 dport = net__ntohs(sin.sin_port_);
    if (dport == 0)
    {
        rc = (u64)-err_inval;
        goto cleanup;
    }
    if (ks->type_ == KRNL_SOCK_DGRAM)
    {
        irq_flags_t kflags;
        spin_lock_irqsave(&ks->lock__, &kflags);
        int cur_idx = ks->net_idx_;
        u32 cur_gen = ks->net_gen_;
        u16 lport = ks->local_port_;
        bool is_reuse = ks->is_reuseaddr_;
        spin_unlock_irqrestore(&ks->lock__, kflags);
        if (cur_idx < 0)
        {
            u32 new_gen = 0;
            int b = udp__sock_bind_ex(-1, 0, lport, is_reuse, &new_gen);
            if (b < 0)
            {
                rc = (u64)b;
                goto cleanup;
            }
            spin_lock_irqsave(&ks->lock__, &kflags);
            if (ks->net_idx_ < 0)
            {
                ks->net_idx_ = b;
                ks->net_gen_ = new_gen;
                ks->is_bound_ = true;
                ks->local_port_ = udp__sock_fetch_port(b, new_gen);
                cur_idx = b;
                cur_gen = new_gen;
                spin_unlock_irqrestore(&ks->lock__, kflags);
            }
            else
            {
                cur_idx = ks->net_idx_;
                cur_gen = ks->net_gen_;
                spin_unlock_irqrestore(&ks->lock__, kflags);
                udp__sock_close(b, new_gen);
            }
        }
        udp__sock_set_peer(cur_idx, cur_gen, dip, dport);
        spin_lock_irqsave(&ks->lock__, &kflags);
        ks->remote_ip_ = dip;
        ks->remote_port_ = dport;
        ks->is_connected_ = true;
        spin_unlock_irqrestore(&ks->lock__, kflags);
        rc = 0;
        goto cleanup;
    }
    irq_flags_t kflags;
    spin_lock_irqsave(&ks->lock__, &kflags);
    if (ks->net_idx_ >= 0)
    {
        bool in_prog = ks->has_conn_in_prog_;
        int cur_idx = ks->net_idx_;
        u32 cur_gen = ks->net_gen_;
        spin_unlock_irqrestore(&ks->lock__, kflags);
        if (in_prog)
        {
            int st = tcp__sock_poll_state(cur_idx, cur_gen);
            if (st & POLLERR_BIT)
            {
                int e = tcp__sock_fetch_so_error(cur_idx, cur_gen, true);
                spin_lock_irqsave(&ks->lock__, &kflags);
                if (ks->net_idx_ == cur_idx && ks->net_gen_ == cur_gen)
                {
                    ks->net_idx_ = -1;
                    ks->net_gen_ = 0;
                    ks->has_conn_in_prog_ = false;
                    ks->is_connected_ = false;
                }
                spin_unlock_irqrestore(&ks->lock__, kflags);
                tcp__sock_close(cur_idx, cur_gen);
                rc = (u64)-(e > 0 ? e : err_connrefused);
                goto cleanup;
            }
            if (st & POLLOUT_BIT)
            {
                spin_lock_irqsave(&ks->lock__, &kflags);
                ks->has_conn_in_prog_ = false;
                ks->is_connected_ = true;
                spin_unlock_irqrestore(&ks->lock__, kflags);
                rc = 0;
                goto cleanup;
            }
            rc = (u64)-err_already;
            goto cleanup;
        }
        rc = (u64)-err_isconn;
        goto cleanup;
    }
    u16 conn_lport = ks->local_port_;
    spin_unlock_irqrestore(&ks->lock__, kflags);
    u32 gen = 0;
    int idx = tcp__sock_connect(dip, dport, conn_lport, &gen);
    if (idx < 0)
    {
        rc = (u64)idx;
        goto cleanup;
    }
    spin_lock_irqsave(&ks->lock__, &kflags);
    if (ks->net_idx_ >= 0)
    {
        spin_unlock_irqrestore(&ks->lock__, kflags);
        tcp__sock_close(idx, gen);
        rc = (u64)-err_isconn;
        goto cleanup;
    }
    ks->net_idx_ = idx;
    ks->net_gen_ = gen;
    ks->remote_ip_ = dip;
    ks->remote_port_ = dport;
    tcp__sock_fetch_addr(idx, gen, false, &ks->local_ip_, &ks->local_port_);
    spin_unlock_irqrestore(&ks->lock__, kflags);
    if (node->flags_ & O_NONBLOCK)
    {
        net__poll();
        int st = tcp__sock_poll_state(idx, gen);
        if (st & POLLOUT_BIT)
        {
            spin_lock_irqsave(&ks->lock__, &kflags);
            ks->is_connected_ = true;
            spin_unlock_irqrestore(&ks->lock__, kflags);
            rc = 0;
            goto cleanup;
        }
        if (st & POLLERR_BIT)
        {
            int e = tcp__sock_fetch_so_error(idx, gen, true);
            spin_lock_irqsave(&ks->lock__, &kflags);
            if (ks->net_idx_ == idx && ks->net_gen_ == gen)
            {
                ks->net_idx_ = -1;
                ks->net_gen_ = 0;
                ks->is_connected_ = false;
                ks->has_conn_in_prog_ = false;
            }
            spin_unlock_irqrestore(&ks->lock__, kflags);
            tcp__sock_close(idx, gen);
            rc = (u64)-(e > 0 ? e : err_connrefused);
            goto cleanup;
        }
        spin_lock_irqsave(&ks->lock__, &kflags);
        ks->has_conn_in_prog_ = true;
        spin_unlock_irqrestore(&ks->lock__, kflags);
        rc = (u64)-err_inprogress;
        goto cleanup;
    }
    u64 start = timer_ticks__;
    while ((timer_ticks__ - start) < 2500)
    {
        u64 seen_gen = net__fetch_gen();
        net__poll();
        int st = tcp__sock_poll_state(idx, gen);
        if (st & POLLERR_BIT)
        {
            int e = tcp__sock_fetch_so_error(idx, gen, true);
            spin_lock_irqsave(&ks->lock__, &kflags);
            if (ks->net_idx_ == idx && ks->net_gen_ == gen)
            {
                ks->net_idx_ = -1;
                ks->net_gen_ = 0;
                ks->is_connected_ = false;
                ks->has_conn_in_prog_ = false;
            }
            spin_unlock_irqrestore(&ks->lock__, kflags);
            tcp__sock_close(idx, gen);
            rc = (u64)-(e > 0 ? e : err_connrefused);
            goto cleanup;
        }
        if (st & POLLOUT_BIT)
        {
            spin_lock_irqsave(&ks->lock__, &kflags);
            ks->is_connected_ = true;
            spin_unlock_irqrestore(&ks->lock__, kflags);
            rc = 0;
            goto cleanup;
        }
        if (has_sock_signal())
        {
            spin_lock_irqsave(&ks->lock__, &kflags);
            if (ks->net_idx_ == idx && ks->net_gen_ == gen)
                ks->has_conn_in_prog_ = true;
            spin_unlock_irqrestore(&ks->lock__, kflags);
            rc = (u64)-err_intr;
            goto cleanup;
        }
        net__wait_gen(seen_gen, true, timer_ticks__ + 5ULL);
    }
    spin_lock_irqsave(&ks->lock__, &kflags);
    if (ks->net_idx_ == idx && ks->net_gen_ == gen)
    {
        ks->net_idx_ = -1;
        ks->net_gen_ = 0;
        ks->is_connected_ = false;
        ks->has_conn_in_prog_ = false;
    }
    spin_unlock_irqrestore(&ks->lock__, kflags);
    tcp__sock_close(idx, gen);
    rc = (u64)-err_timedout;
cleanup:
    vfs__rel_node(node);
    return rc;
}
u64 sys_sendto_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct sys_sendto_args kargs;
    if (uaccess__from_user(&kargs, (const void *)arg1, sizeof(kargs)) != 0)
        return (u64)-err_fault;
    struct vfs_node *snode = 0;
    int serr = -err_badf;
    if (!sock__fetch_by_fd(kargs.fd_, &snode, &serr) || !snode)
        return (u64)serr;
    if (kargs.len_ > 65535ULL)
        kargs.len_ = 65535ULL;
    if (kargs.len_ > 0 && !is_user_ptr_valid(kargs.buf_, kargs.len_))
    {
        vfs__rel_node(snode);
        return (u64)-err_fault;
    }
    bool has_dest = false;
    u32 dip = 0;
    u16 dport = 0;
    if (kargs.dest_addr_ && kargs.addrlen_ >= sizeof(struct krnl_sockaddr_in))
    {
        struct krnl_sockaddr_in sin;
        if (uaccess__from_user(&sin, kargs.dest_addr_, sizeof(sin)) != 0)
        {
            vfs__rel_node(snode);
            return (u64)-err_fault;
        }
        if (sin.sin_family_ != KRNL_AF_INET)
        {
            vfs__rel_node(snode);
            return (u64)-err_afnosupport;
        }
        dip = sin.sin_addr_;
        dport = net__ntohs(sin.sin_port_);
        has_dest = true;
    }
    if (kargs.len_ == 0)
    {
        int r0 = sock__send_core(snode, (const u8 *)"", 0, kargs.flags_, has_dest, dip, dport);
        vfs__rel_node(snode);
        return (u64)r0;
    }
    u8 *kbuf = (u8 *)malloc_kern(kargs.len_);
    if (!kbuf)
    {
        vfs__rel_node(snode);
        return (u64)-err_nomem;
    }
    if (uaccess__from_user(kbuf, kargs.buf_, kargs.len_) != 0)
    {
        mfree_kern(kbuf);
        vfs__rel_node(snode);
        return (u64)-err_fault;
    }
    int res = sock__send_core(snode, kbuf, (int)kargs.len_, kargs.flags_, has_dest, dip, dport);
    mfree_kern(kbuf);
    vfs__rel_node(snode);
    return (u64)res;
}
u64 sys_recvfrom_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct sys_recvfrom_args kargs;
    if (uaccess__from_user(&kargs, (const void *)arg1, sizeof(kargs)) != 0)
        return (u64)-err_fault;
    struct vfs_node *snode = 0;
    int serr = -err_badf;
    if (!sock__fetch_by_fd(kargs.fd_, &snode, &serr) || !snode)
        return (u64)serr;
    if (kargs.len_ == 0)
    {
        vfs__rel_node(snode);
        return 0;
    }
    if (kargs.len_ > 65535ULL)
        kargs.len_ = 65535ULL;
    if (!kargs.buf_)
    {
        vfs__rel_node(snode);
        return (u64)-err_fault;
    }
    u8 *kbuf = (u8 *)malloc_kern(kargs.len_);
    if (!kbuf)
    {
        vfs__rel_node(snode);
        return (u64)-err_nomem;
    }
    u32 sip = 0;
    u16 sport = 0;
    int res = sock__recv_core(snode, kbuf, (int)kargs.len_, kargs.flags_, &sip, &sport);
    vfs__rel_node(snode);
    if (res > 0)
    {
        if (uaccess__to_user(kargs.buf_, kbuf, (u64)res) != 0)
        {
            mfree_kern(kbuf);
            return (u64)-err_fault;
        }
    }
    mfree_kern(kbuf);
    if (res >= 0 && kargs.src_addr_ && kargs.addrlen_)
    {
        u32 ulen = 0;
        if (uaccess__from_user(&ulen, kargs.addrlen_, sizeof(u32)) != 0)
            return (u64)-err_fault;
        struct krnl_sockaddr_in sin;
        memset(&sin, 0, sizeof(sin));
        sin.sin_family_ = KRNL_AF_INET;
        sin.sin_port_ = net__htons(sport);
        sin.sin_addr_ = sip;
        u32 to_copy = ulen < sizeof(sin) ? ulen : (u32)sizeof(sin);
        if (to_copy > 0 && uaccess__to_user(kargs.src_addr_, &sin, to_copy) != 0)
            return (u64)-err_fault;
        u32 full_len = (u32)sizeof(sin);
        uaccess__to_user(kargs.addrlen_, &full_len, sizeof(u32));
    }
    return (u64)res;
}

// end