// dhcp.c
// last updated: 15/12/2026
#include "net/dhcp.h"
#include "net/net.h"
#include "net/udp.h"
#include "arch/tsc.h"
#include "drivers/netdev.h"
#include "crypto/random.h"
#include "dlib/string.h"
#define DHCP_CLIENT_PORT 68
#define DHCP_SERVER_PORT 67
#define DHCP_MAGIC_COOKIE 0x63538263U
#define DHCP_STATE_IDLE 0
#define DHCP_STATE_DISCOVER 1
#define DHCP_STATE_REQUEST 2
#define DHCP_STATE_BOUND 3
struct dhcp_pkt
{
    u8 op_;
    u8 htype_;
    u8 hlen_;
    u8 hops_;
    u32 xid_;
    u16 secs_;
    u16 flags_;
    u32 ciaddr_;
    u32 yiaddr_;
    u32 siaddr_;
    u32 giaddr_;
    u8 chaddr_[16];
    u8 sname_[64];
    u8 file_[128];
    u8 options_[312];
} __attribute__((packed));
static volatile int dhcp_state__ = DHCP_STATE_IDLE;
static u32 dhcp_xid__ = 0;
static u32 dhcp_offer_ip__ = 0;
static u32 dhcp_server_id__ = 0;
static u32 dhcp_mask__ = 0;
static u32 dhcp_gw__ = 0;
static u32 dhcp_dns__ = 0;
static int dhcp_append_opt(u8 *opts, int pos, int cap, u8 code, u8 len, const void *val)
{
    if (pos + 2 + (int)len > cap)
        return pos;
    opts[pos++] = code;
    opts[pos++] = len;
    if (len > 0 && val)
        memcpy(opts + pos, val, len);
    return pos + (int)len;
}
static int dhcp_build_req(struct dhcp_pkt *pkt, u8 msg_type, u32 req_ip, u32 srv_id, const u8 *mac)
{
    memset(pkt, 0, sizeof(*pkt));
    pkt->op_ = 1;
    pkt->htype_ = 1;
    pkt->hlen_ = 6;
    pkt->xid_ = dhcp_xid__;
    pkt->flags_ = net__htons(0x8000U);
    memcpy(pkt->chaddr_, mac, 6);
    pkt->options_[0] = 99;
    pkt->options_[1] = 130;
    pkt->options_[2] = 83;
    pkt->options_[3] = 99;
    int pos = 4;
    pos = dhcp_append_opt(pkt->options_, pos, (int)sizeof(pkt->options_), 53, 1, &msg_type);
    if (msg_type == 3 && req_ip != 0)
        pos = dhcp_append_opt(pkt->options_, pos, (int)sizeof(pkt->options_), 50, 4, &req_ip);
    if (msg_type == 3 && srv_id != 0)
        pos = dhcp_append_opt(pkt->options_, pos, (int)sizeof(pkt->options_), 54, 4, &srv_id);
    u8 param_req[3] = {1, 3, 6};
    pos = dhcp_append_opt(pkt->options_, pos, (int)sizeof(pkt->options_), 55, 3, param_req);
    if (pos < (int)sizeof(pkt->options_))
        pkt->options_[pos++] = 255;
    return 240 + pos;
}
static bool is_valid_dhcp_unicast(u32 ip)
{
    if (ip == 0 || ip == 0xFFFFFFFFU)
        return false;
    u8 first = (u8)(ip & 0xFFU);
    if (first == 0 || first == 127 || first >= 224)
        return false;
    return true;
}
bool dhcp__rx_hook(const u8 *data, u16 len)
{
    if (dhcp_state__ != DHCP_STATE_DISCOVER && dhcp_state__ != DHCP_STATE_REQUEST)
        return false;
    if (!data || len < 244U)
        return false;
    const struct dhcp_pkt *p = (const struct dhcp_pkt *)data;
    if (p->op_ != 2 || p->xid_ != dhcp_xid__)
        return false;
    if (p->options_[0] != 99 || p->options_[1] != 130 || p->options_[2] != 83 || p->options_[3] != 99)
        return false;
    u8 mac[6];
    netdev__fetch_mac(mac);
    if (memcmp(p->chaddr_, mac, 6) != 0)
        return false;
    u8 msg_type = 0;
    u32 srv_id = p->siaddr_;
    u32 mask = 0;
    u32 gw = 0;
    u32 dns = 0;
    u16 opt_len = (u16)(len - 240U);
    for (u16 i = 4; i < opt_len;)
    {
        u8 code = p->options_[i++];
        if (code == 0)
            continue;
        if (code == 255)
            break;
        if (i >= opt_len)
            break;
        u8 olen = p->options_[i++];
        if (i + olen > opt_len)
            break;
        if (code == 53 && olen >= 1)
            msg_type = p->options_[i];
        else if (code == 54 && olen == 4)
            memcpy(&srv_id, &p->options_[i], 4);
        else if (code == 1 && olen == 4)
            memcpy(&mask, &p->options_[i], 4);
        else if (code == 3 && olen >= 4)
            memcpy(&gw, &p->options_[i], 4);
        else if (code == 6 && olen >= 4)
            memcpy(&dns, &p->options_[i], 4);
        i = (u16)(i + olen);
    }
    if (msg_type == 2 && dhcp_state__ == DHCP_STATE_DISCOVER && is_valid_dhcp_unicast(p->yiaddr_))
    {
        dhcp_offer_ip__ = p->yiaddr_;
        dhcp_server_id__ = is_valid_dhcp_unicast(srv_id) ? srv_id : 0U;
        dhcp_mask__ = mask;
        dhcp_gw__ = is_valid_dhcp_unicast(gw) ? gw : 0U;
        dhcp_dns__ = is_valid_dhcp_unicast(dns) ? dns : 0U;
        dhcp_state__ = DHCP_STATE_REQUEST;
    }
    else if (msg_type == 5 && dhcp_state__ == DHCP_STATE_REQUEST && is_valid_dhcp_unicast(p->yiaddr_))
    {
        if (dhcp_server_id__ != 0 && srv_id != 0 && srv_id != dhcp_server_id__)
            return true;
        dhcp_offer_ip__ = p->yiaddr_;
        if (mask != 0)
            dhcp_mask__ = mask;
        if (is_valid_dhcp_unicast(gw))
            dhcp_gw__ = gw;
        if (is_valid_dhcp_unicast(dns))
            dhcp_dns__ = dns;
        dhcp_state__ = DHCP_STATE_BOUND;
    }
    return true;
}
bool dhcp__acquire(void)
{
    if (!netdev__fetch_active())
        return false;
    u8 mac[6];
    netdev__fetch_mac(mac);
    csprng__fetch_bytes(&dhcp_xid__, sizeof(dhcp_xid__));
    if (dhcp_xid__ == 0)
        dhcp_xid__ = 0x54524945U;
    dhcp_offer_ip__ = 0;
    dhcp_server_id__ = 0;
    dhcp_mask__ = 0;
    dhcp_gw__ = 0;
    dhcp_dns__ = 0;
    dhcp_state__ = DHCP_STATE_DISCOVER;
    net__set_ip(0);
    net__set_subnet(0);
    net__set_gw(0);
    net__set_dns(0);
    struct dhcp_pkt pkt;
    int dlen = dhcp_build_req(&pkt, 1, 0, 0, mac);
    udp__send(0xFFFFFFFFU, DHCP_SERVER_PORT, DHCP_CLIENT_PORT, &pkt, (u16)dlen);
    bool sent_req = false;
    for (int step = 0; step < 60; step++)
    {
        net__poll();
        if (dhcp_state__ == DHCP_STATE_REQUEST && !sent_req)
        {
            int rlen = dhcp_build_req(&pkt, 3, dhcp_offer_ip__, dhcp_server_id__, mac);
            udp__send(0xFFFFFFFFU, DHCP_SERVER_PORT, DHCP_CLIENT_PORT, &pkt, (u16)rlen);
            sent_req = true;
        }
        if (dhcp_state__ == DHCP_STATE_BOUND)
        {
            net__set_ip(dhcp_offer_ip__);
            net__set_subnet(dhcp_mask__ ? dhcp_mask__ : IP4(255, 255, 255, 0));
            net__set_gw(dhcp_gw__ ? dhcp_gw__ : IP4(10, 0, 2, 2));
            net__set_dns(dhcp_dns__ ? dhcp_dns__ : IP4(10, 0, 2, 3));
            dhcp_state__ = DHCP_STATE_IDLE;
            return true;
        }
        if (step == 25 && dhcp_state__ == DHCP_STATE_DISCOVER)
            udp__send(0xFFFFFFFFU, DHCP_SERVER_PORT, DHCP_CLIENT_PORT, &pkt, (u16)dlen);
        tsc__delay_ms(10ULL);
    }
    dhcp_state__ = DHCP_STATE_IDLE;
    return false;
}

// end