// tcp_internal.h
// last updated: 26/12/2026
#pragma once
#include "net/tcp.h"
#include "net/net.h"
#include "posix/errno.h"
#include "crypto/random.h"
#include "core/task.h"
#define MAX_TCP_SOCKETS 256
#define TCP_RX_BUF_SIZE 32768
#define TCP_TX_BUF_SIZE 32768
enum tcp_state
{
    _tcp_closed = 0,
    _tcp_syn_sent = 1,
    _tcp_established = 2,
    _tcp_fin_wait_1 = 3,
    _tcp_fin_wait_2 = 4,
    _tcp_time_wait = 5,
    _tcp_close_wait = 6,
    _tcp_last_ack = 7,
    _tcp_listen = 8,
    _tcp_syn_received = 9,
    _tcp_closing = 10
};
struct tcp_socket
{
    bool is_in_use_;
    u32 gen_;
    enum tcp_state state_;
    u32 owner_uid_;
    u32 local_ip_;
    u16 local_port_;
    u32 remote_ip_;
    u16 remote_port_;
    u32 seq_num_;
    u32 ack_num_;
    u8 rx_buf_[TCP_RX_BUF_SIZE];
    int rx_head_;
    int rx_tail_;
    u8 tx_buf_[TCP_TX_BUF_SIZE];
    int tx_head_;
    int tx_tail_;
    int tx_nxt_;
    u32 tx_nxt_seq_;
    u64 last_tx_time_;
    int retransmits_;
    u16 remote_window_;
    u8 persist_probes_;
    u64 last_persist_time_;
    int parent_listener_;
    bool is_accepted_;
    bool is_shut_rd_;
    bool is_shut_wr_;
    bool has_fin_pending_;
    int so_error_;
    bool has_reset_rx_;
    bool is_orphaned_;
};
// locked: protected by net__lock ->
extern struct tcp_socket *tcp_sockets__;
extern u32 tcp_next_gen__;
extern volatile u64 timer_ticks__;
bool is_tcp_owner(const struct tcp_socket *sock);
u16 tcp__alloc_ephem_port__(void);
u32 tcp__mk_isn(void);
bool is_tcp_cksum_valid(u32 src_ip, u32 dest_ip, const void *tcp_pkt, u16 tcp_len);
bool tcp__send_raw(u32 local_ip, u32 remote_ip, u16 local_port, u16 remote_port, u32 seq_num, u32 ack_num, u16 window_size, u8 flags, const void *data, u16 data_len);
bool tcp__send_seg(struct tcp_socket *sock, u8 flags, const void *data, u16 data_len);
void tcp__poll_sock__(struct tcp_socket *sock);
void tcp__abort_listen_children_locked(int listener_idx);

// end