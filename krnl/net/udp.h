// udp.h
// last updated: 27/12/2026
#pragma once
#include "types.h"
#include "net/ipv4.h"
struct udp_hdr
{
    u16 src_port_;
    u16 dest_port_;
    u16 length_;
    u16 checksum_;
} __attribute__((packed));
void udp__init(void);
void udp__recv(const struct ipv4_hdr *ip, const void *payload, u16 len);
void udp__send(u32 dest_ip, u16 dest_port, u16 src_port, const void *data, u16 len);
i64 udp__sys_bind(u16 port);
i64 udp__sys_recv(i64 sock_idx, void *out_buf, u16 max_len, u32 *out_src_ip, u16 *out_src_port);
void udp__sys_close(i64 sock_idx);
i64 udp__sys_send(u32 dest_ip, u16 dest_port, u16 src_port, const void *buf, u16 len);
int udp__sock_bind(int existing_idx, u32 existing_gen, u16 port, u32 *out_gen);
int udp__sock_bind_ex(int existing_idx, u32 existing_gen, u16 port, bool is_reuseaddr, u32 *out_gen);
void udp__sock_set_peer(int idx, u32 gen, u32 peer_ip, u16 peer_port);
void udp__sock_set_reuse(int idx, u32 gen, bool is_reuseaddr);
int udp__sock_recv_nb(int idx, u32 gen, void *out_buf, u16 max_len, u32 *out_src_ip, u16 *out_src_port, bool is_peek);
int udp__sock_poll_state(int idx, u32 gen);
void udp__sock_close(int idx, u32 gen);
u16 udp__sock_fetch_port(int idx, u32 gen);
int udp__sock_rx_avail(int idx, u32 gen);

// end