// usb_internal.h
// last updated: 21/12/2026
#pragma once
#include "drivers/xhci.h"
#include "core/lock.h"
#define XHCI_MAX_CTRLS 4
#define XHCI_MAX_DEVS 32
#define XHCI_RING_TRBS 256
#define XHCI_MAX_HUB_DEPTH 4
#define XHCI_TRB_NORMAL 1U
#define XHCI_TRB_SETUP 2U
#define XHCI_TRB_DATA 3U
#define XHCI_TRB_STATUS 4U
#define XHCI_TRB_LINK 6U
#define XHCI_TRB_ENABLE_SLOT 9U
#define XHCI_TRB_DISABLE_SLOT 10U
#define XHCI_TRB_ADDR_DEV 11U
#define XHCI_TRB_CFG_EP 12U
#define XHCI_TRB_EVAL_CTX 13U
#define XHCI_TRB_RESET_EP 14U
#define XHCI_TRB_STOP_EP 15U
#define XHCI_TRB_SET_TR_DEQ 16U
#define XHCI_TRB_XFER_EVT 32U
#define XHCI_TRB_CMD_EVT 33U
#define XHCI_TRB_PORT_EVT 34U
#define XHCI_CC_SUCCESS 1U
#define XHCI_CC_STALL 6U
#define XHCI_CC_SHORT_PKT 13U
#define USB_SPEED_FS 1U
#define USB_SPEED_LS 2U
#define USB_SPEED_HS 3U
#define USB_SPEED_SS 4U
#define USB_SPEED_SSP 5U
struct xhci_trb
{
    volatile u64 param_;
    volatile u32 status_;
    volatile u32 ctrl_;
} __attribute__((packed));
struct xhci_erst_ent
{
    u64 base_;
    u32 size_;
    u32 rsvd_;
} __attribute__((packed));
struct xhci_ring
{
    struct xhci_trb *trbs_;
    u32 enq_;
    u8 pcs_;
};
struct xhci_ctrl;
struct xhci_usb_dev
{
    bool is_used_;
    bool is_kbd_;
    bool is_msc_;
    bool is_hub_;
    struct xhci_ctrl *ctrl_;
    u8 slot_id_;
    u8 port_;
    u8 root_port_;
    u8 parent_hub_slot_;
    u8 tt_slot_;
    u8 tt_port_;
    u8 depth_;
    u32 route_str_;
    u8 speed_;
    u16 vendor_id_;
    u16 product_id_;
    u8 dev_class_;
    u8 *out_ctx_;
    u8 *in_ctx_;
    u8 *ctrl_dma_;
    struct xhci_ring ep0_ring_;
    // hid keyboard fields
    u8 kbd_if_;
    u8 kbd_dci_;
    u16 kbd_mps_;
    u8 kbd_prev_keys_[6];
    u8 kbd_leds_;
    bool has_led_dirty_;
    bool kbd_needs_reset_;
    u8 kbd_err_cnt_;
    bool is_caps_;
    bool is_numlock_;
    bool is_scroll_;
    u8 kbd_rep_key_;
    u8 kbd_rep_mod_;
    u64 kbd_rep_next_us_;
    struct xhci_ring kbd_ring_;
    u8 *kbd_buf_;
    // mass storage bot fields
    u8 msc_if_;
    u8 msc_lun_;
    u8 bulk_in_ep_;
    u8 bulk_out_ep_;
    u8 bulk_in_dci_;
    u8 bulk_out_dci_;
    u16 bulk_in_mps_;
    u16 bulk_out_mps_;
    struct xhci_ring bulk_in_ring_;
    struct xhci_ring bulk_out_ring_;
    u64 sectors_;
    u64 sectors_512_;
    u32 sect_sz_;
    int blk_drive_;
    u32 gen_;
    u8 *msc_dma_;
    u32 cbw_tag_;
    // hub fields
    u8 hub_ports_;
    u8 hub_ttt_;
    u16 hub_pwr_ms_;
    u32 hub_port_mask_;
};
struct xhci_ctrl
{
    volatile u8 *cap_;
    volatile u8 *op_;
    volatile u8 *rt_;
    volatile u32 *db_;
    u64 bar_sz_;
    u32 csz_;
    bool has_ac64_;
    u8 max_slots_;
    u8 max_ports_;
    u64 *dcbaa_;
    struct xhci_ring cmd_ring_;
    struct xhci_trb *evt_ring_;
    struct xhci_erst_ent *erst_;
    u32 evt_deq_;
    u8 evt_ccs_;
    volatile u64 hotplug_mask_[4];
    u64 last_hub_poll_us_;
    int deferred_unreg_[XHCI_MAX_DEVS];
    int deferred_unreg_cnt_;
    smp_spinlock_t lock_;
    struct xhci_usb_dev devs_[XHCI_MAX_DEVS];
};
static inline u32 xhci__r32(volatile u8 *b, u32 off)
{
    return *(volatile u32 *)(b + off);
}
static inline void xhci__w32(volatile u8 *b, u32 off, u32 v)
{
    *(volatile u32 *)(b + off) = v;
}
static inline void xhci__w64(volatile u8 *b, u32 off, u64 v)
{
    *(volatile u32 *)(b + off) = (u32)(v & 0xFFFFFFFFU);
    *(volatile u32 *)(b + off + 4U) = (u32)(v >> 32);
}
static inline volatile u32 *xhci__ctx_ptr(u8 *base, int idx, u32 csz)
{
    return (volatile u32 *)(base + (u64)idx * csz);
}
void *xhci__alloc_dma(struct xhci_ctrl *c, int pages);
void xhci__free_dma(void *ptr, int pages);
void xhci__flush_deferred_unreg(struct xhci_ctrl *c);
bool xhci__ring_init(struct xhci_ctrl *c, struct xhci_ring *r);
u64 xhci__ring_push(struct xhci_ring *r, u64 param, u32 status, u32 ctrl);
void xhci__ring_db(struct xhci_ctrl *c, u8 slot_id, u32 target);
bool xhci__wait_evt(struct xhci_ctrl *c, u32 want_type, u8 want_slot, u8 want_ep, u64 want_trb, u64 timeout_us, struct xhci_trb *out_ev, u8 *out_cc);
u8 xhci__enable_slot(struct xhci_ctrl *c);
void xhci__disable_slot(struct xhci_ctrl *c, u8 slot_id);
bool xhci__reset_ep(struct xhci_ctrl *c, u8 slot_id, u8 dci, struct xhci_ring *r);
bool xhci__stop_ep(struct xhci_ctrl *c, u8 slot_id, u8 dci, struct xhci_ring *r);
void xhci__setup_ep_ctx(volatile u32 *ep, u8 ep_type, u16 mps, u32 interval, u64 ring_phys, u16 avg_trb);
bool xhci__ctrl_xfer(struct xhci_usb_dev *d, u8 req_type, u8 req, u16 val, u16 idx, u16 len, void *data, bool dir_in);
bool xhci__bulk_xfer(struct xhci_usb_dev *d, bool is_in, void *buf, u32 len, u8 *out_cc, u32 *out_actual);
bool xhci__reset_root_port(struct xhci_ctrl *c, u8 port, u8 *out_speed);
// usb core
bool usb__attach_device(struct xhci_ctrl *c, u8 root_port, u8 port, u8 speed, u8 parent_hub_slot, u8 tt_slot, u8 tt_port, u32 route_str, u8 depth);
void usb__detach_port(struct xhci_ctrl *c, u8 root_port, u8 parent_hub_slot, u8 port);
// usb hid
bool usb_hid__attach(struct xhci_usb_dev *d, u8 if_num, u8 dci, u16 mps, u8 interval);
void usb_hid__on_xfer(struct xhci_usb_dev *d, u8 cc, u32 residual);
void usb_hid__rearm(struct xhci_usb_dev *d);
void usb_hid__poll_housekeeping(struct xhci_ctrl *c);
// usb msc
bool usb_msc__attach(struct xhci_usb_dev *d, u8 if_num, u8 in_ep, u8 in_dci, u16 in_mps, u8 out_ep, u8 out_dci, u16 out_mps);
void usb_msc__detach(struct xhci_usb_dev *d);
// usb hub
bool usb_hub__attach(struct xhci_usb_dev *d);
void usb_hub__poll_ports(struct xhci_ctrl *c);

// end