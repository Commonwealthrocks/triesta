// net.c
// last updated: 23/12/2026
#include "net.h"
#include "arp.h"
#include "dhcp.h"
#include "ipv4.h"
#include "udp.h"
#include "tcp.h"
#include "arch/smp.h"
#include "core/wait.h"
#include "drivers/netdev.h"
#include "fs/vfs.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "drivers/terminal.h"
u16 net__htons(u16 v)
{
    return (u16)((v >> 8) | (v << 8));
}
u16 net__ntohs(u16 v)
{
    return (u16)((v >> 8) | (v << 8));
}
u32 net__htonl(u32 v)
{
    return ((v & 0xFFU) << 24) | ((v & 0xFF00U) << 8) | ((v & 0xFF0000U) >> 8) | ((v & 0xFF000000U) >> 24);
}
u32 net__ntohl(u32 v)
{
    return ((v & 0xFFU) << 24) | ((v & 0xFF00U) << 8) | ((v & 0xFF0000U) >> 8) | ((v & 0xFF000000U) >> 24);
}
static u32 cur_ip__ = 0;
static u32 cur_subnet__ = 0;
static u32 cur_gw__ = 0;
static u32 cur_dns__ = 0;
static smp_spinlock_t net_raw_lock__ = SMP_SPINLOCK_INIT;
static volatile int net_owner_cpu__ = -1;
static volatile int net_owner_depth__ = 0;
static struct wait_queue net_wq__ = {SMP_SPINLOCK_INIT, 0};
static volatile u64 net_gen__ = 0;
void net__notify(void)
{
    __atomic_add_fetch(&net_gen__, 1ULL, __ATOMIC_RELEASE);
    if (__atomic_load_n(&net_wq__.head_, __ATOMIC_ACQUIRE))
        wq__wake_all(&net_wq__);
    poll__notify();
}
u64 net__fetch_gen(void)
{
    return __atomic_load_n(&net_gen__, __ATOMIC_ACQUIRE);
}
void net__wait_gen(u64 seen_gen, bool has_timeout, u64 wake_tick)
{
    wq__sleep_seq(&net_wq__, &net_gen__, seen_gen, has_timeout, wake_tick);
}
void net__lock(irq_flags_t *out_flags)
{
    irq_flags_t f = irq_save();
    int me = smp__fetch_cpu_id();
    if (net_owner_cpu__ == me)
    {
        net_owner_depth__++;
        *out_flags = f;
        return;
    }
    smp__lock(&net_raw_lock__);
    net_owner_cpu__ = me;
    net_owner_depth__ = 1;
    *out_flags = f;
}
bool net__try_lock(irq_flags_t *out_flags)
{
    irq_flags_t f = irq_save();
    int me = smp__fetch_cpu_id();
    if (net_owner_cpu__ == me)
    {
        net_owner_depth__++;
        *out_flags = f;
        return true;
    }
    if (!__sync_bool_compare_and_swap(&net_raw_lock__, 0, 1))
    {
        irq_restore(f);
        return false;
    }
    net_owner_cpu__ = me;
    net_owner_depth__ = 1;
    *out_flags = f;
    return true;
}
bool net__is_locked_by_me(void)
{
    irq_flags_t f = irq_save();
    bool is_mine = (net_owner_cpu__ == smp__fetch_cpu_id() && net_owner_depth__ > 0);
    irq_restore(f);
    return is_mine;
}
void net__unlock(irq_flags_t saved_flags)
{
    net_owner_depth__--;
    if (net_owner_depth__ <= 0)
    {
        net_owner_depth__ = 0;
        net_owner_cpu__ = -1;
        smp__unlock(&net_raw_lock__);
    }
    irq_restore(saved_flags);
}
u32 net__fetch_ip(void)
{
    return cur_ip__;
}
u32 net__fetch_subnet(void)
{
    return cur_subnet__;
}
u32 net__fetch_gw(void)
{
    return cur_gw__;
}
u32 net__fetch_dns(void)
{
    return cur_dns__;
}
void net__set_ip(u32 ip)
{
    cur_ip__ = ip;
}
void net__set_subnet(u32 subnet)
{
    cur_subnet__ = subnet;
}
void net__set_gw(u32 gw)
{
    cur_gw__ = gw;
}
void net__set_dns(u32 dns)
{
    cur_dns__ = dns;
}
void net__send_eth(const u8 *dest_mac, u16 type, const void *payload, u16 payload_len)
{
    if (!dest_mac || (!payload && payload_len > 0) || payload_len > 1500)
        return;
    u16 frame_len = (u16)(sizeof(struct eth_hdr) + payload_len);
    if (frame_len < 60)
        frame_len = 60;
    if (frame_len > 1536)
        return;
    u8 frame[1536];
    struct eth_hdr *hdr = (struct eth_hdr *)frame;
    for (int i = 0; i < 6; i++)
        hdr->dest_[i] = dest_mac[i];
    netdev__fetch_mac(hdr->src_);
    hdr->type_ = net__htons(type);
    if (payload && payload_len > 0)
        memcpy(frame + sizeof(struct eth_hdr), payload, payload_len);
    u16 used = (u16)(sizeof(struct eth_hdr) + payload_len);
    if (frame_len > used)
        memset(frame + used, 0, frame_len - used);
    netdev__send_pkt(frame, frame_len);
}
static void recv_eth_frame(const void *frame, u16 len)
{
    if (len < sizeof(struct eth_hdr))
        return;
    const struct eth_hdr *hdr = (const struct eth_hdr *)frame;
    u16 type = net__ntohs(hdr->type_);
    u16 payload_len = (u16)(len - sizeof(struct eth_hdr));
    const void *payload = (const u8 *)frame + sizeof(struct eth_hdr);
    if (type == ETH_TYPE_ARP)
        arp__recv(payload, payload_len);
    else if (type == ETH_TYPE_IPV4)
        ipv4__recv(payload, payload_len, false);
}
#define NET_POLL_DEPTH_MAX 4
static u8 poll_buffers__[NET_POLL_DEPTH_MAX][2048];
static int poll_depth__ = 0;
#define LOOPBACK_Q_SIZE 64
struct loopback_pkt
{
    u16 len_;
    u8 data_[1500];
};
static struct loopback_pkt loopback_q__[LOOPBACK_Q_SIZE];
static struct loopback_pkt lb_scratch__[NET_POLL_DEPTH_MAX];
static int loopback_head__ = 0;
static int loopback_tail__ = 0;
void net__loopback_enq(const void *ipv4_pkt, u16 len)
{
    if (!ipv4_pkt || len == 0 || len > 1500)
        return;
    irq_flags_t flags;
    net__lock(&flags);
    int next_tail = (loopback_tail__ + 1) % LOOPBACK_Q_SIZE;
    if (next_tail != loopback_head__)
    {
        loopback_q__[loopback_tail__].len_ = len;
        memcpy(loopback_q__[loopback_tail__].data_, ipv4_pkt, len);
        loopback_tail__ = next_tail;
    }
    net__unlock(flags);
}
// locked: caller must hold net_raw_lock__ via net__lock ->
static void net__poll_locked__(void)
{
    if (poll_depth__ >= NET_POLL_DEPTH_MAX)
        return;
    int depth = poll_depth__++;
    u8 *buf = poll_buffers__[depth];
    int rx_budget = 32;
    int len;
    while (rx_budget-- > 0 && (len = netdev__poll_pkt(buf, 2048U)) > 0)
    {
        if (len <= 2048)
            recv_eth_frame(buf, (u16)len);
    }
    int lb_limit = LOOPBACK_Q_SIZE;
    while (loopback_head__ != loopback_tail__ && lb_limit-- > 0)
    {
        lb_scratch__[depth] = loopback_q__[loopback_head__];
        loopback_head__ = (loopback_head__ + 1) % LOOPBACK_Q_SIZE;
        ipv4__recv(lb_scratch__[depth].data_, lb_scratch__[depth].len_, true);
    }
    tcp__poll_all();
    lb_limit = LOOPBACK_Q_SIZE;
    while (loopback_head__ != loopback_tail__ && lb_limit-- > 0)
    {
        lb_scratch__[depth] = loopback_q__[loopback_head__];
        loopback_head__ = (loopback_head__ + 1) % LOOPBACK_Q_SIZE;
        ipv4__recv(lb_scratch__[depth].data_, lb_scratch__[depth].len_, true);
    }
    poll_depth__--;
}
void net__drain_loopback(void)
{
    irq_flags_t flags;
    net__lock(&flags);
    if (poll_depth__ < NET_POLL_DEPTH_MAX && loopback_head__ != loopback_tail__)
    {
        int depth = poll_depth__++;
        int lb_limit = LOOPBACK_Q_SIZE;
        while (loopback_head__ != loopback_tail__ && lb_limit-- > 0)
        {
            lb_scratch__[depth] = loopback_q__[loopback_head__];
            loopback_head__ = (loopback_head__ + 1) % LOOPBACK_Q_SIZE;
            ipv4__recv(lb_scratch__[depth].data_, lb_scratch__[depth].len_, true);
        }
        poll_depth__--;
    }
    net__unlock(flags);
}
void net__poll(void)
{
    irq_flags_t flags;
    net__lock(&flags);
    net__poll_locked__();
    net__unlock(flags);
}
void net__poll_try(void)
{
    irq_flags_t flags;
    if (!net__try_lock(&flags))
        return;
    net__poll_locked__();
    net__unlock(flags);
}
static void net__ip_to_str(u32 ip, char *out)
{
    u8 b[4] = {(u8)(ip & 0xFFU), (u8)((ip >> 8) & 0xFFU), (u8)((ip >> 16) & 0xFFU), (u8)((ip >> 24) & 0xFFU)};
    int p = 0;
    for (int i = 0; i < 4; i++)
    {
        if (b[i] >= 100U)
            out[p++] = (char)('0' + (b[i] / 100U));
        if (b[i] >= 10U)
            out[p++] = (char)('0' + ((b[i] / 10U) % 10U));
        out[p++] = (char)('0' + (b[i] % 10U));
        if (i < 3)
            out[p++] = '.';
    }
    out[p] = '\0';
}
void net__init_stack(void)
{
    arp__init();
    udp__init();
    tcp__init();
}
bool net__dhcp_acquire(void)
{
    if (dhcp__acquire())
    {
        char ip_s[20];
        net__ip_to_str(net__fetch_ip(), ip_s);
        term__print("ntwrk: network stack initialized (dhcp: ");
        term__print(ip_s);
        term__print(")\n");
        return true;
    }
    return false;
}
void net__init(void)
{
    net__init_stack();
    if (net__dhcp_acquire())
        return;
    // fallback to qemu slirp default network config
    net__set_ip(IP4(10, 0, 2, 15));
    net__set_subnet(IP4(255, 255, 255, 0));
    net__set_gw(IP4(10, 0, 2, 2));
    net__set_dns(IP4(10, 0, 2, 3));
    term__print("ntwrk: network stack initialized (static: 10.0.2.15)\n");
}

// end