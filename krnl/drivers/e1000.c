// e1000.c
// last updated: 15/12/2026
#include "e1000.h"
#include "netdev.h"
#include "pci.h"
#include "arch/tsc.h"
#include "crypto/random.h"
#include "drivers/terminal.h"
#include "mm/pmm.h"
#include "mm/vmm.h"
#include "core/io.h"
#include "core/lock.h"
#include "core/serial.h"
#include "net/net.h"
#include "dlib/string.h"
#include "posix/errno.h"
#define E1000_REG_CTRL 0x0000
#define E1000_REG_STATUS 0x0008
#define E1000_REG_EERD 0x0014
#define E1000_REG_ICR 0x00C0
#define E1000_REG_IMS 0x00D0
#define E1000_REG_IMC 0x00D8
#define E1000_REG_IVAR 0x00E4
#define E1000_REG_RDBAL 0x2800
#define E1000_REG_RDBAH 0x2804
#define E1000_REG_RDLEN 0x2808
#define E1000_REG_RDH 0x2810
#define E1000_REG_RDT 0x2818
#define E1000_REG_RCTL 0x0100
#define E1000_REG_TDBAL 0x3800
#define E1000_REG_TDBAH 0x3804
#define E1000_REG_TDLEN 0x3808
#define E1000_REG_TDH 0x3810
#define E1000_REG_TDT 0x3818
#define E1000_REG_TCTL 0x0400
#define E1000_REG_MTA 0x5200
#define E1000_REG_RAL_BASE 0x5400
#define E1000_REG_RAH_BASE 0x5404
#define E1000_NUM_RX_DESC 32
#define E1000_NUM_TX_DESC 8
#define E1000_MAX_PKT_SIZE 2048
#define E1000_RX_PAGES (E1000_NUM_RX_DESC / 2)
#define E1000_TX_PAGES (E1000_NUM_TX_DESC / 2)
static u8 *mmio_base__ = 0;
static u8 mac__[6];
static smp_spinlock_t e1000_lock__ = SMP_SPINLOCK_INIT;
static u8 *ring_page__ = 0;
static struct e1000_rx_desc *rx_descs__ = 0;
static struct e1000_tx_desc *tx_descs__ = 0;
static u8 *rx_pages__[E1000_RX_PAGES];
static u8 *tx_pages__[E1000_TX_PAGES];
static u8 *rx_bufs__[E1000_NUM_RX_DESC];
static u8 *tx_bufs__[E1000_NUM_TX_DESC];
static u16 rx_cur__ = 0;
static u16 tx_cur__ = 0;
static bool is_e1000e__ = false;
static void mmio_write_32(u32 off, u32 val)
{
    if (!mmio_base__)
        return;
    *(volatile u32 *)(mmio_base__ + off) = val;
}
static u32 mmio_read_32(u32 off)
{
    if (!mmio_base__)
        return 0;
    return *(volatile u32 *)(mmio_base__ + off);
}
static u16 e1000__read_eeprom(u8 addr)
{
    u32 cmd = is_e1000e__ ? (1U | ((u32)addr << 2)) : (1U | ((u32)addr << 8));
    u32 done_mask = is_e1000e__ ? 0x02U : 0x10U;
    mmio_write_32(E1000_REG_EERD, cmd);
    u64 start = tsc__fetch_us();
    while (tsc__fetch_us() - start < 20000ULL)
    {
        u32 val = mmio_read_32(E1000_REG_EERD);
        if (val & done_mask)
            return (u16)((val >> 16) & 0xFFFFU);
        __asm__ __volatile__("pause");
    }
    return 0;
}
static void e1000__read_mac(void)
{
    u32 ral = mmio_read_32(E1000_REG_RAL_BASE);
    u32 rah = mmio_read_32(E1000_REG_RAH_BASE);
    if ((rah & 0x80000000U) && (ral != 0 || (rah & 0xFFFFU) != 0))
    {
        mac__[0] = (u8)(ral & 0xFF);
        mac__[1] = (u8)((ral >> 8) & 0xFF);
        mac__[2] = (u8)((ral >> 16) & 0xFF);
        mac__[3] = (u8)((ral >> 24) & 0xFF);
        mac__[4] = (u8)(rah & 0xFF);
        mac__[5] = (u8)((rah >> 8) & 0xFF);
        return;
    }
    u16 tmp = e1000__read_eeprom(0);
    mac__[0] = (u8)(tmp & 0xFF);
    mac__[1] = (u8)(tmp >> 8);
    tmp = e1000__read_eeprom(1);
    mac__[2] = (u8)(tmp & 0xFF);
    mac__[3] = (u8)(tmp >> 8);
    tmp = e1000__read_eeprom(2);
    mac__[4] = (u8)(tmp & 0xFF);
    mac__[5] = (u8)(tmp >> 8);
}
static void e1000__free_rings(void)
{
    for (int i = 0; i < E1000_RX_PAGES; i++)
    {
        if (rx_pages__[i])
        {
            pmm__mfree_page(rx_pages__[i]);
            rx_pages__[i] = 0;
        }
    }
    for (int i = 0; i < E1000_TX_PAGES; i++)
    {
        if (tx_pages__[i])
        {
            pmm__mfree_page(tx_pages__[i]);
            tx_pages__[i] = 0;
        }
    }
    for (int i = 0; i < E1000_NUM_RX_DESC; i++)
        rx_bufs__[i] = 0;
    for (int i = 0; i < E1000_NUM_TX_DESC; i++)
        tx_bufs__[i] = 0;
    if (ring_page__)
    {
        pmm__mfree_page(ring_page__);
        ring_page__ = 0;
    }
    rx_descs__ = 0;
    tx_descs__ = 0;
}
static bool e1000__init_rx(void)
{
    rx_descs__ = (struct e1000_rx_desc *)ring_page__;
    for (int p = 0; p < E1000_RX_PAGES; p++)
    {
        u8 *pg = (u8 *)pmm__malloc_dma32_flags(1, PMM_NO_RECLAIM);
        if (!pg)
            return false;
        rx_pages__[p] = pg;
        rx_bufs__[p * 2] = pg;
        rx_bufs__[p * 2 + 1] = pg + E1000_MAX_PKT_SIZE;
        rx_descs__[p * 2].addr_ = (u64)rx_bufs__[p * 2];
        rx_descs__[p * 2].status_ = 0;
        rx_descs__[p * 2 + 1].addr_ = (u64)rx_bufs__[p * 2 + 1];
        rx_descs__[p * 2 + 1].status_ = 0;
    }
    rx_cur__ = 0;
    u64 phys_addr = (u64)rx_descs__;
    mmio_write_32(E1000_REG_RDBAL, (u32)(phys_addr & 0xFFFFFFFFU));
    mmio_write_32(E1000_REG_RDBAH, (u32)(phys_addr >> 32));
    mmio_write_32(E1000_REG_RDLEN, E1000_NUM_RX_DESC * 16U);
    mmio_write_32(E1000_REG_RDH, 0);
    mmio_write_32(E1000_REG_RDT, E1000_NUM_RX_DESC - 1U);
    mmio_write_32(E1000_REG_RCTL, (1U << 1) | (1U << 4) | (1U << 15) | (1U << 26));
    return true;
}
static bool e1000__init_tx(void)
{
    tx_descs__ = (struct e1000_tx_desc *)(ring_page__ + 1024U);
    for (int p = 0; p < E1000_TX_PAGES; p++)
    {
        u8 *pg = (u8 *)pmm__malloc_dma32_flags(1, PMM_NO_RECLAIM);
        if (!pg)
            return false;
        tx_pages__[p] = pg;
        tx_bufs__[p * 2] = pg;
        tx_bufs__[p * 2 + 1] = pg + E1000_MAX_PKT_SIZE;
    }
    for (int i = 0; i < E1000_NUM_TX_DESC; i++)
    {
        tx_descs__[i].addr_ = (u64)tx_bufs__[i];
        tx_descs__[i].cmd_ = 0;
        tx_descs__[i].status_ = 1;
    }
    tx_cur__ = 0;
    u64 phys_addr = (u64)tx_descs__;
    mmio_write_32(E1000_REG_TDBAL, (u32)(phys_addr & 0xFFFFFFFFU));
    mmio_write_32(E1000_REG_TDBAH, (u32)(phys_addr >> 32));
    mmio_write_32(E1000_REG_TDLEN, E1000_NUM_TX_DESC * 16U);
    mmio_write_32(E1000_REG_TDH, 0);
    mmio_write_32(E1000_REG_TDT, 0);
    mmio_write_32(E1000_REG_TCTL, (1U << 1) | (1U << 3));
    return true;
}
static int e1000__nd_send(void *ctx, const void *data, u16 len)
{
    (void)ctx;
    return e1000__send_pkt(data, len);
}
static int e1000__nd_poll(void *ctx, void *out_buf, usize out_cap)
{
    (void)ctx;
    return e1000__poll_pkt(out_buf, out_cap);
}
static bool e1000__nd_link(void *ctx)
{
    (void)ctx;
    if (!mmio_base__)
        return false;
    return (mmio_read_32(E1000_REG_STATUS) & 0x02U) != 0;
}
static void e1000__irq_fn(void *ctx)
{
    (void)ctx;
    if (!mmio_base__)
        return;
    u32 icr = mmio_read_32(E1000_REG_ICR);
    if (icr == 0)
        return;
    csprng__add_entropy_u64(icr);
    net__poll_try();
}
void e1000__init_dev(u8 bus, u8 slot, u8 func)
{
    if (mmio_base__)
        return;
    u64 bar0_phys = 0;
    u64 map_sz = 0;
    bool is_io = false;
    if (!pci__fetch_bar_size(bus, slot, func, 0, &bar0_phys, &map_sz, &is_io) || is_io || !bar0_phys)
    {
        term__print("err: e1000 BAR0 is invalid or I/O instead of MMIO\n");
        return;
    }
    if (map_sz < 0x5500ULL)
        return;
    if (map_sz > 524288ULL)
        map_sz = 524288ULL;
    u16 dev_id = pci__fetch_cfg16(bus, slot, func, 2);
    is_e1000e__ = (dev_id == 0x10D3U);
    pci__enable_bus_master(bus, slot, func);
    mmio_base__ = (u8 *)vmm__map_mmio(bar0_phys, map_sz);
    if (!mmio_base__)
        return;
    mmio_write_32(E1000_REG_IMC, 0xFFFFFFFFU);
    u32 ctrl = mmio_read_32(E1000_REG_CTRL);
    mmio_write_32(E1000_REG_CTRL, ctrl | (1U << 26));
    u64 rst_start = tsc__fetch_us();
    while (tsc__fetch_us() - rst_start < 50000ULL)
    {
        if (!(mmio_read_32(E1000_REG_CTRL) & (1U << 26)))
            break;
        __asm__ __volatile__("pause");
    }
    tsc__delay_ms(10);
    mmio_write_32(E1000_REG_IMC, 0xFFFFFFFFU);
    (void)mmio_read_32(E1000_REG_ICR);
    ctrl = mmio_read_32(E1000_REG_CTRL);
    ctrl &= ~((1U << 3) | (1U << 7) | (1U << 31));
    ctrl |= (1U << 5) | (1U << 6);
    mmio_write_32(E1000_REG_CTRL, ctrl);
    e1000__read_mac();
    csprng__add_entropy(mac__, 6);
    for (int i = 0; i < 128; i++)
        mmio_write_32(E1000_REG_MTA + (u32)(i * 4), 0);
    ring_page__ = (u8 *)pmm__malloc_dma32_flags(1, PMM_NO_RECLAIM);
    if (!ring_page__ || !e1000__init_rx() || !e1000__init_tx())
    {
        mmio_write_32(E1000_REG_IMC, 0xFFFFFFFFU);
        mmio_write_32(E1000_REG_RCTL, 0);
        mmio_write_32(E1000_REG_TCTL, 0);
        e1000__free_rings();
        mmio_base__ = 0;
        return;
    }
    netdev__register("e1000", is_e1000e__ ? "intel 82574l e1000e" : "intel pro / 1000 gbe", mac__, e1000__nd_send, e1000__nd_poll, e1000__nd_link, 0);
    u8 vec = 0;
    bool is_msi = false;
    if (pci__setup_irq(bus, slot, func, e1000__irq_fn, 0, &vec, &is_msi))
    {
        bool is_msix = is_pci_msix_enabled(bus, slot, func);
        if (is_e1000e__ && is_msix)
        {
            mmio_write_32(E1000_REG_IVAR, 0x80080808U);
            mmio_write_32(E1000_REG_IMS, 0x0150009FU);
        }
        else
        {
            mmio_write_32(E1000_REG_IMS, 0x9FU);
        }
        serial__puts(is_msix ? "e1000: enabled MSI-X IRQ vector " : (is_msi ? "e1000: enabled MSI IRQ vector " : "e1000: enabled IOAPIC IRQ vector "));
        serial__put_dec(vec);
        serial__puts("\n");
    }
}
int e1000__fetch_mac(u8 *out_mac)
{
    if (!mmio_base__)
        return 0;
    for (int i = 0; i < 6; i++)
        out_mac[i] = mac__[i];
    return 1;
}
int e1000__send_pkt(const void *data, u16 len)
{
    if (!mmio_base__ || !data || len == 0 || len > E1000_MAX_PKT_SIZE)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&e1000_lock__, &flags);
    u16 old_cur = tx_cur__;
    u64 start = tsc__fetch_us();
    while (!(tx_descs__[old_cur].status_ & 0x01) && (tsc__fetch_us() - start < 50000ULL))
        __asm__ __volatile__("pause");
    if (!(tx_descs__[old_cur].status_ & 0x01) || !tx_bufs__[old_cur])
    {
        spin_unlock_irqrestore(&e1000_lock__, flags);
        return -err_busy;
    }
    memcpy(tx_bufs__[old_cur], data, len);
    tx_descs__[old_cur].addr_ = (u64)tx_bufs__[old_cur];
    tx_descs__[old_cur].len_ = len;
    tx_descs__[old_cur].cmd_ = (1 << 0) | (1 << 1) | (1 << 3);
    tx_descs__[old_cur].status_ = 0;
    tx_cur__ = (u16)((tx_cur__ + 1U) % E1000_NUM_TX_DESC);
    __asm__ __volatile__("mfence" ::: "memory");
    mmio_write_32(E1000_REG_TDT, tx_cur__);
    start = tsc__fetch_us();
    bool is_done = false;
    while (tsc__fetch_us() - start < 500000ULL)
    {
        if (tx_descs__[old_cur].status_ & 0x01)
        {
            is_done = true;
            break;
        }
        __asm__ __volatile__("pause");
    }
    u64 elapsed = tsc__fetch_us() - start;
    spin_unlock_irqrestore(&e1000_lock__, flags);
    csprng__add_entropy_u64((elapsed << 16) ^ (u64)len ^ (u64)old_cur);
    if (!is_done)
    {
        term__print("err: e1000 TX timeout\n");
        return -err_timedout;
    }
    return 0;
}
int e1000__poll_pkt(void *buf, usize out_cap)
{
    if (!mmio_base__ || !buf || out_cap == 0)
        return 0;
    irq_flags_t flags = irq_save();
    if (!smp__trylock(&e1000_lock__))
    {
        irq_restore(flags);
        return 0;
    }
    u8 st = rx_descs__[rx_cur__].status_;
    if (st & 0x01U)
    {
        __asm__ __volatile__("lfence" ::: "memory");
        u16 len = rx_descs__[rx_cur__].len_;
        u8 errs = rx_descs__[rx_cur__].errs_;
        int ret = 0;
        if ((st & 0x03U) == 0x03U && errs == 0 && len > 0 && len <= E1000_MAX_PKT_SIZE && (usize)len <= out_cap)
        {
            memcpy(buf, rx_bufs__[rx_cur__], len);
            ret = (int)len;
        }
        rx_descs__[rx_cur__].addr_ = (u64)rx_bufs__[rx_cur__];
        rx_descs__[rx_cur__].status_ = 0;
        u16 old_cur = rx_cur__;
        rx_cur__ = (u16)((rx_cur__ + 1U) % E1000_NUM_RX_DESC);
        __asm__ __volatile__("mfence" ::: "memory");
        mmio_write_32(E1000_REG_RDT, old_cur);
        spin_unlock_irqrestore(&e1000_lock__, flags);
        csprng__add_entropy_u64(((u64)len << 16) ^ ((u64)errs << 8) ^ (u64)old_cur);
        return ret;
    }
    spin_unlock_irqrestore(&e1000_lock__, flags);
    return 0;
}

// end