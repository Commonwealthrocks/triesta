// uacpi_osl.c
// last updated: 21/12/2026
#include "arch/uacpi_bridge.h"
#include "arch/acpi.h"
#include "arch/apic.h"
#include "arch/ioapic.h"
#include "arch/smp.h"
#include "arch/tsc.h"
#include "core/io.h"
#include "core/lock.h"
#include "core/serial.h"
#include "core/task.h"
#include "drivers/pci.h"
#include "mm/heap.h"
#include "mm/vmm.h"
#include <uacpi/event.h>
#include <uacpi/kernel_api.h>
#include <uacpi/resources.h>
#include <uacpi/sleep.h>
#include <uacpi/uacpi.h>
#include <uacpi/utilities.h>
#define UACPI_MAX_IRQ_HOOKS 8
#define UACPI_WORK_QUEUE_CAP 32
#define UACPI_MAX_PRT_ROUTES 128
#define UACPI_MMIO_CACHE_CAP 32
struct uacpi_mmio_ent
{
    u64 phys_base_;
    u64 size_;
    u8 *va_base_;
};
static struct uacpi_mmio_ent uacpi_mmio_cache__[UACPI_MMIO_CACHE_CAP];
static int uacpi_mmio_cnt__ = 0;
static smp_spinlock_t uacpi_mmio_lock__ = SMP_SPINLOCK_INIT;
struct uacpi_sem
{
    volatile u32 count_;
    smp_spinlock_t lock_;
};
struct uacpi_irq_hook
{
    bool is_used_;
    u8 vec_;
    u32 gsi_;
    uacpi_interrupt_handler fn_;
    uacpi_handle ctx_;
};
struct uacpi_work_slot
{
    uacpi_work_handler fn_;
    uacpi_handle ctx_;
};
struct uacpi_prt_route
{
    u8 bus_;
    u8 slot_;
    u8 pin_;
    u32 gsi_;
    bool is_level_;
    bool is_low_;
};
struct uacpi_crs_ctx
{
    u32 index_;
    u32 gsi_;
    bool is_level_;
    bool is_low_;
    bool has_gsi_;
};
extern volatile int is_sched_ready__;
static bool is_uacpi_init__ = false;
static volatile bool is_pwrbtn_pending__ = false;
static volatile i32 irq_in_flight__ = 0;
static volatile i32 work_in_flight__ = 0;
static struct uacpi_irq_hook irq_hooks__[UACPI_MAX_IRQ_HOOKS];
static smp_spinlock_t irq_hook_lock__ = SMP_SPINLOCK_INIT;
static smp_spinlock_t work_lock__ = SMP_SPINLOCK_INIT;
static struct uacpi_work_slot work_ring__[UACPI_WORK_QUEUE_CAP];
static u32 work_head__ = 0;
static u32 work_tail__ = 0;
static struct uacpi_prt_route prt_routes__[UACPI_MAX_PRT_ROUTES];
static int prt_route_cnt__ = 0;
uacpi_status uacpi_kernel_get_rsdp(uacpi_phys_addr *out_rsdp_address)
{
    if (!out_rsdp_address)
        return UACPI_STATUS_INVALID_ARGUMENT;
    u64 phys = acpi__fetch_rsdp_phys();
    if (phys == 0)
        return UACPI_STATUS_NOT_FOUND;
    *out_rsdp_address = (uacpi_phys_addr)phys;
    return UACPI_STATUS_OK;
}
void *uacpi_kernel_map(uacpi_phys_addr addr, uacpi_size len)
{
    if (len == 0)
        return UACPI_MAP_FAILED;
    u64 p = (u64)addr;
    u64 l = (u64)len;
    if (p + l < p)
        return UACPI_MAP_FAILED;
    if (p < 0x80000000ULL && (p + l) <= 0x80000000ULL)
        return (void *)p;
    u64 aligned_p = p & ~0xFFFULL;
    u64 page_off = p & 0xFFFULL;
    u64 aligned_sz = (page_off + l + 0xFFFULL) & ~0xFFFULL;
    irq_flags_t f;
    spin_lock_irqsave(&uacpi_mmio_lock__, &f);
    for (int i = 0; i < uacpi_mmio_cnt__; i++)
    {
        u64 cb = uacpi_mmio_cache__[i].phys_base_;
        u64 ce = cb + uacpi_mmio_cache__[i].size_;
        if (aligned_p >= cb && aligned_p + aligned_sz <= ce)
        {
            u8 *va = uacpi_mmio_cache__[i].va_base_ + (p - cb);
            spin_unlock_irqrestore(&uacpi_mmio_lock__, f);
            return va;
        }
    }
    void *mapped = vmm__map_mmio(aligned_p, aligned_sz);
    if (!mapped)
    {
        spin_unlock_irqrestore(&uacpi_mmio_lock__, f);
        return UACPI_MAP_FAILED;
    }
    if (uacpi_mmio_cnt__ < UACPI_MMIO_CACHE_CAP)
    {
        uacpi_mmio_cache__[uacpi_mmio_cnt__].phys_base_ = aligned_p;
        uacpi_mmio_cache__[uacpi_mmio_cnt__].size_ = aligned_sz;
        uacpi_mmio_cache__[uacpi_mmio_cnt__].va_base_ = (u8 *)mapped;
        uacpi_mmio_cnt__++;
    }
    spin_unlock_irqrestore(&uacpi_mmio_lock__, f);
    return (u8 *)mapped + page_off;
}
void uacpi_kernel_unmap(void *addr, uacpi_size len)
{
    (void)addr;
    (void)len;
}
void uacpi_kernel_log(uacpi_log_level level, const uacpi_char *msg)
{
    if (!msg)
        return;
    if (level > UACPI_LOG_WARN)
        return;
    serial__puts("uacpi: ");
    serial__puts(msg);
}
void *uacpi_kernel_alloc(uacpi_size size)
{
    return malloc_kern(size ? (usize)size : 1U);
}
void uacpi_kernel_free(void *mem)
{
    if (mem)
        mfree_kern(mem);
}
uacpi_status uacpi_kernel_pci_device_open(uacpi_pci_address address, uacpi_handle *out_handle)
{
    if (!out_handle)
        return UACPI_STATUS_INVALID_ARGUMENT;
    if (address.segment != 0 || address.device >= 32U || address.function >= 8U)
        return UACPI_STATUS_NOT_FOUND;
    u64 packed = ((u64)address.bus << 16) | ((u64)address.device << 8) | (u64)address.function | (1ULL << 32);
    *out_handle = (uacpi_handle)packed;
    return UACPI_STATUS_OK;
}
void uacpi_kernel_pci_device_close(uacpi_handle handle)
{
    (void)handle;
}
static bool pci_unpack_handle(uacpi_handle handle, u8 *out_bus, u8 *out_dev, u8 *out_func)
{
    u64 v = (u64)handle;
    if ((v & (1ULL << 32)) == 0)
        return false;
    *out_bus = (u8)((v >> 16) & 0xFFU);
    *out_dev = (u8)((v >> 8) & 0x1FU);
    *out_func = (u8)(v & 0x07U);
    return true;
}
uacpi_status uacpi_kernel_pci_read8(uacpi_handle device, uacpi_size offset, uacpi_u8 *value)
{
    u8 bus, dev, func;
    if (!value || offset >= 4096U || !pci_unpack_handle(device, &bus, &dev, &func))
        return UACPI_STATUS_INVALID_ARGUMENT;
    u32 d = pci__fetch_ext_cfg32(bus, dev, func, (u16)(offset & ~3U));
    *value = (u8)((d >> ((offset & 3U) * 8U)) & 0xFFU);
    return UACPI_STATUS_OK;
}
uacpi_status uacpi_kernel_pci_read16(uacpi_handle device, uacpi_size offset, uacpi_u16 *value)
{
    u8 bus, dev, func;
    if (!value || (offset & 1U) != 0 || offset >= 4096U || !pci_unpack_handle(device, &bus, &dev, &func))
        return UACPI_STATUS_INVALID_ARGUMENT;
    u32 d = pci__fetch_ext_cfg32(bus, dev, func, (u16)(offset & ~3U));
    *value = (u16)((d >> ((offset & 2U) * 8U)) & 0xFFFFU);
    return UACPI_STATUS_OK;
}
uacpi_status uacpi_kernel_pci_read32(uacpi_handle device, uacpi_size offset, uacpi_u32 *value)
{
    u8 bus, dev, func;
    if (!value || (offset & 3U) != 0 || offset >= 4096U || !pci_unpack_handle(device, &bus, &dev, &func))
        return UACPI_STATUS_INVALID_ARGUMENT;
    *value = pci__fetch_ext_cfg32(bus, dev, func, (u16)offset);
    return UACPI_STATUS_OK;
}
uacpi_status uacpi_kernel_pci_write8(uacpi_handle device, uacpi_size offset, uacpi_u8 value)
{
    u8 bus, dev, func;
    if (offset >= 4096U || !pci_unpack_handle(device, &bus, &dev, &func))
        return UACPI_STATUS_INVALID_ARGUMENT;
    if (offset < 256U)
    {
        pci__write_cfg8(bus, dev, func, (u8)offset, value);
        return UACPI_STATUS_OK;
    }
    u16 aligned = (u16)(offset & ~3U);
    u32 shift = (u32)(offset & 3U) * 8U;
    u32 cur = pci__fetch_ext_cfg32(bus, dev, func, aligned);
    cur = (cur & ~(0xFFU << shift)) | ((u32)value << shift);
    pci__write_ext_cfg32(bus, dev, func, aligned, cur);
    return UACPI_STATUS_OK;
}
uacpi_status uacpi_kernel_pci_write16(uacpi_handle device, uacpi_size offset, uacpi_u16 value)
{
    u8 bus, dev, func;
    if ((offset & 1U) != 0 || offset >= 4096U || !pci_unpack_handle(device, &bus, &dev, &func))
        return UACPI_STATUS_INVALID_ARGUMENT;
    if (offset < 256U)
    {
        pci__write_cfg16(bus, dev, func, (u8)offset, value);
        return UACPI_STATUS_OK;
    }
    u16 aligned = (u16)(offset & ~3U);
    u32 shift = (u32)(offset & 2U) * 8U;
    u32 cur = pci__fetch_ext_cfg32(bus, dev, func, aligned);
    cur = (cur & ~(0xFFFFU << shift)) | ((u32)value << shift);
    pci__write_ext_cfg32(bus, dev, func, aligned, cur);
    return UACPI_STATUS_OK;
}
uacpi_status uacpi_kernel_pci_write32(uacpi_handle device, uacpi_size offset, uacpi_u32 value)
{
    u8 bus, dev, func;
    if ((offset & 3U) != 0 || offset >= 4096U || !pci_unpack_handle(device, &bus, &dev, &func))
        return UACPI_STATUS_INVALID_ARGUMENT;
    pci__write_ext_cfg32(bus, dev, func, (u16)offset, value);
    return UACPI_STATUS_OK;
}
static bool is_io_handle_valid(uacpi_handle handle, uacpi_size offset, uacpi_size width, u16 *out_port)
{
    u64 v = (u64)handle;
    if ((v & (1ULL << 32)) == 0)
        return false;
    u64 base = v & 0xFFFFULL;
    u64 len = (v >> 16) & 0xFFFFULL;
    if (len == 0)
        len = 0x10000ULL;
    if (offset > len || width > len - offset || base + offset + width > 0x10000ULL)
        return false;
    *out_port = (u16)(base + offset);
    return true;
}
uacpi_status uacpi_kernel_io_map(uacpi_io_addr base, uacpi_size len, uacpi_handle *out_handle)
{
    if (!out_handle || len == 0 || len > 0x10000ULL || base > 0xFFFFULL || base + len > 0x10000ULL)
        return UACPI_STATUS_INVALID_ARGUMENT;
    u64 enc_len = (len == 0x10000ULL) ? 0ULL : (u64)len;
    *out_handle = (uacpi_handle)((u64)base | (enc_len << 16) | (1ULL << 32));
    return UACPI_STATUS_OK;
}
void uacpi_kernel_io_unmap(uacpi_handle handle)
{
    (void)handle;
}
uacpi_status uacpi_kernel_io_read8(uacpi_handle handle, uacpi_size offset, uacpi_u8 *out_value)
{
    u16 port = 0;
    if (!out_value || !is_io_handle_valid(handle, offset, 1U, &port))
        return UACPI_STATUS_INVALID_ARGUMENT;
    *out_value = inb(port);
    return UACPI_STATUS_OK;
}
uacpi_status uacpi_kernel_io_read16(uacpi_handle handle, uacpi_size offset, uacpi_u16 *out_value)
{
    u16 port = 0;
    if (!out_value || !is_io_handle_valid(handle, offset, 2U, &port))
        return UACPI_STATUS_INVALID_ARGUMENT;
    *out_value = inw(port);
    return UACPI_STATUS_OK;
}
uacpi_status uacpi_kernel_io_read32(uacpi_handle handle, uacpi_size offset, uacpi_u32 *out_value)
{
    u16 port = 0;
    if (!out_value || !is_io_handle_valid(handle, offset, 4U, &port))
        return UACPI_STATUS_INVALID_ARGUMENT;
    *out_value = inl(port);
    return UACPI_STATUS_OK;
}
uacpi_status uacpi_kernel_io_write8(uacpi_handle handle, uacpi_size offset, uacpi_u8 in_value)
{
    u16 port = 0;
    if (!is_io_handle_valid(handle, offset, 1U, &port))
        return UACPI_STATUS_INVALID_ARGUMENT;
    outb(port, in_value);
    return UACPI_STATUS_OK;
}
uacpi_status uacpi_kernel_io_write16(uacpi_handle handle, uacpi_size offset, uacpi_u16 in_value)
{
    u16 port = 0;
    if (!is_io_handle_valid(handle, offset, 2U, &port))
        return UACPI_STATUS_INVALID_ARGUMENT;
    outw(port, in_value);
    return UACPI_STATUS_OK;
}
uacpi_status uacpi_kernel_io_write32(uacpi_handle handle, uacpi_size offset, uacpi_u32 in_value)
{
    u16 port = 0;
    if (!is_io_handle_valid(handle, offset, 4U, &port))
        return UACPI_STATUS_INVALID_ARGUMENT;
    outl(port, in_value);
    return UACPI_STATUS_OK;
}
uacpi_u64 uacpi_kernel_get_nanoseconds_since_boot(void)
{
    return (uacpi_u64)tsc__fetch_ns();
}
void uacpi_kernel_stall(uacpi_u8 usec)
{
    if (usec > 0)
        tsc__delay_us((u64)usec);
}
void uacpi_kernel_sleep(uacpi_u64 msec)
{
    if (msec == 0)
        return;
    u64 rflags = 0;
    __asm__ __volatile__("pushfq\n\tpop %0" : "=r"(rflags));
    if (is_sched_ready__ && (rflags & 0x200ULL) != 0)
    {
        u32 ms = (msec > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : (u32)msec;
        task__sleep(ms);
        return;
    }
    tsc__delay_ms((u64)msec);
}
uacpi_handle uacpi_kernel_create_semaphore(uacpi_u32 initial_units)
{
    struct uacpi_sem *s = (struct uacpi_sem *)malloc_kern(sizeof(struct uacpi_sem));
    if (!s)
        return UACPI_NULL;
    s->count_ = initial_units;
    s->lock_ = SMP_SPINLOCK_INIT;
    return (uacpi_handle)s;
}
void uacpi_kernel_free_semaphore(uacpi_handle handle)
{
    if (handle)
        mfree_kern(handle);
}
uacpi_status uacpi_kernel_wait_for_semaphore(uacpi_handle handle, uacpi_u16 timeout)
{
    struct uacpi_sem *s = (struct uacpi_sem *)handle;
    if (!s)
        return UACPI_STATUS_INVALID_ARGUMENT;
    u64 start_us = (timeout > 0 && timeout < 0xFFFFU) ? tsc__fetch_us() : 0ULL;
    u64 lim_us = (u64)timeout * 1000ULL;
    for (;;)
    {
        irq_flags_t f;
        spin_lock_irqsave(&s->lock_, &f);
        if (s->count_ > 0)
        {
            s->count_--;
            spin_unlock_irqrestore(&s->lock_, f);
            return UACPI_STATUS_OK;
        }
        spin_unlock_irqrestore(&s->lock_, f);
        if (timeout == 0)
            return UACPI_STATUS_TIMEOUT;
        if (timeout < 0xFFFFU && (tsc__fetch_us() - start_us) >= lim_us)
            return UACPI_STATUS_TIMEOUT;
        u64 rflags = 0;
        __asm__ __volatile__("pushfq\n\tpop %0" : "=r"(rflags));
        if (is_sched_ready__ && (rflags & 0x200ULL) != 0)
            task__yield();
        else
            __asm__ __volatile__("pause");
    }
}
void uacpi_kernel_signal_semaphore(uacpi_handle handle)
{
    struct uacpi_sem *s = (struct uacpi_sem *)handle;
    if (!s)
        return;
    irq_flags_t f;
    spin_lock_irqsave(&s->lock_, &f);
    if (s->count_ < 0xFFFFFFFFU)
        s->count_++;
    spin_unlock_irqrestore(&s->lock_, f);
}
uacpi_thread_id uacpi_kernel_get_thread_id(void)
{
    if (cur_task)
        return (uacpi_thread_id)cur_task;
    return (uacpi_thread_id)(u64)(smp__fetch_cpu_id() + 1);
}
uacpi_interrupt_state uacpi_kernel_disable_interrupts(void)
{
    return (uacpi_interrupt_state)irq_save();
}
void uacpi_kernel_restore_interrupts(uacpi_interrupt_state state)
{
    irq_restore((irq_flags_t)state);
}
uacpi_handle uacpi_kernel_create_spinlock(void)
{
    smp_spinlock_t *l = (smp_spinlock_t *)malloc_kern(sizeof(smp_spinlock_t));
    if (!l)
        return UACPI_NULL;
    *l = SMP_SPINLOCK_INIT;
    return (uacpi_handle)l;
}
void uacpi_kernel_free_spinlock(uacpi_handle handle)
{
    if (handle)
        mfree_kern(handle);
}
uacpi_cpu_flags uacpi_kernel_lock_spinlock(uacpi_handle handle)
{
    smp_spinlock_t *l = (smp_spinlock_t *)handle;
    irq_flags_t f = 0;
    if (l)
        spin_lock_irqsave(l, &f);
    return (uacpi_cpu_flags)f;
}
void uacpi_kernel_unlock_spinlock(uacpi_handle handle, uacpi_cpu_flags flags)
{
    smp_spinlock_t *l = (smp_spinlock_t *)handle;
    if (l)
        spin_unlock_irqrestore(l, (irq_flags_t)flags);
}
uacpi_status uacpi_kernel_handle_firmware_request(uacpi_firmware_request *req)
{
    if (!req)
        return UACPI_STATUS_INVALID_ARGUMENT;
    if (req->type == UACPI_FIRMWARE_REQUEST_TYPE_FATAL)
    {
        serial__puts("uacpi: firmware fatal request code=");
        serial__put_hex(req->fatal.code);
        serial__puts("\n");
    }
    return UACPI_STATUS_OK;
}
static void uacpi_irq_thunk(void *ctx)
{
    struct uacpi_irq_hook *hk = (struct uacpi_irq_hook *)ctx;
    if (!hk)
        return;
    irq_flags_t f;
    spin_lock_irqsave(&irq_hook_lock__, &f);
    uacpi_interrupt_handler fn = hk->is_used_ ? hk->fn_ : 0;
    uacpi_handle hctx = hk->ctx_;
    if (fn)
        __atomic_add_fetch(&irq_in_flight__, 1, __ATOMIC_ACQ_REL);
    spin_unlock_irqrestore(&irq_hook_lock__, f);
    if (!fn)
        return;
    fn(hctx);
    __atomic_sub_fetch(&irq_in_flight__, 1, __ATOMIC_ACQ_REL);
}
uacpi_status uacpi_kernel_install_interrupt_handler(
    uacpi_u32 irq, uacpi_interrupt_handler handler, uacpi_handle ctx,
    uacpi_handle *out_irq_handle)
{
    if (!handler || !out_irq_handle || !is_ioapic_ready())
        return UACPI_STATUS_INVALID_ARGUMENT;
    u16 iso_flags = 0;
    u32 gsi = (irq < 16U) ? acpi__map_isa_irq_flags((u8)irq, &iso_flags) : irq;
    u8 vec = irq__alloc_gsi_vector(gsi);
    if (vec == 0)
        return UACPI_STATUS_OUT_OF_MEMORY;
    irq_flags_t f;
    spin_lock_irqsave(&irq_hook_lock__, &f);
    int slot = -1;
    for (int i = 0; i < UACPI_MAX_IRQ_HOOKS; i++)
    {
        if (!irq_hooks__[i].is_used_)
        {
            slot = i;
            irq_hooks__[i].is_used_ = true;
            irq_hooks__[i].vec_ = vec;
            irq_hooks__[i].gsi_ = gsi;
            irq_hooks__[i].fn_ = handler;
            irq_hooks__[i].ctx_ = ctx;
            break;
        }
    }
    spin_unlock_irqrestore(&irq_hook_lock__, f);
    if (slot < 0)
        return UACPI_STATUS_OUT_OF_MEMORY;
    if (!irq__register(vec, uacpi_irq_thunk, &irq_hooks__[slot]))
    {
        spin_lock_irqsave(&irq_hook_lock__, &f);
        irq_hooks__[slot].is_used_ = false;
        irq_hooks__[slot].fn_ = 0;
        irq_hooks__[slot].ctx_ = 0;
        spin_unlock_irqrestore(&irq_hook_lock__, f);
        return UACPI_STATUS_INTERNAL_ERROR;
    }
    bool is_level = ((iso_flags & 0x0CU) != 0x04U);
    bool is_low = ((iso_flags & 0x03U) != 0x01U);
    u32 bsp_apic = is_apic_enabled() ? lapic__fetch_id() : 0U;
    ioapic__route_irq_ex(gsi, vec, bsp_apic, is_level, is_low);
    *out_irq_handle = (uacpi_handle)&irq_hooks__[slot];
    return UACPI_STATUS_OK;
}
uacpi_status uacpi_kernel_uninstall_interrupt_handler(
    uacpi_interrupt_handler handler, uacpi_handle irq_handle)
{
    (void)handler;
    struct uacpi_irq_hook *hk = (struct uacpi_irq_hook *)irq_handle;
    if (!hk || hk < &irq_hooks__[0] || hk >= &irq_hooks__[UACPI_MAX_IRQ_HOOKS])
        return UACPI_STATUS_INVALID_ARGUMENT;
    irq_flags_t f;
    spin_lock_irqsave(&irq_hook_lock__, &f);
    u8 vec = hk->vec_;
    u32 gsi = hk->gsi_;
    hk->is_used_ = false;
    hk->fn_ = 0;
    hk->ctx_ = 0;
    spin_unlock_irqrestore(&irq_hook_lock__, f);
    if (vec != 0)
        irq__unregister(vec, uacpi_irq_thunk, hk);
    ioapic__mask_irq(gsi);
    return UACPI_STATUS_OK;
}
uacpi_handle uacpi_kernel_create_work_item(void)
{
    return (uacpi_handle)1;
}
void uacpi_kernel_free_work_item(uacpi_handle handle)
{
    (void)handle;
}
void uacpi_kernel_schedule_work(
    uacpi_work_type type, uacpi_handle work_item,
    uacpi_work_handler handler, uacpi_handle ctx)
{
    (void)type;
    (void)work_item;
    if (!handler)
        return;
    if (!is_sched_ready__)
    {
        __atomic_add_fetch(&work_in_flight__, 1, __ATOMIC_ACQ_REL);
        handler(ctx);
        __atomic_sub_fetch(&work_in_flight__, 1, __ATOMIC_ACQ_REL);
        return;
    }
    irq_flags_t f;
    spin_lock_irqsave(&work_lock__, &f);
    u32 next = (work_head__ + 1U) % UACPI_WORK_QUEUE_CAP;
    if (next != work_tail__)
    {
        work_ring__[work_head__].fn_ = handler;
        work_ring__[work_head__].ctx_ = ctx;
        work_head__ = next;
    }
    spin_unlock_irqrestore(&work_lock__, f);
}
void uacpi_bridge__poll_work(void)
{
    for (;;)
    {
        uacpi_work_handler fn = 0;
        uacpi_handle ctx = 0;
        irq_flags_t f;
        spin_lock_irqsave(&work_lock__, &f);
        if (work_tail__ != work_head__)
        {
            fn = work_ring__[work_tail__].fn_;
            ctx = work_ring__[work_tail__].ctx_;
            work_tail__ = (work_tail__ + 1U) % UACPI_WORK_QUEUE_CAP;
        }
        spin_unlock_irqrestore(&work_lock__, f);
        if (!fn)
            break;
        __atomic_add_fetch(&work_in_flight__, 1, __ATOMIC_ACQ_REL);
        fn(ctx);
        __atomic_sub_fetch(&work_in_flight__, 1, __ATOMIC_ACQ_REL);
    }
    if (__atomic_exchange_n(&is_pwrbtn_pending__, false, __ATOMIC_ACQ_REL))
    {
        serial__puts("uacpi: power button pressed, entering S5 shutdown\n");
        acpi__shutdown();
    }
}
uacpi_status uacpi_kernel_wait_for_work_completion(void)
{
    u64 start = tsc__fetch_us();
    while (tsc__fetch_us() - start < 2000000ULL)
    {
        uacpi_bridge__poll_work();
        bool is_irq_idle = (__atomic_load_n(&irq_in_flight__, __ATOMIC_ACQUIRE) == 0);
        bool is_work_idle = (__atomic_load_n(&work_in_flight__, __ATOMIC_ACQUIRE) == 0);
        irq_flags_t f;
        spin_lock_irqsave(&work_lock__, &f);
        bool is_q_empty = (work_tail__ == work_head__);
        spin_unlock_irqrestore(&work_lock__, f);
        if (is_irq_idle && is_work_idle && is_q_empty)
            break;
        __asm__ __volatile__("pause");
    }
    return UACPI_STATUS_OK;
}
static uacpi_interrupt_ret uacpi_pwrbtn_cb(uacpi_handle ctx)
{
    (void)ctx;
    __atomic_store_n(&is_pwrbtn_pending__, true, __ATOMIC_RELEASE);
    return UACPI_INTERRUPT_HANDLED;
}
static uacpi_iteration_decision prt_crs_cb(void *user, uacpi_resource *res)
{
    struct uacpi_crs_ctx *c = (struct uacpi_crs_ctx *)user;
    if (!c || !res)
        return UACPI_ITERATION_DECISION_CONTINUE;
    if (res->type == UACPI_RESOURCE_TYPE_IRQ && res->irq.num_irqs > 0)
    {
        u32 idx = (c->index_ < res->irq.num_irqs) ? c->index_ : 0U;
        u32 g = (u32)res->irq.irqs[idx];
        if (g > 0)
        {
            c->gsi_ = g;
            c->is_level_ = (res->irq.triggering == UACPI_TRIGGERING_LEVEL);
            c->is_low_ = (res->irq.polarity == UACPI_POLARITY_ACTIVE_LOW);
            c->has_gsi_ = true;
            return UACPI_ITERATION_DECISION_BREAK;
        }
    }
    else if (res->type == UACPI_RESOURCE_TYPE_EXTENDED_IRQ && res->extended_irq.num_irqs > 0)
    {
        u32 idx = (c->index_ < res->extended_irq.num_irqs) ? c->index_ : 0U;
        u32 g = res->extended_irq.irqs[idx];
        if (g > 0)
        {
            c->gsi_ = g;
            c->is_level_ = (res->extended_irq.triggering == UACPI_TRIGGERING_LEVEL);
            c->is_low_ = (res->extended_irq.polarity == UACPI_POLARITY_ACTIVE_LOW);
            c->has_gsi_ = true;
            return UACPI_ITERATION_DECISION_BREAK;
        }
    }
    return UACPI_ITERATION_DECISION_CONTINUE;
}
static uacpi_iteration_decision prt_root_cb(void *user, uacpi_namespace_node *node, uacpi_u32 depth)
{
    (void)user;
    (void)depth;
    uacpi_u64 bbn = 0;
    if (uacpi_eval_simple_integer(node, "_BBN", &bbn) != UACPI_STATUS_OK)
        bbn = 0;
    uacpi_pci_routing_table *tbl = 0;
    if (uacpi_get_pci_routing_table(node, &tbl) != UACPI_STATUS_OK || !tbl)
        return UACPI_ITERATION_DECISION_CONTINUE;
    for (uacpi_size i = 0; i < tbl->num_entries && prt_route_cnt__ < UACPI_MAX_PRT_ROUTES; i++)
    {
        const uacpi_pci_routing_table_entry *e = &tbl->entries[i];
        u8 slot = (u8)((e->address >> 16) & 0x1FU);
        u8 pin = e->pin;
        u32 gsi = 0;
        bool is_level = true;
        bool is_low = true;
        bool has_gsi = false;
        if (e->source == UACPI_NULL)
        {
            gsi = e->index;
            has_gsi = true;
        }
        else
        {
            struct uacpi_crs_ctx crs = {e->index, 0, true, true, false};
            uacpi_for_each_device_resource(e->source, "_CRS", prt_crs_cb, &crs);
            if (crs.has_gsi_)
            {
                gsi = crs.gsi_;
                is_level = crs.is_level_;
                is_low = crs.is_low_;
                has_gsi = true;
            }
        }
        if (has_gsi)
        {
            struct uacpi_prt_route *r = &prt_routes__[prt_route_cnt__++];
            r->bus_ = (u8)bbn;
            r->slot_ = slot;
            r->pin_ = pin;
            r->gsi_ = gsi;
            r->is_level_ = is_level;
            r->is_low_ = is_low;
        }
    }
    uacpi_free_pci_routing_table(tbl);
    return UACPI_ITERATION_DECISION_CONTINUE;
}
void uacpi_bridge__init(void)
{
    is_uacpi_init__ = false;
    prt_route_cnt__ = 0;
    if (acpi__fetch_rsdp_phys() == 0)
        return;
    uacpi_status st = uacpi_initialize(0);
    if (st != UACPI_STATUS_OK)
    {
        serial__puts("uacpi: initialize failed: ");
        serial__puts(uacpi_status_to_string(st));
        serial__puts("\n");
        return;
    }
    st = uacpi_namespace_load();
    if (st != UACPI_STATUS_OK)
    {
        serial__puts("uacpi: namespace_load failed: ");
        serial__puts(uacpi_status_to_string(st));
        serial__puts("\n");
        return;
    }
    st = uacpi_namespace_initialize();
    if (st != UACPI_STATUS_OK)
    {
        serial__puts("uacpi: namespace_initialize failed: ");
        serial__puts(uacpi_status_to_string(st));
        serial__puts("\n");
        return;
    }
    if (is_ioapic_ready())
        uacpi_set_interrupt_model(UACPI_INTERRUPT_MODEL_IOAPIC);
    uacpi_finalize_gpe_initialization();
    uacpi_install_fixed_event_handler(UACPI_FIXED_EVENT_POWER_BUTTON, uacpi_pwrbtn_cb, UACPI_NULL);
    static const uacpi_char *const root_hids[] = {"PNP0A03", "PNP0A08", UACPI_NULL};
    uacpi_find_devices_at(uacpi_namespace_root(), root_hids, prt_root_cb, UACPI_NULL);
    is_uacpi_init__ = true;
    serial__puts("kernel: uACPI AML initialized (_PIC=");
    serial__puts(is_ioapic_ready() ? "IOAPIC" : "PIC");
    serial__puts(", PRT routes=");
    serial__put_dec((u64)prt_route_cnt__);
    serial__puts(")\n");
}
bool is_uacpi_ready(void)
{
    return is_uacpi_init__;
}
int uacpi_bridge__fetch_prt_cnt(void)
{
    return prt_route_cnt__;
}
bool uacpi_bridge__route_pci_irq(u8 bus, u8 slot, u8 pin, u32 *out_gsi, bool *out_level, bool *out_low)
{
    if (!is_uacpi_init__ || !out_gsi)
        return false;
    for (int i = 0; i < prt_route_cnt__; i++)
    {
        if (prt_routes__[i].bus_ == bus &&
            prt_routes__[i].slot_ == slot &&
            prt_routes__[i].pin_ == pin)
        {
            *out_gsi = prt_routes__[i].gsi_;
            if (out_level)
                *out_level = prt_routes__[i].is_level_;
            if (out_low)
                *out_low = prt_routes__[i].is_low_;
            return true;
        }
    }
    return false;
}
bool uacpi_bridge__shutdown(void)
{
    if (!is_uacpi_init__)
        return false;
    uacpi_status st = uacpi_prepare_for_sleep_state(UACPI_SLEEP_STATE_S5);
    if (st != UACPI_STATUS_OK)
        return false;
    __asm__ __volatile__("cli");
    st = uacpi_enter_sleep_state(UACPI_SLEEP_STATE_S5);
    return st == UACPI_STATUS_OK;
}
bool uacpi_bridge__reboot(void)
{
    if (!is_uacpi_init__)
        return false;
    return uacpi_reboot() == UACPI_STATUS_OK;
}

// end