// nvme.c
// last updated: 13/12/2026
#include "nvme.h"
#include "blkdev.h"
#include "pci.h"
#include "core/lock.h"
#include "core/serial.h"
#include "dlib/string.h"
#include "mm/pmm.h"
#include "mm/vmm.h"
#include "posix/errno.h"
#define NVME_MAX_CTRLS 4
#define NVME_Q_DEPTH 64
struct nvme_sqe
{
    u32 cdw0_;
    u32 nsid_;
    u32 rsvd2_;
    u32 rsvd3_;
    u64 mptr_;
    u64 prp1_;
    u64 prp2_;
    u32 cdw10_;
    u32 cdw11_;
    u32 cdw12_;
    u32 cdw13_;
    u32 cdw14_;
    u32 cdw15_;
} __attribute__((packed));
struct nvme_cqe
{
    u32 result_;
    u32 rsvd_;
    u16 sq_head_;
    u16 sq_id_;
    u16 cid_;
    u16 status_;
} __attribute__((packed));
struct nvme_queue
{
    struct nvme_sqe *sq_;
    struct nvme_cqe *cq_;
    u16 sq_tail_;
    u16 cq_head_;
    u16 next_cid_;
    u8 cq_phase_;
    u16 qid_;
};
struct nvme_ctrl
{
    volatile u8 *mmio_;
    u32 dstrd_bytes_;
    struct nvme_queue admin_q_;
    struct nvme_queue io_q_;
    u8 *dma_buf_;
    u64 *prp_list_;
    u32 lba_sz_;
    u64 ns_blocks_;
    u64 sectors_512_;
    smp_spinlock_t lock_;
    int idx_;
};
static struct nvme_ctrl nvme_ctrls__[NVME_MAX_CTRLS];
static int nvme_ctrl_cnt__ = 0;
static inline u32 nvme_r32(volatile u8 *base, u32 off)
{
    return *(volatile u32 *)(base + off);
}
static inline void nvme_w32(volatile u8 *base, u32 off, u32 val)
{
    *(volatile u32 *)(base + off) = val;
}
static inline u64 nvme_r64(volatile u8 *base, u32 off)
{
    u32 lo = nvme_r32(base, off);
    u32 hi = nvme_r32(base, off + 4U);
    return ((u64)hi << 32) | (u64)lo;
}
static inline void nvme_w64(volatile u8 *base, u32 off, u64 val)
{
    nvme_w32(base, off, (u32)(val & 0xFFFFFFFFU));
    nvme_w32(base, off + 4U, (u32)(val >> 32));
}
static void nvme_setup_prp(struct nvme_ctrl *ctrl, struct nvme_sqe *cmd, u64 buf_phys, u32 bytes)
{
    cmd->prp1_ = buf_phys;
    cmd->prp2_ = 0;
    if (bytes <= PAGE_SIZE)
        return;
    if (bytes <= 2U * PAGE_SIZE)
    {
        cmd->prp2_ = buf_phys + PAGE_SIZE;
        return;
    }
    u32 pages = (bytes + PAGE_SIZE - 1U) / PAGE_SIZE;
    for (u32 i = 1; i < pages && (i - 1U) < 512U; i++)
        ctrl->prp_list_[i - 1U] = buf_phys + (u64)i * PAGE_SIZE;
    cmd->prp2_ = (u64)ctrl->prp_list_;
}
// locked: caller holds ctrl->lock_ ->
static int nvme_submit_sync__(struct nvme_ctrl *ctrl, struct nvme_queue *q, const struct nvme_sqe *in_cmd, u32 *out_res)
{
    u16 cid = ++q->next_cid_;
    if (cid == 0)
        cid = ++q->next_cid_;
    u16 tail = q->sq_tail_;
    struct nvme_sqe *slot = &q->sq_[tail];
    *slot = *in_cmd;
    slot->cdw0_ = (in_cmd->cdw0_ & 0xFFFFU) | ((u32)cid << 16);
    __asm__ __volatile__("" : : : "memory");
    tail = (u16)((tail + 1U) % NVME_Q_DEPTH);
    q->sq_tail_ = tail;
    u32 sq_db_off = 0x1000U + (2U * (u32)q->qid_) * ctrl->dstrd_bytes_;
    nvme_w32(ctrl->mmio_, sq_db_off, tail);
    for (u32 spin = 0; spin < 10000000U; spin++)
    {
        volatile struct nvme_cqe *cqe = &q->cq_[q->cq_head_];
        u16 st = cqe->status_;
        if ((st & 1U) == q->cq_phase_)
        {
            __asm__ __volatile__("lfence" : : : "memory");
            u16 cqe_cid = cqe->cid_;
            u32 res = cqe->result_;
            q->cq_head_ = (u16)((q->cq_head_ + 1U) % NVME_Q_DEPTH);
            if (q->cq_head_ == 0)
                q->cq_phase_ ^= 1U;
            u32 cq_db_off = 0x1000U + (2U * (u32)q->qid_ + 1U) * ctrl->dstrd_bytes_;
            nvme_w32(ctrl->mmio_, cq_db_off, q->cq_head_);
            if ((st >> 1) != 0)
                return -err_io;
            if (cqe_cid == cid)
            {
                if (out_res)
                    *out_res = res;
                return 0;
            }
        }
        __asm__ __volatile__("pause");
    }
    return -err_io;
}
// locked: caller holds ctrl->lock_ ->
static int nvme_rw_blocks__(struct nvme_ctrl *ctrl, u8 opc, u64 lba_blk, u32 n_blks, u64 buf_phys)
{
    struct nvme_sqe cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0_ = opc;
    cmd.nsid_ = 1;
    nvme_setup_prp(ctrl, &cmd, buf_phys, n_blks * ctrl->lba_sz_);
    cmd.cdw10_ = (u32)(lba_blk & 0xFFFFFFFFU);
    cmd.cdw11_ = (u32)(lba_blk >> 32);
    cmd.cdw12_ = n_blks - 1U;
    return nvme_submit_sync__(ctrl, &ctrl->io_q_, &cmd, 0);
}
static int nvme__blk_read(void *ctx_ptr, u64 lba, u32 cnt, u8 *buf, bool is_contig)
{
    struct nvme_ctrl *ctrl = (struct nvme_ctrl *)ctx_ptr;
    if (!ctrl || !buf)
        return -err_inval;
    if (lba + (u64)cnt < lba || lba + (u64)cnt > ctrl->sectors_512_)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&ctrl->lock_, &flags);
    if (ctrl->lba_sz_ == 512U)
    {
        u32 done = 0;
        while (done < cnt)
        {
            u32 chunk = cnt - done;
            if (chunk > 128U)
                chunk = 128U;
            u8 *dst = buf + (usize)done * 512U;
            bool can_direct = is_contig && (((u64)dst & 0xFFFULL) == 0) && ((u64)dst < 0x1000000000ULL);
            u64 dma_phys = can_direct ? (u64)dst : (u64)ctrl->dma_buf_;
            int rc = nvme_rw_blocks__(ctrl, 0x02, lba + done, chunk, dma_phys);
            if (rc != 0)
            {
                spin_unlock_irqrestore(&ctrl->lock_, flags);
                return rc;
            }
            if (!can_direct)
                memcpy(dst, ctrl->dma_buf_, chunk * 512U);
            done += chunk;
        }
    }
    else
    {
        u32 secs_per_blk = ctrl->lba_sz_ / 512U;
        u32 done = 0;
        while (done < cnt)
        {
            u64 dev_blk = (lba + done) / secs_per_blk;
            u32 sec_in_blk = (u32)((lba + done) % secs_per_blk);
            int rc = nvme_rw_blocks__(ctrl, 0x02, dev_blk, 1, (u64)ctrl->dma_buf_);
            if (rc != 0)
            {
                spin_unlock_irqrestore(&ctrl->lock_, flags);
                return rc;
            }
            u32 take = secs_per_blk - sec_in_blk;
            if (take > cnt - done)
                take = cnt - done;
            memcpy(buf + (usize)done * 512U, ctrl->dma_buf_ + (usize)sec_in_blk * 512U, take * 512U);
            done += take;
        }
    }
    spin_unlock_irqrestore(&ctrl->lock_, flags);
    return 0;
}
static int nvme__blk_write(void *ctx_ptr, u64 lba, u32 cnt, const u8 *buf, bool is_contig)
{
    (void)is_contig;
    struct nvme_ctrl *ctrl = (struct nvme_ctrl *)ctx_ptr;
    if (!ctrl || !buf)
        return -err_inval;
    if (lba + (u64)cnt < lba || lba + (u64)cnt > ctrl->sectors_512_)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&ctrl->lock_, &flags);
    if (ctrl->lba_sz_ == 512U)
    {
        u32 done = 0;
        while (done < cnt)
        {
            u32 chunk = cnt - done;
            if (chunk > 128U)
                chunk = 128U;
            memcpy(ctrl->dma_buf_, buf + (usize)done * 512U, chunk * 512U);
            int rc = nvme_rw_blocks__(ctrl, 0x01, lba + done, chunk, (u64)ctrl->dma_buf_);
            if (rc != 0)
            {
                spin_unlock_irqrestore(&ctrl->lock_, flags);
                return rc;
            }
            done += chunk;
        }
    }
    else
    {
        u32 secs_per_blk = ctrl->lba_sz_ / 512U;
        u32 done = 0;
        while (done < cnt)
        {
            u64 dev_blk = (lba + done) / secs_per_blk;
            u32 sec_in_blk = (u32)((lba + done) % secs_per_blk);
            u32 take = secs_per_blk - sec_in_blk;
            if (take > cnt - done)
                take = cnt - done;
            if (sec_in_blk != 0 || take < secs_per_blk)
            {
                int rrc = nvme_rw_blocks__(ctrl, 0x02, dev_blk, 1, (u64)ctrl->dma_buf_);
                if (rrc != 0)
                {
                    spin_unlock_irqrestore(&ctrl->lock_, flags);
                    return rrc;
                }
            }
            memcpy(ctrl->dma_buf_ + (usize)sec_in_blk * 512U, buf + (usize)done * 512U, take * 512U);
            int wrc = nvme_rw_blocks__(ctrl, 0x01, dev_blk, 1, (u64)ctrl->dma_buf_);
            if (wrc != 0)
            {
                spin_unlock_irqrestore(&ctrl->lock_, flags);
                return wrc;
            }
            done += take;
        }
    }
    spin_unlock_irqrestore(&ctrl->lock_, flags);
    return 0;
}
static void nvme__blk_flush(void *ctx_ptr)
{
    struct nvme_ctrl *ctrl = (struct nvme_ctrl *)ctx_ptr;
    if (!ctrl)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&ctrl->lock_, &flags);
    struct nvme_sqe cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0_ = 0x00;
    cmd.nsid_ = 1;
    nvme_submit_sync__(ctrl, &ctrl->io_q_, &cmd, 0);
    spin_unlock_irqrestore(&ctrl->lock_, flags);
}
void nvme__init_dev(u8 bus, u8 slot, u8 func)
{
    if (nvme_ctrl_cnt__ >= NVME_MAX_CTRLS)
        return;
    u64 bar0_phys = 0;
    bool is_io = false;
    if (!pci__fetch_bar(bus, slot, func, 0, &bar0_phys, &is_io) || is_io || !bar0_phys)
        return;
    pci__enable_bus_master(bus, slot, func);
    volatile u8 *mmio = (volatile u8 *)vmm__map_mmio(bar0_phys, 16384);
    if (!mmio)
        return;
    u64 cap = nvme_r64(mmio, 0x00);
    u32 dstrd = (u32)((cap >> 32) & 0x0FULL);
    u64 dstrd_bytes = 4ULL << dstrd;
    if (0x1000ULL + 4ULL * dstrd_bytes > 16384ULL)
        return;
    nvme_w32(mmio, 0x14, nvme_r32(mmio, 0x14) & ~1U);
    for (u32 spin = 0; spin < 5000000U; spin++)
    {
        if (!(nvme_r32(mmio, 0x1C) & 1U))
            break;
        __asm__ __volatile__("pause");
    }
    if (nvme_r32(mmio, 0x1C) & 1U)
        return;
    struct nvme_sqe *asq = (struct nvme_sqe *)pmm__malloc_page();
    struct nvme_cqe *acq = (struct nvme_cqe *)pmm__malloc_page();
    struct nvme_sqe *iosq = (struct nvme_sqe *)pmm__malloc_page();
    struct nvme_cqe *iocq = (struct nvme_cqe *)pmm__malloc_page();
    u64 *prp_list = (u64 *)pmm__malloc_page();
    u8 *dma_buf = (u8 *)pmm__malloc_pages_raw(16);
    if (!asq || !acq || !iosq || !iocq || !prp_list || !dma_buf)
    {
        if (asq)
            pmm__mfree_page(asq);
        if (acq)
            pmm__mfree_page(acq);
        if (iosq)
            pmm__mfree_page(iosq);
        if (iocq)
            pmm__mfree_page(iocq);
        if (prp_list)
            pmm__mfree_page(prp_list);
        if (dma_buf)
            pmm__mfree_pages(dma_buf, 16);
        return;
    }
    nvme_w32(mmio, 0x24, (((u32)(NVME_Q_DEPTH - 1) << 16) | (u32)(NVME_Q_DEPTH - 1)));
    nvme_w64(mmio, 0x28, (u64)asq);
    nvme_w64(mmio, 0x30, (u64)acq);
    nvme_w32(mmio, 0x14, 1U | (6U << 16) | (4U << 20));
    for (u32 spin = 0; spin < 5000000U; spin++)
    {
        if (nvme_r32(mmio, 0x1C) & 1U)
            break;
        __asm__ __volatile__("pause");
    }
    if (!(nvme_r32(mmio, 0x1C) & 1U))
        goto cleanup;
    struct nvme_ctrl *ctrl = &nvme_ctrls__[nvme_ctrl_cnt__];
    memset(ctrl, 0, sizeof(*ctrl));
    ctrl->mmio_ = mmio;
    ctrl->dstrd_bytes_ = 4U << dstrd;
    ctrl->admin_q_.sq_ = asq;
    ctrl->admin_q_.cq_ = acq;
    ctrl->admin_q_.cq_phase_ = 1;
    ctrl->admin_q_.qid_ = 0;
    ctrl->io_q_.sq_ = iosq;
    ctrl->io_q_.cq_ = iocq;
    ctrl->io_q_.cq_phase_ = 1;
    ctrl->io_q_.qid_ = 1;
    ctrl->dma_buf_ = dma_buf;
    ctrl->prp_list_ = prp_list;
    ctrl->lock_ = SMP_SPINLOCK_INIT;
    struct nvme_sqe cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0_ = 0x06;
    cmd.nsid_ = 0;
    cmd.prp1_ = (u64)dma_buf;
    cmd.cdw10_ = 1;
    if (nvme_submit_sync__(ctrl, &ctrl->admin_q_, &cmd, 0) != 0)
        goto cleanup;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0_ = 0x06;
    cmd.nsid_ = 1;
    cmd.prp1_ = (u64)dma_buf;
    cmd.cdw10_ = 0;
    if (nvme_submit_sync__(ctrl, &ctrl->admin_q_, &cmd, 0) != 0)
        goto cleanup;
    ctrl->ns_blocks_ = *(const u64 *)dma_buf;
    u8 flbas = dma_buf[26] & 0x0FU;
    u32 lbaf = *(const u32 *)(dma_buf + 128 + (u32)flbas * 4U);
    u32 lbads = (lbaf >> 16) & 0xFFU;
    ctrl->lba_sz_ = (lbads >= 9U && lbads <= 12U) ? (1U << lbads) : 512U;
    u64 lba_mult = (u64)(ctrl->lba_sz_ / 512U);
    if (lba_mult == 0 || ctrl->ns_blocks_ == 0 || ctrl->ns_blocks_ > (0xFFFFFFFFFFFFFFFFULL / lba_mult))
        goto cleanup;
    ctrl->sectors_512_ = ctrl->ns_blocks_ * lba_mult;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0_ = 0x05;
    cmd.prp1_ = (u64)iocq;
    cmd.cdw10_ = ((u32)(NVME_Q_DEPTH - 1) << 16) | 1U;
    cmd.cdw11_ = 1U;
    if (nvme_submit_sync__(ctrl, &ctrl->admin_q_, &cmd, 0) != 0)
        goto cleanup;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0_ = 0x01;
    cmd.prp1_ = (u64)iosq;
    cmd.cdw10_ = ((u32)(NVME_Q_DEPTH - 1) << 16) | 1U;
    cmd.cdw11_ = (1U << 16) | 1U;
    if (nvme_submit_sync__(ctrl, &ctrl->admin_q_, &cmd, 0) != 0)
        goto cleanup;
    ctrl->idx_ = nvme_ctrl_cnt__;
    nvme_ctrl_cnt__++;
    char name[16] = "nvme0n1";
    name[4] = (char)('0' + ctrl->idx_);
    blk__register(-1, name, "nvme", ctrl->sectors_512_, 512, nvme__blk_read, nvme__blk_write, nvme__blk_flush, ctrl);
    return;
cleanup:
    nvme_w32(mmio, 0x14, nvme_r32(mmio, 0x14) & ~1U);
    for (u32 spin = 0; spin < 5000000U; spin++)
    {
        if (!(nvme_r32(mmio, 0x1C) & 1U))
            break;
        __asm__ __volatile__("pause");
    }
    pmm__mfree_page(asq);
    pmm__mfree_page(acq);
    pmm__mfree_page(iosq);
    pmm__mfree_page(iocq);
    pmm__mfree_page(prp_list);
    pmm__mfree_pages(dma_buf, 16);
}

// end