// efi_boot.c
// last updated: 27/12/2026
#include "../krnl/types.h"
#include "../krnl/mm/e820.h"
#define EFIAPI __attribute__((ms_abi))
#define EFI_SUCCESS 0ULL
struct efi_guid
{
    u32 data1_;
    u16 data2_;
    u16 data3_;
    u8 data4_[8];
} __attribute__((packed));
struct efi_table_hdr
{
    u64 signature_;
    u32 revision_;
    u32 header_size_;
    u32 crc32_;
    u32 reserved_;
};
struct efi_text_out
{
    void *reset_;
    u64(EFIAPI *output_string_)(struct efi_text_out *self, const u16 *str);
};
struct efi_mem_desc
{
    u32 type_;
    u32 pad_;
    u64 phys_start_;
    u64 virt_start_;
    u64 num_pages_;
    u64 attr_;
};
struct efi_boot_services
{
    struct efi_table_hdr hdr_;
    void *raise_tpl_;
    void *restore_tpl_;
    u64(EFIAPI *alloc_pages_)(int type, int mem_type, u64 pages, u64 *mem);
    u64(EFIAPI *free_pages_)(u64 mem, u64 pages);
    u64(EFIAPI *get_mem_map_)(u64 *map_sz, struct efi_mem_desc *map, u64 *map_key, u64 *desc_sz, u32 *desc_ver);
    u64(EFIAPI *alloc_pool_)(int pool_type, u64 size, void **buf);
    u64(EFIAPI *free_pool_)(void *buf);
    void *ev_fns_[6];
    void *proto_fns_[3];
    u64(EFIAPI *handle_protocol_)(void *handle, const struct efi_guid *proto, void **iface);
    void *rsvd_;
    void *reg_proto_;
    void *loc_handle_;
    void *loc_devpath_;
    void *inst_cfg_;
    void *img_fns_[4];
    u64(EFIAPI *exit_boot_services_)(void *image_handle, u64 map_key);
    void *misc_fns_[10];
    u64(EFIAPI *locate_protocol_)(const struct efi_guid *proto, void *reg, void **iface);
};
struct efi_cfg_table
{
    struct efi_guid vendor_guid_;
    void *vendor_table_;
};
struct efi_system_table
{
    struct efi_table_hdr hdr_;
    u16 *fw_vendor_;
    u32 fw_revision_;
    u32 pad_;
    void *con_in_handle_;
    void *con_in_;
    void *con_out_handle_;
    struct efi_text_out *con_out_;
    void *std_err_handle_;
    struct efi_text_out *std_err_;
    void *runtime_services_;
    struct efi_boot_services *boot_services_;
    u64 num_table_entries_;
    struct efi_cfg_table *cfg_table_;
};
struct efi_loaded_image
{
    u32 revision_;
    u32 pad_;
    void *parent_handle_;
    struct efi_system_table *sys_table_;
    void *device_handle_;
};
struct efi_file
{
    u64 revision_;
    u64(EFIAPI *open_)(struct efi_file *self, struct efi_file **new_h, const u16 *name, u64 mode, u64 attrs);
    u64(EFIAPI *close_)(struct efi_file *self);
    void *delete_;
    u64(EFIAPI *read_)(struct efi_file *self, u64 *buf_sz, void *buf);
    void *write_;
    void *get_pos_;
    void *set_pos_;
    u64(EFIAPI *get_info_)(struct efi_file *self, const struct efi_guid *info_type, u64 *buf_sz, void *buf);
};
struct efi_simple_fs
{
    u64 revision_;
    u64(EFIAPI *open_volume_)(struct efi_simple_fs *self, struct efi_file **root);
};
struct efi_file_info
{
    u64 size_;
    u64 file_size_;
    u64 phys_size_;
    u8 times_[48];
    u64 attr_;
    u16 file_name_[128];
};
struct efi_gop_mode_info
{
    u32 version_;
    u32 horiz_res_;
    u32 vert_res_;
    u32 pixel_format_;
    u32 pixel_info_[4];
    u32 pixels_per_scanline_;
};
struct efi_gop_mode
{
    u32 max_mode_;
    u32 mode_;
    struct efi_gop_mode_info *info_;
    u64 size_of_info_;
    u64 fb_base_;
    u64 fb_size_;
};
struct efi_gop
{
    u64(EFIAPI *query_mode_)(struct efi_gop *self, u32 mode_num, u64 *info_sz, struct efi_gop_mode_info **info);
    u64(EFIAPI *set_mode_)(struct efi_gop *self, u32 mode_num);
    void *blt_;
    struct efi_gop_mode *mode_;
};
static bool is_guid_eq(const struct efi_guid *a, const struct efi_guid *b)
{
    if (a->data1_ != b->data1_ || a->data2_ != b->data2_ || a->data3_ != b->data3_)
        return false;
    for (int i = 0; i < 8; i++)
    {
        if (a->data4_[i] != b->data4_[i])
            return false;
    }
    return true;
}
static void efi_zero(void *dst, u64 len)
{
    volatile u8 *p = (volatile u8 *)dst;
    for (u64 i = 0; i < len; i++)
        p[i] = 0;
}
static void efi_copy(void *dst, const void *src, u64 len)
{
    volatile u8 *d = (volatile u8 *)dst;
    const volatile u8 *s = (const volatile u8 *)src;
    if (d > s && d < s + len)
    {
        for (u64 i = len; i > 0; i--)
            d[i - 1] = s[i - 1];
        return;
    }
    for (u64 i = 0; i < len; i++)
        d[i] = s[i];
}
static u32 efi_type_to_e820(u32 t)
{
    if (t == 7 || t == 3 || t == 4 || t == 1 || t == 2)
        return E820_USABLE;
    if (t == 9)
        return E820_ACPI_RECLAIMABLE;
    if (t == 10)
        return E820_ACPI_NVS;
    return E820_RESERVED;
}
static u32 build_e820_into(const u8 *map_buf, u64 map_sz, u64 desc_sz, struct e820_entry *out, u32 max_entries)
{
    if (!map_buf || !out || max_entries == 0 || desc_sz < sizeof(struct efi_mem_desc))
        return 0;
    u32 cnt = 0;
    for (u64 off = 0; off + desc_sz <= map_sz; off += desc_sz)
    {
        const struct efi_mem_desc *d = (const struct efi_mem_desc *)(map_buf + off);
        if (d->num_pages_ == 0 || d->num_pages_ > (~0ULL >> 12))
            continue;
        u64 base = d->phys_start_;
        u64 len = d->num_pages_ * 4096ULL;
        u32 etype = efi_type_to_e820(d->type_);
        if (base > ~0ULL - len)
            len = ~0ULL - base;
        if (len == 0)
            continue;
        if (cnt > 0 &&
            out[cnt - 1].type_ == etype &&
            out[cnt - 1].base_addr_ <= ~0ULL - out[cnt - 1].len_ &&
            out[cnt - 1].base_addr_ + out[cnt - 1].len_ == base &&
            out[cnt - 1].len_ <= ~0ULL - len)
        {
            out[cnt - 1].len_ += len;
            continue;
        }
        if (cnt < max_entries)
        {
            out[cnt].base_addr_ = base;
            out[cnt].len_ = len;
            out[cnt].type_ = etype;
            out[cnt].acpi_ext_ = 1;
            cnt++;
        }
    }
    return cnt;
}
static bool is_gop_mode_usable(const struct efi_gop_mode_info *mi)
{
    if (!mi)
        return false;
    if (mi->pixel_format_ <= 1U)
        return true;
    if (mi->pixel_format_ == 2U)
        return mi->pixel_info_[0] != 0 && mi->pixel_info_[1] != 0 && mi->pixel_info_[2] != 0;
    return false;
}
static void efi_map_2m(volatile u64 *pml4, u64 phys_addr, u64 *pt_cur, u64 pt_end)
{
    u64 base = phys_addr & ~0x1FFFFFULL;
    if (base < 0x100000000ULL)
        return;
    u64 pml4_i = (base >> 39) & 0x1FFULL;
    u64 pdpt_i = (base >> 30) & 0x1FFULL;
    u64 pd_i = (base >> 21) & 0x1FFULL;
    if (!(pml4[pml4_i] & 1ULL))
    {
        if (*pt_cur + 0x1000ULL > pt_end)
            return;
        u64 page = *pt_cur;
        *pt_cur += 0x1000ULL;
        efi_zero((void *)page, 0x1000ULL);
        pml4[pml4_i] = page | 0x03ULL;
    }
    volatile u64 *pdpt = (volatile u64 *)(pml4[pml4_i] & 0x000FFFFFFFFFF000ULL);
    if (!(pdpt[pdpt_i] & 1ULL))
    {
        if (*pt_cur + 0x1000ULL > pt_end)
            return;
        u64 page = *pt_cur;
        *pt_cur += 0x1000ULL;
        efi_zero((void *)page, 0x1000ULL);
        pdpt[pdpt_i] = page | 0x03ULL;
    }
    volatile u64 *pd = (volatile u64 *)(pdpt[pdpt_i] & 0x000FFFFFFFFFF000ULL);
    pd[pd_i] = base | 0x83ULL;
}
static void efi_map_window(volatile u64 *pml4, u64 addr, u64 *pt_cur, u64 pt_end)
{
    if (addr >= 0x200000ULL)
        efi_map_2m(pml4, addr - 0x200000ULL, pt_cur, pt_end);
    efi_map_2m(pml4, addr, pt_cur, pt_end);
    if (addr + 0x200000ULL > addr)
        efi_map_2m(pml4, addr + 0x200000ULL, pt_cur, pt_end);
}
static bool efi_alloc_safe_low4g(struct efi_boot_services *bs, u64 pages, u64 *out_addr)
{
    if (!bs || pages == 0 || !out_addr)
        return false;
    u64 rej[16];
    int n_rej = 0;
    u64 got = 0;
    for (int tries = 0; tries < 16; tries++)
    {
        u64 addr = 0xFFFFFFFFULL;
        if (bs->alloc_pages_(1, 2, pages, &addr) != EFI_SUCCESS || !addr)
            break;
        if (addr >= 0x800000ULL && addr <= 0x100000000ULL - pages * 4096ULL)
        {
            got = addr;
            break;
        }
        rej[n_rej++] = addr;
    }
    for (int i = 0; i < n_rej; i++)
        bs->free_pages_(rej[i], pages);
    if (!got)
        return false;
    *out_addr = got;
    return true;
}
EFIAPI u64 efi_main(void *image_handle, struct efi_system_table *st)
{
    static const struct efi_guid loaded_img_guid = {0x5B1B31A1U, 0x9562U, 0x11D2U, {0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
    static const struct efi_guid simple_fs_guid = {0x0964E5B22U, 0x6459U, 0x11D2U, {0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
    static const struct efi_guid file_info_guid = {0x09576E92U, 0x6D3FU, 0x11D2U, {0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
    static const struct efi_guid gop_guid = {0x9042A9DEU, 0x23DCU, 0x4A38U, {0x96, 0xFB, 0x7A, 0xDE, 0xD0, 0x80, 0x51, 0x6A}};
    static const struct efi_guid acpi20_guid = {0x8868E871U, 0xE4F1U, 0x11D3U, {0xBC, 0x22, 0x00, 0x80, 0xC7, 0x3C, 0x88, 0x81}};
    static const struct efi_guid acpi10_guid = {0xEB9D2D30U, 0x2D88U, 0x11D3U, {0x9A, 0x16, 0x00, 0x90, 0x27, 0x3F, 0xC1, 0x4D}};
    struct efi_boot_services *bs = st->boot_services_;
    if (st->con_out_)
        st->con_out_->output_string_(st->con_out_, u"TriestaOS UEFI loader\r\n");
    struct efi_loaded_image *li = 0;
    if (bs->handle_protocol_(image_handle, &loaded_img_guid, (void **)&li) != EFI_SUCCESS || !li)
        return 1;
    struct efi_simple_fs *sfs = 0;
    if (bs->handle_protocol_(li->device_handle_, &simple_fs_guid, (void **)&sfs) != EFI_SUCCESS || !sfs)
        return 1;
    struct efi_file *root = 0;
    if (sfs->open_volume_(sfs, &root) != EFI_SUCCESS || !root)
        return 1;
    struct efi_file *kfile = 0;
    if (root->open_(root, &kfile, u"\\EFI\\TRIESTA\\kernel.bin", 1ULL, 0ULL) != EFI_SUCCESS || !kfile)
    {
        if (root->open_(root, &kfile, u"\\kernel.bin", 1ULL, 0ULL) != EFI_SUCCESS || !kfile)
            return 1;
    }
    struct efi_file_info finfo;
    u64 info_sz = sizeof(finfo);
    if (kfile->get_info_(kfile, &file_info_guid, &info_sz, &finfo) != EFI_SUCCESS)
        return 1;
    u64 k_sz = finfo.file_size_;
    if (k_sz == 0 || k_sz > 0x600000ULL)
        return 1;
    u64 k_pages = (k_sz + 4095ULL) / 4096ULL;
    u64 k_buf = 0;
    if (!efi_alloc_safe_low4g(bs, k_pages, &k_buf))
        return 1;
    u64 ext_e820_buf = 0;
    u64 ext_e820_pages = ((u64)BOOT_E820_EXT_MAX * sizeof(struct e820_entry) + 4095ULL) / 4096ULL;
    if (!efi_alloc_safe_low4g(bs, ext_e820_pages, &ext_e820_buf))
        return 1;
    u64 extra_pt_buf = 0;
    u64 extra_pt_pages = 16ULL;
    if (!efi_alloc_safe_low4g(bs, extra_pt_pages, &extra_pt_buf))
        return 1;
    u64 read_sz = k_sz;
    if (kfile->read_(kfile, &read_sz, (void *)k_buf) != EFI_SUCCESS || read_sz != k_sz)
        return 1;
    kfile->close_(kfile);
    root->close_(root);
    u64 fb_base = 0;
    u64 fb_size = 0;
    u16 fb_pitch = 0;
    u8 fb_bpp = 0;
    u16 fb_w = 0;
    u16 fb_h = 0;
    u32 fb_fmt = BOOT_FB_FMT_BGRX;
    u32 fb_rmask = 0x00FF0000U;
    u32 fb_gmask = 0x0000FF00U;
    u32 fb_bmask = 0x000000FFU;
    struct efi_gop *gop = 0;
    if (bs->locate_protocol_(&gop_guid, 0, (void **)&gop) == EFI_SUCCESS && gop && gop->mode_)
    {
        u32 best_mode = gop->mode_->mode_;
        bool has_best = is_gop_mode_usable(gop->mode_->info_);
        bool keep_native = false;
        if (has_best && gop->mode_->info_->horiz_res_ >= 1024U && gop->mode_->info_->vert_res_ >= 768U &&
            gop->mode_->info_->horiz_res_ <= 3840U && gop->mode_->info_->vert_res_ <= 2160U)
        {
            keep_native = true;
        }
        u64 best_pixels = has_best ? ((u64)gop->mode_->info_->horiz_res_ * (u64)gop->mode_->info_->vert_res_) : 0ULL;
        if (!keep_native)
        {
            u32 hi_mode = best_mode;
            u64 hi_pixels = best_pixels;
            bool has_hi = false;
            for (u32 m = 0; m < gop->mode_->max_mode_; m++)
            {
                u64 msz = 0;
                struct efi_gop_mode_info *mi = 0;
                if (gop->query_mode_(gop, m, &msz, &mi) != EFI_SUCCESS || !mi)
                    continue;
                if (!is_gop_mode_usable(mi))
                    continue;
                if (mi->horiz_res_ > 3840U || mi->vert_res_ > 2160U)
                    continue;
                u64 px = (u64)mi->horiz_res_ * (u64)mi->vert_res_;
                if (mi->horiz_res_ <= 1920U && mi->vert_res_ <= 1080U)
                {
                    if (!has_best || px > best_pixels)
                    {
                        best_mode = m;
                        best_pixels = px;
                        has_best = true;
                    }
                }
                else if (px > hi_pixels)
                {
                    hi_mode = m;
                    hi_pixels = px;
                    has_hi = true;
                }
            }
            if (has_hi && (!has_best || best_pixels < (1024ULL * 768ULL)))
            {
                best_mode = hi_mode;
                has_best = true;
            }
        }
        if (has_best && best_mode != gop->mode_->mode_)
            gop->set_mode_(gop, best_mode);
        if (is_gop_mode_usable(gop->mode_->info_))
        {
            const struct efi_gop_mode_info *mi = gop->mode_->info_;
            fb_base = gop->mode_->fb_base_;
            fb_size = gop->mode_->fb_size_;
            fb_w = (u16)mi->horiz_res_;
            fb_h = (u16)mi->vert_res_;
            fb_pitch = (u16)(mi->pixels_per_scanline_ * 4U);
            fb_bpp = 32;
            if (mi->pixel_format_ == 0U)
            {
                fb_fmt = BOOT_FB_FMT_RGBX;
                fb_rmask = 0x000000FFU;
                fb_gmask = 0x0000FF00U;
                fb_bmask = 0x00FF0000U;
            }
            else if (mi->pixel_format_ == 1U)
            {
                fb_fmt = BOOT_FB_FMT_BGRX;
                fb_rmask = 0x00FF0000U;
                fb_gmask = 0x0000FF00U;
                fb_bmask = 0x000000FFU;
            }
            else
            {
                fb_fmt = BOOT_FB_FMT_BITMASK;
                fb_rmask = mi->pixel_info_[0];
                fb_gmask = mi->pixel_info_[1];
                fb_bmask = mi->pixel_info_[2];
            }
        }
    }
    u64 rsdp_phys = 0;
    for (u64 i = 0; i < st->num_table_entries_; i++)
    {
        const struct efi_cfg_table *t = &st->cfg_table_[i];
        if (is_guid_eq(&t->vendor_guid_, &acpi20_guid))
        {
            rsdp_phys = (u64)t->vendor_table_;
            break;
        }
        if (is_guid_eq(&t->vendor_guid_, &acpi10_guid) && !rsdp_phys)
            rsdp_phys = (u64)t->vendor_table_;
    }
    u64 map_sz = 0;
    u64 map_key = 0;
    u64 desc_sz = 0;
    u32 desc_ver = 0;
    void *map_buf = 0;
    bool is_exited = false;
    for (int tries = 0; tries < 5; tries++)
    {
        map_sz = 0;
        bs->get_mem_map_(&map_sz, 0, &map_key, &desc_sz, &desc_ver);
        map_sz += desc_sz * 8ULL;
        if (map_buf)
            bs->free_pool_(map_buf);
        map_buf = 0;
        if (bs->alloc_pool_(2, map_sz, &map_buf) != EFI_SUCCESS || !map_buf)
            return 1;
        if (bs->get_mem_map_(&map_sz, (struct efi_mem_desc *)map_buf, &map_key, &desc_sz, &desc_ver) != EFI_SUCCESS)
            continue;
        if (bs->exit_boot_services_(image_handle, map_key) == EFI_SUCCESS)
        {
            is_exited = true;
            break;
        }
    }
    if (!is_exited)
        return 1;
    __asm__ __volatile__("cli");
    u32 ext_cnt = build_e820_into((const u8 *)map_buf, map_sz, desc_sz, (struct e820_entry *)ext_e820_buf, BOOT_E820_EXT_MAX);
    efi_zero((void *)0x1000ULL, 0x6000ULL);
    volatile u64 *pml4 = (volatile u64 *)0x1000ULL;
    volatile u64 *pdpt = (volatile u64 *)0x2000ULL;
    pml4[0] = 0x2007ULL;
    pdpt[0] = 0x3003ULL;
    pdpt[1] = 0x4003ULL;
    pdpt[2] = 0x5003ULL;
    pdpt[3] = 0x6003ULL;
    volatile u64 *pd = (volatile u64 *)0x3000ULL;
    for (u64 i = 0; i < 2048ULL; i++)
        pd[i] = (i * 0x200000ULL) | 0x83ULL;
    u64 cur_rip = 0;
    u64 cur_rsp = 0;
    __asm__ __volatile__("leaq (%%rip), %0" : "=r"(cur_rip));
    __asm__ __volatile__("mov %%rsp, %0" : "=r"(cur_rsp));
    u64 pt_cur = extra_pt_buf;
    u64 pt_end = extra_pt_buf + extra_pt_pages * 4096ULL;
    efi_map_window(pml4, cur_rip, &pt_cur, pt_end);
    efi_map_window(pml4, cur_rsp, &pt_cur, pt_end);
    u64 cr4_val = 0;
    __asm__ __volatile__("mov %%cr4, %0" : "=r"(cr4_val));
    cr4_val |= (1ULL << 5) | (1ULL << 9) | (1ULL << 10);
    __asm__ __volatile__("mov %0, %%cr4" : : "r"(cr4_val) : "memory");
    u32 efer_lo = 0;
    u32 efer_hi = 0;
    __asm__ __volatile__("rdmsr" : "=a"(efer_lo), "=d"(efer_hi) : "c"(0xC0000080U));
    efer_lo |= (1U << 8) | (1U << 11);
    __asm__ __volatile__("wrmsr" : : "a"(efer_lo), "d"(efer_hi), "c"(0xC0000080U) : "memory");
    __asm__ __volatile__("mov %0, %%cr3" : : "r"(0x1000ULL) : "memory");
    u32 leg_cnt = ext_cnt > 40U ? 40U : ext_cnt;
    efi_copy(E820_ARRAY_PTR, (const void *)ext_e820_buf, (u64)leg_cnt * sizeof(struct e820_entry));
    *E820_COUNT_PTR = leg_cnt;
    *(volatile u32 *)0x0900 = (u32)(fb_base & 0xFFFFFFFFU);
    *(volatile u16 *)0x0904 = fb_pitch;
    *(volatile u8 *)0x0906 = fb_bpp;
    *(volatile u16 *)0x0908 = fb_w;
    *(volatile u16 *)0x090A = fb_h;
    *(volatile u32 *)0x090C = BOOT_EXT_MAGIC;
    *(volatile u64 *)0x0910 = rsdp_phys;
    *(volatile u64 *)0x0918 = fb_base;
    volatile struct boot_ext_info *ext = BOOT_EXT_INFO_PTR;
    ext->version_ = BOOT_EXT_VERSION;
    ext->fb_fmt_ = fb_fmt;
    ext->fb_red_mask_ = fb_rmask;
    ext->fb_green_mask_ = fb_gmask;
    ext->fb_blue_mask_ = fb_bmask;
    ext->ext_e820_cnt_ = ext_cnt;
    ext->ext_e820_phys_ = ext_e820_buf;
    ext->fb_size_ = fb_size;
    volatile u64 *gdt = (volatile u64 *)0x0A00ULL;
    gdt[0] = 0ULL;
    gdt[1] = 0x00AF9A000000FFFFULL;
    gdt[2] = 0x00AF92000000FFFFULL;
    struct
    {
        u16 limit_;
        u64 base_;
    } __attribute__((packed)) gdtr;
    gdtr.limit_ = 23U;
    gdtr.base_ = 0x0A00ULL;
    __asm__ __volatile__(
        "lgdt %0\n\t"
        "mov $0x10, %%ax\n\t"
        "mov %%ax, %%ds\n\t"
        "mov %%ax, %%es\n\t"
        "mov %%ax, %%fs\n\t"
        "mov %%ax, %%gs\n\t"
        "mov %%ax, %%ss\n\t"
        "pushq $0x08\n\t"
        "leaq 1f(%%rip), %%rax\n\t"
        "pushq %%rax\n\t"
        "lretq\n\t"
        "1:\n\t"
        : : "m"(gdtr) : "rax", "memory");
    efi_copy((void *)0x100000ULL, (const void *)k_buf, k_sz);
    __asm__ __volatile__(
        "mov $0x800000, %%rsp\n\t"
        "xor %%rbp, %%rbp\n\t"
        "mov $0x100000, %%rax\n\t"
        "call *%%rax\n\t"
        "1: hlt\n\t"
        "jmp 1b\n\t"
        : : : "rax", "memory");
    return 0;
}

// end