// psf.h
// last updated: 25/12/2026
#pragma once
#include "types.h"
#define PSF_MAX_UNICODE_ENT 4096
struct psf_uc_ent
{
    u32 cp_;
    u16 glyph_;
};
struct psf_font
{
    u8 *glyphs_;
    u32 glyph_cnt_;
    u32 width_;
    u32 height_;
    u32 stride_;
    u32 glyph_sz_;
    struct psf_uc_ent *uc_map_;
    u32 uc_cnt_;
    bool is_loaded_;
};
void psf__unload(struct psf_font *font);
bool psf__load_mem(struct psf_font *font, const u8 *data, usize len);
const u8 *psf__glyph_bits(const struct psf_font *font, u32 cp);

// end