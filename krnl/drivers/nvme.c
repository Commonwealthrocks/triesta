// nvme.c
// last updated: 23/12/2026
#include "nvme.h"
#include "blkdev.h"
#include "pci.h"
#include "arch/tsc.h"
#include "core/lock.h"
#include "core/wait.h"
#include "core/serial.h"
#include "dlib/string.h"
#include "mm/pmm.h"
#include "mm/vmm.h"
#include "posix/errno.h"
#define NVME_MAX_CTRLS 4
#define NVME_MAX_NS_PER_CTRL 4
#define NVME_Q_DEPTH 64
#define NVME_DMA_PAGES 16
#define NVME_CMD_TIMEOUT_US 5000000ULL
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
    u16 depth_;
    u16 sq_tail_;
    u16 cq_head_;
    u16 next_cid_;
    u8 cq_phase_;
    u16 qid_;
};
struct nvme_ctrl;
struct nvme_ns
{
    struct nvme_ctrl *ctrl_;
    u32 nsid_;
    u32 lba_sz_;
    u64 ns_blocks_;
    u64 sectors_512_;
};
struct nvme_ctrl
{
    volatile u8 *mmio_;
    u32 dstrd_bytes_;
    u32 max_xfer_bytes_;
    struct nvme_queue admin_q_;
    struct nvme_queue io_q_;
    u8 *dma_buf_;
    u64 *prp_list_;
    struct nvme_ns ns_[NVME_MAX_NS_PER_CTRL];
    int ns_cnt_;
    struct kmutex lock_;
    int idx_;
    bool is_faulted_;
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
static bool nvme_wait_rdy(volatile u8 *mmio, bool want_rdy, u64 timeout_us)
{
    u64 start = tsc__fetch_us();
    for (;;)
    {
        u32 csts = nvme_r32(mmio, 0x1C);
        if (want_rdy && (csts & 2U))
            return false;
        bool is_rdy = (csts & 1U) != 0;
        if (is_rdy == want_rdy)
            return true;
        if (tsc__fetch_us() - start >= timeout_us)
            return false;
        __asm__ __volatile__("pause");
    }
}
static bool nvme_setup_prp(struct nvme_ctrl *ctrl, struct nvme_sqe *cmd, u64 buf_phys, u32 bytes)
{
    if (bytes == 0)
        return false;
    u64 off = buf_phys & 0xFFFULL;
    u64 first_len = PAGE_SIZE - off;
    cmd->prp1_ = buf_phys;
    cmd->prp2_ = 0;
    if ((u64)bytes <= first_len)
        return true;
    u64 rem = (u64)bytes - first_len;
    u64 next_page = (buf_phys & ~0xFFFULL) + PAGE_SIZE;
    if (rem <= PAGE_SIZE)
    {
        cmd->prp2_ = next_page;
        return true;
    }
    u64 list_pages = (rem + PAGE_SIZE - 1ULL) / PAGE_SIZE;
    if (list_pages > 512ULL)
        return false;
    for (u64 i = 0; i < list_pages; i++)
        ctrl->prp_list_[i] = next_page + i * PAGE_SIZE;
    cmd->prp2_ = (u64)ctrl->prp_list_;
    return true;
}
// locked: caller holds ctrl->lock_ ->
static int nvme_submit_sync__(struct nvme_ctrl *ctrl, struct nvme_queue *q, const struct nvme_sqe *in_cmd, u32 *out_res)
{
    if (ctrl->is_faulted_)
        return -err_io;
    u16 cid = ++q->next_cid_;
    if (cid == 0)
        cid = ++q->next_cid_;
    u16 tail = q->sq_tail_;
    struct nvme_sqe *slot = &q->sq_[tail];
    *slot = *in_cmd;
    slot->cdw0_ = (in_cmd->cdw0_ & 0xFFFFU) | ((u32)cid << 16);
    __asm__ __volatile__("mfence" : : : "memory");
    tail = (u16)((tail + 1U) % q->depth_);
    q->sq_tail_ = tail;
    u32 sq_db_off = 0x1000U + (2U * (u32)q->qid_) * ctrl->dstrd_bytes_;
    nvme_w32(ctrl->mmio_, sq_db_off, tail);
    u64 start = tsc__fetch_us();
    for (;;)
    {
        volatile struct nvme_cqe *cqe = &q->cq_[q->cq_head_];
        u16 st = cqe->status_;
        if ((st & 1U) == q->cq_phase_)
        {
            __asm__ __volatile__("lfence" : : : "memory");
            u16 cqe_cid = cqe->cid_;
            u32 res = cqe->result_;
            q->cq_head_ = (u16)((q->cq_head_ + 1U) % q->depth_);
            if (q->cq_head_ == 0)
                q->cq_phase_ ^= 1U;
            u32 cq_db_off = 0x1000U + (2U * (u32)q->qid_ + 1U) * ctrl->dstrd_bytes_;
            nvme_w32(ctrl->mmio_, cq_db_off, q->cq_head_);
            if (cqe_cid == cid)
            {
                if ((st >> 1) != 0)
                    return -err_io;
                if (out_res)
                    *out_res = res;
                return 0;
            }
        }
        if ((nvme_r32(ctrl->mmio_, 0x1C) & 2U) || (tsc__fetch_us() - start >= NVME_CMD_TIMEOUT_US))
        {
            // reset controller to stop in-flight DMA before returning buffers
            nvme_w32(ctrl->mmio_, 0x14, nvme_r32(ctrl->mmio_, 0x14) & ~1U);
            nvme_wait_rdy(ctrl->mmio_, false, 1000000ULL);
            ctrl->is_faulted_ = true;
            return -err_io;
        }
        __asm__ __volatile__("pause");
    }
}
// locked: caller holds ctrl->lock_ ->
static int nvme_rw_blocks__(struct nvme_ns *ns, u8 opc, u64 lba_blk, u32 n_blks, u64 buf_phys)
{
    if (n_blks == 0 || (u64)n_blks * (u64)ns->lba_sz_ > 0xFFFFFFFFULL)
        return -err_inval;
    struct nvme_ctrl *ctrl = ns->ctrl_;
    struct nvme_sqe cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0_ = opc;
    cmd.nsid_ = ns->nsid_;
    if (!nvme_setup_prp(ctrl, &cmd, buf_phys, n_blks * ns->lba_sz_))
        return -err_inval;
    cmd.cdw10_ = (u32)(lba_blk & 0xFFFFFFFFU);
    cmd.cdw11_ = (u32)(lba_blk >> 32);
    cmd.cdw12_ = n_blks - 1U;
    return nvme_submit_sync__(ctrl, &ctrl->io_q_, &cmd, 0);
}
static int nvme__blk_read(void *ctx_ptr, u64 lba, u32 cnt, u8 *buf, bool is_contig)
{
    struct nvme_ns *ns = (struct nvme_ns *)ctx_ptr;
    if (!ns || !ns->ctrl_ || !buf)
        return -err_inval;
    if (lba + (u64)cnt < lba || lba + (u64)cnt > ns->sectors_512_)
        return -err_inval;
    struct nvme_ctrl *ctrl = ns->ctrl_;
    u32 max_sects = ctrl->max_xfer_bytes_ / 512U;
    if (max_sects == 0)
        max_sects = 8U;
    kmutex__lock(&ctrl->lock_);
    if (ns->lba_sz_ == 512U)
    {
        u32 done = 0;
        while (done < cnt)
        {
            u32 chunk = cnt - done;
            if (chunk > max_sects)
                chunk = max_sects;
            u32 bytes = chunk * 512U;
            u8 *dst = buf + (usize)done * 512U;
            bool can_direct = is_contig && (((u64)dst & 0xFFFULL) == 0) && ((u64)dst <= 0x1000000000ULL - (u64)bytes);
            u64 dma_phys = can_direct ? (u64)dst : (u64)ctrl->dma_buf_;
            int rc = nvme_rw_blocks__(ns, 0x02, lba + done, chunk, dma_phys);
            if (rc != 0)
            {
                kmutex__unlock(&ctrl->lock_);
                return rc;
            }
            if (!can_direct)
                memcpy(dst, ctrl->dma_buf_, chunk * 512U);
            done += chunk;
        }
    }
    else
    {
        u32 secs_per_blk = ns->lba_sz_ / 512U;
        u32 max_dev_blks = ctrl->max_xfer_bytes_ / ns->lba_sz_;
        if (max_dev_blks == 0)
            max_dev_blks = 1U;
        u32 done = 0;
        while (done < cnt)
        {
            u64 dev_blk = (lba + done) / secs_per_blk;
            u32 sec_in_blk = (u32)((lba + done) % secs_per_blk);
            u32 rem_sects = cnt - done;
            if (sec_in_blk == 0 && rem_sects >= secs_per_blk)
            {
                u32 n_blks = rem_sects / secs_per_blk;
                if (n_blks > max_dev_blks)
                    n_blks = max_dev_blks;
                u32 bytes = n_blks * ns->lba_sz_;
                u8 *dst = buf + (usize)done * 512U;
                bool can_direct = is_contig && (((u64)dst & 0xFFFULL) == 0) && ((u64)dst <= 0x1000000000ULL - (u64)bytes);
                u64 dma_phys = can_direct ? (u64)dst : (u64)ctrl->dma_buf_;
                int rc = nvme_rw_blocks__(ns, 0x02, dev_blk, n_blks, dma_phys);
                if (rc != 0)
                {
                    kmutex__unlock(&ctrl->lock_);
                    return rc;
                }
                if (!can_direct)
                    memcpy(dst, ctrl->dma_buf_, bytes);
                done += n_blks * secs_per_blk;
                continue;
            }
            int rc = nvme_rw_blocks__(ns, 0x02, dev_blk, 1, (u64)ctrl->dma_buf_);
            if (rc != 0)
            {
                kmutex__unlock(&ctrl->lock_);
                return rc;
            }
            u32 take = secs_per_blk - sec_in_blk;
            if (take > rem_sects)
                take = rem_sects;
            memcpy(buf + (usize)done * 512U, ctrl->dma_buf_ + (usize)sec_in_blk * 512U, take * 512U);
            done += take;
        }
    }
    kmutex__unlock(&ctrl->lock_);
    return 0;
}
static int nvme__blk_write(void *ctx_ptr, u64 lba, u32 cnt, const u8 *buf, bool is_contig)
{
    struct nvme_ns *ns = (struct nvme_ns *)ctx_ptr;
    if (!ns || !ns->ctrl_ || !buf)
        return -err_inval;
    if (lba + (u64)cnt < lba || lba + (u64)cnt > ns->sectors_512_)
        return -err_inval;
    struct nvme_ctrl *ctrl = ns->ctrl_;
    u32 max_sects = ctrl->max_xfer_bytes_ / 512U;
    if (max_sects == 0)
        max_sects = 8U;
    kmutex__lock(&ctrl->lock_);
    if (ns->lba_sz_ == 512U)
    {
        u32 done = 0;
        while (done < cnt)
        {
            u32 chunk = cnt - done;
            if (chunk > max_sects)
                chunk = max_sects;
            u32 bytes = chunk * 512U;
            const u8 *src = buf + (usize)done * 512U;
            bool can_direct = is_contig && (((u64)src & 0xFFFULL) == 0) && ((u64)src <= 0x1000000000ULL - (u64)bytes);
            u64 dma_phys = can_direct ? (u64)src : (u64)ctrl->dma_buf_;
            if (!can_direct)
                memcpy(ctrl->dma_buf_, src, bytes);
            int rc = nvme_rw_blocks__(ns, 0x01, lba + done, chunk, dma_phys);
            if (rc != 0)
            {
                kmutex__unlock(&ctrl->lock_);
                return rc;
            }
            done += chunk;
        }
    }
    else
    {
        u32 secs_per_blk = ns->lba_sz_ / 512U;
        u32 max_dev_blks = ctrl->max_xfer_bytes_ / ns->lba_sz_;
        if (max_dev_blks == 0)
            max_dev_blks = 1U;
        u32 done = 0;
        while (done < cnt)
        {
            u64 dev_blk = (lba + done) / secs_per_blk;
            u32 sec_in_blk = (u32)((lba + done) % secs_per_blk);
            u32 rem_sects = cnt - done;
            if (sec_in_blk == 0 && rem_sects >= secs_per_blk)
            {
                u32 n_blks = rem_sects / secs_per_blk;
                if (n_blks > max_dev_blks)
                    n_blks = max_dev_blks;
                u32 bytes = n_blks * ns->lba_sz_;
                const u8 *src = buf + (usize)done * 512U;
                bool can_direct = is_contig && (((u64)src & 0xFFFULL) == 0) && ((u64)src <= 0x1000000000ULL - (u64)bytes);
                u64 dma_phys = can_direct ? (u64)src : (u64)ctrl->dma_buf_;
                if (!can_direct)
                    memcpy(ctrl->dma_buf_, src, bytes);
                int wrc = nvme_rw_blocks__(ns, 0x01, dev_blk, n_blks, dma_phys);
                if (wrc != 0)
                {
                    kmutex__unlock(&ctrl->lock_);
                    return wrc;
                }
                done += n_blks * secs_per_blk;
                continue;
            }
            u32 take = secs_per_blk - sec_in_blk;
            if (take > rem_sects)
                take = rem_sects;
            if (sec_in_blk != 0 || take < secs_per_blk)
            {
                int rrc = nvme_rw_blocks__(ns, 0x02, dev_blk, 1, (u64)ctrl->dma_buf_);
                if (rrc != 0)
                {
                    kmutex__unlock(&ctrl->lock_);
                    return rrc;
                }
            }
            memcpy(ctrl->dma_buf_ + (usize)sec_in_blk * 512U, buf + (usize)done * 512U, take * 512U);
            int wrc = nvme_rw_blocks__(ns, 0x01, dev_blk, 1, (u64)ctrl->dma_buf_);
            if (wrc != 0)
            {
                kmutex__unlock(&ctrl->lock_);
                return wrc;
            }
            done += take;
        }
    }
    kmutex__unlock(&ctrl->lock_);
    return 0;
}
static void nvme__blk_flush(void *ctx_ptr)
{
    struct nvme_ns *ns = (struct nvme_ns *)ctx_ptr;
    if (!ns || !ns->ctrl_)
        return;
    struct nvme_ctrl *ctrl = ns->ctrl_;
    kmutex__lock(&ctrl->lock_);
    struct nvme_sqe cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0_ = 0x00;
    cmd.nsid_ = ns->nsid_;
    nvme_submit_sync__(ctrl, &ctrl->io_q_, &cmd, 0);
    kmutex__unlock(&ctrl->lock_);
}
static void nvme_fmt_ns_name(int ctrl_idx, u32 nsid, char *out, usize cap)
{
    usize pos = 0;
    const char *pfx = "nvme";
    while (*pfx && pos + 1 < cap)
        out[pos++] = *pfx++;
    if (pos + 1 < cap)
        out[pos++] = (char)('0' + (ctrl_idx % 10));
    if (pos + 1 < cap)
        out[pos++] = 'n';
    char digits[12];
    int nd = 0;
    u32 v = nsid;
    do
    {
        digits[nd++] = (char)('0' + (v % 10U));
        v /= 10U;
    } while (v > 0 && nd < 10);
    while (nd > 0 && pos + 1 < cap)
        out[pos++] = digits[--nd];
    out[pos] = '\0';
}
static bool nvme_probe_ns(struct nvme_ctrl *ctrl, u32 nsid)
{
    if (ctrl->ns_cnt_ >= NVME_MAX_NS_PER_CTRL || nsid == 0)
        return false;
    memset(ctrl->dma_buf_, 0, PAGE_SIZE);
    struct nvme_sqe cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0_ = 0x06;
    cmd.nsid_ = nsid;
    cmd.prp1_ = (u64)ctrl->dma_buf_;
    cmd.cdw10_ = 0;
    if (nvme_submit_sync__(ctrl, &ctrl->admin_q_, &cmd, 0) != 0)
        return false;
    u64 ns_blocks = *(const u64 *)ctrl->dma_buf_;
    if (ns_blocks == 0)
        return false;
    u8 nlbaf = ctrl->dma_buf_[25];
    u8 flbas_raw = ctrl->dma_buf_[26];
    u32 flbas = (nlbaf > 16U) ? ((u32)(flbas_raw & 0x0FU) | ((u32)(flbas_raw & 0x60U) >> 1)) : (u32)(flbas_raw & 0x0FU);
    if (flbas >= 64U || flbas > (u32)nlbaf)
        return false;
    u32 lbaf = *(const u32 *)(ctrl->dma_buf_ + 128U + flbas * 4U);
    if ((lbaf & 0xFFFFU) != 0)
        return false;
    u32 lbads = (lbaf >> 16) & 0xFFU;
    if (lbads < 9U || lbads > 12U)
        return false;
    u32 lba_sz = 1U << lbads;
    u64 lba_mult = (u64)(lba_sz / 512U);
    if (lba_mult == 0 || ns_blocks > (0xFFFFFFFFFFFFFFFFULL / lba_mult))
        return false;
    struct nvme_ns *ns = &ctrl->ns_[ctrl->ns_cnt_++];
    ns->ctrl_ = ctrl;
    ns->nsid_ = nsid;
    ns->lba_sz_ = lba_sz;
    ns->ns_blocks_ = ns_blocks;
    ns->sectors_512_ = ns_blocks * lba_mult;
    return true;
}
void nvme__init_dev(u8 bus, u8 slot, u8 func)
{
    if (nvme_ctrl_cnt__ >= NVME_MAX_CTRLS)
        return;
    u64 bar0_phys = 0;
    u64 map_sz = 0;
    bool is_io = false;
    if (!pci__fetch_bar_size(bus, slot, func, 0, &bar0_phys, &map_sz, &is_io) || is_io || !bar0_phys)
        return;
    if (map_sz < 0x1010ULL)
        return;
    if (map_sz > 262144ULL)
        map_sz = 262144ULL;
    pci__enable_bus_master(bus, slot, func);
    volatile u8 *mmio = (volatile u8 *)vmm__map_mmio(bar0_phys, map_sz);
    if (!mmio)
        return;
    u64 cap = nvme_r64(mmio, 0x00);
    u32 mqes = (u32)(cap & 0xFFFFU) + 1U;
    u32 cap_to = (u32)((cap >> 24) & 0xFFU);
    u32 dstrd = (u32)((cap >> 32) & 0x0FULL);
    u32 mpsmin = (u32)((cap >> 48) & 0x0FULL);
    if (mpsmin > 0 || mqes < 2U)
    {
        serial__puts("nvme: unsupported CAP (mpsmin / mqes)\n");
        return;
    }
    u64 dstrd_bytes = 4ULL << dstrd;
    if (0x1000ULL + 4ULL * dstrd_bytes > map_sz)
        return;
    u64 ready_us = (u64)cap_to * 500000ULL;
    if (ready_us < 1000000ULL)
        ready_us = 1000000ULL;
    nvme_w32(mmio, 0x14, nvme_r32(mmio, 0x14) & ~1U);
    if (!nvme_wait_rdy(mmio, false, ready_us))
        return;
    struct nvme_sqe *asq = (struct nvme_sqe *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
    struct nvme_cqe *acq = (struct nvme_cqe *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
    struct nvme_sqe *iosq = (struct nvme_sqe *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
    struct nvme_cqe *iocq = (struct nvme_cqe *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
    u64 *prp_list = (u64 *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
    u8 *dma_buf = (u8 *)pmm__malloc_pages_raw_flags(NVME_DMA_PAGES, PMM_NO_RECLAIM);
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
            pmm__mfree_pages(dma_buf, NVME_DMA_PAGES);
        return;
    }
    u16 io_depth = (mqes < NVME_Q_DEPTH) ? (u16)mqes : (u16)NVME_Q_DEPTH;
    nvme_w32(mmio, 0x24, (((u32)(NVME_Q_DEPTH - 1) << 16) | (u32)(NVME_Q_DEPTH - 1)));
    nvme_w64(mmio, 0x28, (u64)asq);
    nvme_w64(mmio, 0x30, (u64)acq);
    nvme_w32(mmio, 0x14, 1U | (6U << 16) | (4U << 20));
    if (!nvme_wait_rdy(mmio, true, ready_us))
        goto cleanup;
    struct nvme_ctrl *ctrl = &nvme_ctrls__[nvme_ctrl_cnt__];
    memset(ctrl, 0, sizeof(*ctrl));
    ctrl->mmio_ = mmio;
    ctrl->dstrd_bytes_ = (u32)dstrd_bytes;
    ctrl->max_xfer_bytes_ = NVME_DMA_PAGES * PAGE_SIZE;
    ctrl->admin_q_.sq_ = asq;
    ctrl->admin_q_.cq_ = acq;
    ctrl->admin_q_.depth_ = NVME_Q_DEPTH;
    ctrl->admin_q_.cq_phase_ = 1;
    ctrl->admin_q_.qid_ = 0;
    ctrl->io_q_.sq_ = iosq;
    ctrl->io_q_.cq_ = iocq;
    ctrl->io_q_.depth_ = io_depth;
    ctrl->io_q_.cq_phase_ = 1;
    ctrl->io_q_.qid_ = 1;
    ctrl->dma_buf_ = dma_buf;
    ctrl->prp_list_ = prp_list;
    kmutex__init(&ctrl->lock_);
    memset(dma_buf, 0, PAGE_SIZE);
    struct nvme_sqe cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0_ = 0x06;
    cmd.nsid_ = 0;
    cmd.prp1_ = (u64)dma_buf;
    cmd.cdw10_ = 1;
    if (nvme_submit_sync__(ctrl, &ctrl->admin_q_, &cmd, 0) != 0)
        goto cleanup;
    u8 mdts = dma_buf[77];
    u32 nn = *(const u32 *)(dma_buf + 516);
    if (mdts > 0 && mdts < 16U)
    {
        u32 mdts_bytes = 4096U << mdts;
        if (mdts_bytes < ctrl->max_xfer_bytes_)
            ctrl->max_xfer_bytes_ = mdts_bytes;
    }
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0_ = 0x09;
    cmd.cdw10_ = 0x07;
    cmd.cdw11_ = 0;
    (void)nvme_submit_sync__(ctrl, &ctrl->admin_q_, &cmd, 0);
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0_ = 0x05;
    cmd.prp1_ = (u64)iocq;
    cmd.cdw10_ = ((u32)(io_depth - 1U) << 16) | 1U;
    cmd.cdw11_ = 1U;
    if (nvme_submit_sync__(ctrl, &ctrl->admin_q_, &cmd, 0) != 0)
        goto cleanup;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0_ = 0x01;
    cmd.prp1_ = (u64)iosq;
    cmd.cdw10_ = ((u32)(io_depth - 1U) << 16) | 1U;
    cmd.cdw11_ = (1U << 16) | 1U;
    if (nvme_submit_sync__(ctrl, &ctrl->admin_q_, &cmd, 0) != 0)
        goto cleanup;
    u32 nsids[NVME_MAX_NS_PER_CTRL];
    int nsid_cnt = 0;
    memset(dma_buf, 0, PAGE_SIZE);
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0_ = 0x06;
    cmd.nsid_ = 0;
    cmd.prp1_ = (u64)dma_buf;
    cmd.cdw10_ = 0x02;
    if (nvme_submit_sync__(ctrl, &ctrl->admin_q_, &cmd, 0) == 0)
    {
        const u32 *list = (const u32 *)dma_buf;
        for (int i = 0; i < 1024 && nsid_cnt < NVME_MAX_NS_PER_CTRL; i++)
        {
            if (list[i] == 0)
                break;
            nsids[nsid_cnt++] = list[i];
        }
    }
    else
    {
        u32 limit = (nn == 0) ? 1U : nn;
        if (limit > NVME_MAX_NS_PER_CTRL)
            limit = NVME_MAX_NS_PER_CTRL;
        for (u32 id = 1; id <= limit; id++)
            nsids[nsid_cnt++] = id;
    }
    for (int i = 0; i < nsid_cnt; i++)
        (void)nvme_probe_ns(ctrl, nsids[i]);
    if (ctrl->ns_cnt_ == 0)
        goto cleanup;
    ctrl->idx_ = nvme_ctrl_cnt__;
    nvme_ctrl_cnt__++;
    serial__puts("nvme: ctrl #");
    serial__put_dec((u64)ctrl->idx_);
    serial__puts(" ready (qdepth=");
    serial__put_dec(io_depth);
    serial__puts(", max_xfer=");
    serial__put_dec(ctrl->max_xfer_bytes_ / 1024U);
    serial__puts(" KiB, ns=");
    serial__put_dec((u64)ctrl->ns_cnt_);
    serial__puts(")\n");
    for (int i = 0; i < ctrl->ns_cnt_; i++)
    {
        char name[16];
        nvme_fmt_ns_name(ctrl->idx_, ctrl->ns_[i].nsid_, name, sizeof(name));
        blk__register(-1, name, "nvme", ctrl->ns_[i].sectors_512_, 512, nvme__blk_read, nvme__blk_write, nvme__blk_flush, &ctrl->ns_[i]);
    }
    return;
cleanup:
    nvme_w32(mmio, 0x14, nvme_r32(mmio, 0x14) & ~1U);
    if (nvme_wait_rdy(mmio, false, ready_us))
    {
        pmm__mfree_page(asq);
        pmm__mfree_page(acq);
        pmm__mfree_page(iosq);
        pmm__mfree_page(iocq);
        pmm__mfree_page(prp_list);
        pmm__mfree_pages(dma_buf, NVME_DMA_PAGES);
    }
}

// end