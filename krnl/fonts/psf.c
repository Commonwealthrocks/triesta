// psf.c
// last updated: 25/12/2026
#include "psf.h"
#include "dlib/string.h"
#include "mm/heap.h"
#define PSF1_MAGIC0 0x36U
#define PSF1_MAGIC1 0x04U
#define PSF1_MODE512 0x01U
#define PSF1_MODEHASTAB 0x02U
#define PSF1_MODEHASSEQ 0x04U
#define PSF2_MAGIC0 0x72U
#define PSF2_MAGIC1 0xB5U
#define PSF2_MAGIC2 0x4AU
#define PSF2_MAGIC3 0x86U
#define PSF2_HAS_UNICODE 0x01U
static u32 read_le32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static u16 read_le16(const u8 *p)
{
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}
void psf__unload(struct psf_font *font)
{
    if (!font)
        return;
    if (font->glyphs_)
        mfree_kern(font->glyphs_);
    if (font->uc_map_)
        mfree_kern(font->uc_map_);
    memset(font, 0, sizeof(*font));
}
static void psf_sort_uc(struct psf_uc_ent *arr, u32 cnt)
{
    for (u32 i = 1; i < cnt; i++)
    {
        struct psf_uc_ent key = arr[i];
        u32 j = i;
        while (j > 0 && arr[j - 1].cp_ > key.cp_)
        {
            arr[j] = arr[j - 1];
            j--;
        }
        arr[j] = key;
    }
}
static bool psf_decode_utf8(const u8 *p, usize rem, u32 *out_cp, usize *out_adv)
{
    if (rem == 0)
        return false;
    u8 b0 = p[0];
    if (b0 < 0x80U)
    {
        *out_cp = b0;
        *out_adv = 1;
        return true;
    }
    if ((b0 & 0xE0U) == 0xC0U && rem >= 2 && (p[1] & 0xC0U) == 0x80U)
    {
        *out_cp = ((u32)(b0 & 0x1FU) << 6) | (u32)(p[1] & 0x3FU);
        *out_adv = 2;
        return true;
    }
    if ((b0 & 0xF0U) == 0xE0U && rem >= 3 && (p[1] & 0xC0U) == 0x80U && (p[2] & 0xC0U) == 0x80U)
    {
        *out_cp = ((u32)(b0 & 0x0FU) << 12) | ((u32)(p[1] & 0x3FU) << 6) | (u32)(p[2] & 0x3FU);
        *out_adv = 3;
        return true;
    }
    if ((b0 & 0xF8U) == 0xF0U && rem >= 4 && (p[1] & 0xC0U) == 0x80U && (p[2] & 0xC0U) == 0x80U && (p[3] & 0xC0U) == 0x80U)
    {
        *out_cp = ((u32)(b0 & 0x07U) << 18) | ((u32)(p[1] & 0x3FU) << 12) | ((u32)(p[2] & 0x3FU) << 6) | (u32)(p[3] & 0x3FU);
        *out_adv = 4;
        return true;
    }
    *out_cp = 0xFFFDU;
    *out_adv = 1;
    return true;
}
static void psf1_parse_uc(struct psf_font *font, const u8 *tab, usize tab_len)
{
    struct psf_uc_ent *map = (struct psf_uc_ent *)malloc_kern((usize)PSF_MAX_UNICODE_ENT * sizeof(*map));
    if (!map)
        return;
    u32 cnt = 0;
    u32 g = 0;
    usize off = 0;
    bool is_in_seq = false;
    while (g < font->glyph_cnt_ && off + 2 <= tab_len)
    {
        u16 v = read_le16(tab + off);
        off += 2;
        if (v == 0xFFFFU)
        {
            g++;
            is_in_seq = false;
            continue;
        }
        if (v == 0xFFFEU)
        {
            is_in_seq = true;
            continue;
        }
        if (!is_in_seq && cnt < PSF_MAX_UNICODE_ENT)
        {
            map[cnt].cp_ = (u32)v;
            map[cnt].glyph_ = (u16)g;
            cnt++;
        }
    }
    if (cnt > 0)
    {
        psf_sort_uc(map, cnt);
        font->uc_map_ = map;
        font->uc_cnt_ = cnt;
    }
    else
    {
        mfree_kern(map);
    }
}
static void psf2_parse_uc(struct psf_font *font, const u8 *tab, usize tab_len)
{
    struct psf_uc_ent *map = (struct psf_uc_ent *)malloc_kern((usize)PSF_MAX_UNICODE_ENT * sizeof(*map));
    if (!map)
        return;
    u32 cnt = 0;
    u32 g = 0;
    usize off = 0;
    bool is_in_seq = false;
    while (g < font->glyph_cnt_ && off < tab_len)
    {
        u8 b = tab[off];
        if (b == 0xFFU)
        {
            off++;
            g++;
            is_in_seq = false;
            continue;
        }
        if (b == 0xFEU)
        {
            off++;
            is_in_seq = true;
            continue;
        }
        u32 cp = 0;
        usize adv = 1;
        psf_decode_utf8(tab + off, tab_len - off, &cp, &adv);
        off += adv;
        if (!is_in_seq && cnt < PSF_MAX_UNICODE_ENT)
        {
            map[cnt].cp_ = cp;
            map[cnt].glyph_ = (u16)g;
            cnt++;
        }
    }
    if (cnt > 0)
    {
        psf_sort_uc(map, cnt);
        font->uc_map_ = map;
        font->uc_cnt_ = cnt;
    }
    else
    {
        mfree_kern(map);
    }
}
bool psf__load_mem(struct psf_font *font, const u8 *data, usize len)
{
    if (!font || !data || len < 4)
        return false;
    struct psf_font tmp;
    memset(&tmp, 0, sizeof(tmp));
    if (len >= 32 && data[0] == PSF2_MAGIC0 && data[1] == PSF2_MAGIC1 &&
        data[2] == PSF2_MAGIC2 && data[3] == PSF2_MAGIC3)
    {
        u32 hdr_sz = read_le32(data + 8);
        u32 flags = read_le32(data + 12);
        u32 num = read_le32(data + 16);
        u32 gsz = read_le32(data + 20);
        u32 h = read_le32(data + 24);
        u32 w = read_le32(data + 28);
        u32 stride = (w + 7U) / 8U;
        if (hdr_sz < 32 || hdr_sz > len || num == 0 || num > 4096 ||
            w < 4 || w > 32 || h < 6 || h > 64 || gsz < stride * h || gsz > 512)
            return false;
        usize data_bytes = (usize)num * (usize)gsz;
        if (data_bytes > len - hdr_sz)
            return false;
        tmp.glyphs_ = (u8 *)malloc_kern(data_bytes);
        if (!tmp.glyphs_)
            return false;
        memcpy(tmp.glyphs_, data + hdr_sz, data_bytes);
        tmp.glyph_cnt_ = num;
        tmp.width_ = w;
        tmp.height_ = h;
        tmp.stride_ = stride;
        tmp.glyph_sz_ = gsz;
        tmp.is_loaded_ = true;
        if ((flags & PSF2_HAS_UNICODE) != 0 && hdr_sz + data_bytes < len)
            psf2_parse_uc(&tmp, data + hdr_sz + data_bytes, len - hdr_sz - data_bytes);
    }
    else if (data[0] == PSF1_MAGIC0 && data[1] == PSF1_MAGIC1)
    {
        u8 mode = data[2];
        u8 h = data[3];
        u32 num = (mode & PSF1_MODE512) ? 512U : 256U;
        if (h < 6 || h > 64)
            return false;
        usize data_bytes = (usize)num * (usize)h;
        if (4U + data_bytes > len)
            return false;
        tmp.glyphs_ = (u8 *)malloc_kern(data_bytes);
        if (!tmp.glyphs_)
            return false;
        memcpy(tmp.glyphs_, data + 4, data_bytes);
        tmp.glyph_cnt_ = num;
        tmp.width_ = 8U;
        tmp.height_ = (u32)h;
        tmp.stride_ = 1U;
        tmp.glyph_sz_ = (u32)h;
        tmp.is_loaded_ = true;
        if ((mode & (PSF1_MODEHASTAB | PSF1_MODEHASSEQ)) != 0 && 4U + data_bytes < len)
            psf1_parse_uc(&tmp, data + 4U + data_bytes, len - 4U - data_bytes);
    }
    else
    {
        return false;
    }
    psf__unload(font);
    *font = tmp;
    return true;
}
const u8 *psf__glyph_bits(const struct psf_font *font, u32 cp)
{
    if (!font || !font->is_loaded_ || !font->glyphs_ || font->glyph_cnt_ == 0)
        return 0;
    if (font->uc_map_ && font->uc_cnt_ > 0)
    {
        u32 lo = 0;
        u32 hi = font->uc_cnt_;
        while (lo < hi)
        {
            u32 mid = lo + (hi - lo) / 2U;
            if (font->uc_map_[mid].cp_ < cp)
                lo = mid + 1U;
            else
                hi = mid;
        }
        if (lo < font->uc_cnt_ && font->uc_map_[lo].cp_ == cp)
        {
            u32 g = font->uc_map_[lo].glyph_;
            if (g < font->glyph_cnt_)
                return font->glyphs_ + (usize)g * (usize)font->glyph_sz_;
        }
    }
    if (cp < font->glyph_cnt_)
        return font->glyphs_ + (usize)cp * (usize)font->glyph_sz_;
    u32 fallback = (0x3FU < font->glyph_cnt_) ? 0x3FU : 0U;
    return font->glyphs_ + (usize)fallback * (usize)font->glyph_sz_;
}

// end