// tcp.h
// last updated: 22/12/2026
#pragma once
#include "types.h"
#include "net/ipv4.h"
#define TCP_FIN 0x01
#define TCP_SYN 0x02
#define TCP_RST 0x04
#define TCP_PSH 0x08
#define TCP_ACK 0x10
#define TCP_URG 0x20
struct tcp_hdr
{
    u16 src_port_;
    u16 dest_port_;
    u32 seq_num_;
    u32 ack_num_;
    u8 data_offset_;
    u8 flags_;
    u16 window_size_;
    u16 checksum_;
    u16 urgent_ptr_;
} __attribute__((packed));
struct tcp_pseudo_hdr
{
    u32 src_ip_;
    u32 dest_ip_;
    u8 zeros_;
    u8 proto_;
    u16 tcp_len_;
} __attribute__((packed));
void tcp__recv(const struct ipv4_hdr *ip, const void *payload, u16 len);
void tcp__init(void);
void tcp__poll_all(void);
i64 tcp__sys_connect(u32 dest_ip, u16 dest_port);
i64 tcp__sys_listen(u16 port);
i64 tcp__sys_accept(i64 listen_sock, u32 *out_client_ip, u16 *out_client_port);
i64 tcp__sys_send(i64 sock, const void *data, u16 len);
i64 tcp__sys_recv(i64 sock, void *out_buf, u16 max_len);
i64 tcp__sys_close(i64 sock);
i64 tcp__sys_status(i64 sock);
i64 tcp__sys_rx_avail(i64 sock);
int tcp__sock_connect(u32 dest_ip, u16 dest_port, u16 local_port, u32 *out_gen);
int tcp__sock_listen(u16 port, u32 *out_gen);
int tcp__sock_listen_ip(u32 local_ip, u16 port, u32 *out_gen);
u16 tcp__reserve_ephem_port(void);
int tcp__sock_accept_nb(int listen_idx, u32 listen_gen, u32 *out_client_ip, u16 *out_client_port, u32 *out_gen);
int tcp__sock_send_nb(int idx, u32 gen, const void *data, u16 len, bool is_nonblock);
int tcp__sock_recv_nb(int idx, u32 gen, void *out_buf, u16 max_len, bool is_peek);
int tcp__sock_shutdown(int idx, u32 gen, int how);
void tcp__sock_close(int idx, u32 gen);
int tcp__sock_poll_state(int idx, u32 gen);
int tcp__sock_fetch_addr(int idx, u32 gen, bool is_peer, u32 *out_ip, u16 *out_port);
int tcp__sock_fetch_so_error(int idx, u32 gen, bool should_clear);
int tcp__sock_rx_avail(int idx, u32 gen);
bool is_tcp_port_busy(u16 port);
bool is_tcp_port_busy_ip(u32 local_ip, u16 port);

// end