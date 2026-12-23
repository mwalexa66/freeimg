/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_bitmap.c
 * @brief Slab-pooled bitmap container, 32-byte aligned pixel buffer allocator,
 *        fast scanline/pixel accessors, ICC/thumbnail/transparency handling,
 *        and binary-search X11/SVG named color lookup.
 */

#include "freeimg_bitmap.h"
#include "freeimg_alloc.h"
#include "freeimg_thread.h"
#include "freeimg_metadata.h"
#include "core/fi_mpool.h"
#include "core/fi_sbuf.h"
#include <string.h>

#define FI_PIXEL_ALIGNMENT 32U
#define FI_BI_RGB          0UL
#define FI_BI_BITFIELDS    3UL

struct freeimg_bitmap {
    /* Header + contiguous palette so freeimg_get_info() works directly with GDI */
    freeimg_bitmapinfoheader bih;
    freeimg_rgbquad          palette[256];

    freeimg_type             type;
    fi_u32                   red_mask;
    fi_u32                   green_mask;
    fi_u32                   blue_mask;
    unsigned int             line_bytes;
    unsigned int             pitch_bytes;

    fi_u8                   *pixels;
    int                      owns_pixels;
    int                      has_pixels;

    fi_u8                    transparent_table[256];
    int                      transparency_count;
    int                      is_transparent;

    int                      has_bkgnd;
    freeimg_rgbquad          bkgnd_color;

    freeimg_icc_profile      icc_profile;
    freeimg_bitmap          *thumbnail;

    /* Lazy O(1) per-model metadata hash tables (zero alloc when unused) */
    fi_htab                 *metadata[FREEIMG_MD_MODEL_COUNT];
};

static fi_mpool      *g_bmp_pool = NULL;
static freeimg_mutex *g_bmp_mtx  = NULL;

static void fi_bmp_ensure_pool(void)
{
    if (g_bmp_pool == NULL) {
        g_bmp_pool = fi_mpool_init(sizeof(struct freeimg_bitmap), 32);
    }
    if (g_bmp_mtx == NULL) {
        g_bmp_mtx = freeimg_mutex_create();
    }
}

void freeimg_bitmap_pool_shutdown(void)
{
    if (g_bmp_pool != NULL) {
        fi_mpool_kill(g_bmp_pool);
        g_bmp_pool = NULL;
    }
    if (g_bmp_mtx != NULL) {
        freeimg_mutex_destroy(g_bmp_mtx);
        g_bmp_mtx = NULL;
    }
}

/* =========================================================================
 * Geometry & Overflow-Safe Sizing Helpers
 * ========================================================================= */
unsigned int fi_calc_line(unsigned int width, unsigned int bpp)
{
    fi_u64 bits = (fi_u64)width * (fi_u64)bpp;
    return (unsigned int)((bits + 7U) >> 3);
}

unsigned int fi_calc_pitch(unsigned int line)
{
    return (line + 3U) & ~3U;
}

unsigned int fi_calc_used_palette_entries(unsigned int bpp)
{
    if (bpp >= 1U && bpp <= 8U) {
        return 1U << bpp;
    }
    return 0U;
}

unsigned int fi_default_bpp_for_type(freeimg_type type, unsigned int req_bpp)
{
    switch (type) {
        case FREEIMG_TYPE_BITMAP:
            if (req_bpp == 1U || req_bpp == 4U || req_bpp == 8U ||
                req_bpp == 16U || req_bpp == 24U || req_bpp == 32U) {
                return req_bpp;
            }
            return 8U;
        case FREEIMG_TYPE_UINT16:  return 16U;
        case FREEIMG_TYPE_INT16:   return 16U;
        case FREEIMG_TYPE_UINT32:  return 32U;
        case FREEIMG_TYPE_INT32:   return 32U;
        case FREEIMG_TYPE_FLOAT:   return 32U;
        case FREEIMG_TYPE_DOUBLE:  return 64U;
        case FREEIMG_TYPE_COMPLEX: return 128U;
        case FREEIMG_TYPE_RGB16:   return 48U;
        case FREEIMG_TYPE_RGBA16:  return 64U;
        case FREEIMG_TYPE_RGBF:    return 96U;
        case FREEIMG_TYPE_RGBAF:   return 128U;
        default:                   return 0U;
    }
}

static freeimg_bitmap *fi_bmp_alloc_struct(void)
{
    freeimg_bitmap *dib;

    if (g_freeimg_alloc.malloc_fn == NULL) {
        freeimg_alloc_init();
    }
    fi_bmp_ensure_pool();

    if (g_bmp_mtx != NULL && g_bmp_pool != NULL) {
        freeimg_mutex_lock(g_bmp_mtx);
        dib = (freeimg_bitmap *)fi_mpool_calloc(g_bmp_pool, 1, sizeof(struct freeimg_bitmap));
        freeimg_mutex_unlock(g_bmp_mtx);
    } else {
        dib = (freeimg_bitmap *)g_freeimg_alloc.calloc_fn(1, sizeof(struct freeimg_bitmap));
    }
    return dib;
}

static void fi_bmp_free_struct(freeimg_bitmap *dib)
{
    if (dib == NULL) {
        return;
    }
    if (g_bmp_mtx != NULL && g_bmp_pool != NULL) {
        int owned;
        freeimg_mutex_lock(g_bmp_mtx);
        owned = fi_mpool_owns(g_bmp_pool, dib);
        if (owned) {
            fi_mpool_free(g_bmp_pool, dib);
        }
        freeimg_mutex_unlock(g_bmp_mtx);
        if (!owned) {
            g_freeimg_alloc.free_fn(dib);
        }
    } else {
        g_freeimg_alloc.free_fn(dib);
    }
}

static void fi_bmp_init_masks(freeimg_bitmap *dib, unsigned int bpp,
                              unsigned int rmask, unsigned int gmask, unsigned int bmask)
{
    if (dib->type == FREEIMG_TYPE_BITMAP && bpp == 16U) {
        if (rmask == 0U && gmask == 0U && bmask == 0U) {
            dib->red_mask   = FREEIMG_16_555_RED_MASK;
            dib->green_mask = FREEIMG_16_555_GREEN_MASK;
            dib->blue_mask  = FREEIMG_16_555_BLUE_MASK;
        } else {
            dib->red_mask   = rmask;
            dib->green_mask = gmask;
            dib->blue_mask  = bmask;
        }
        dib->bih.compression = FI_BI_BITFIELDS;
    } else if (dib->type == FREEIMG_TYPE_BITMAP && (bpp == 24U || bpp == 32U)) {
        dib->red_mask   = (rmask != 0U) ? rmask : (fi_u32)FREEIMG_RGBA_RED_MASK;
        dib->green_mask = (gmask != 0U) ? gmask : (fi_u32)FREEIMG_RGBA_GREEN_MASK;
        dib->blue_mask  = (bmask != 0U) ? bmask : (fi_u32)FREEIMG_RGBA_BLUE_MASK;
        dib->bih.compression = FI_BI_RGB;
    } else {
        dib->red_mask   = 0U;
        dib->green_mask = 0U;
        dib->blue_mask  = 0U;
        dib->bih.compression = FI_BI_RGB;
    }
}

freeimg_bitmap EXPORT *freeimg_allocate_header_t(int header_only, freeimg_type type,
                                                 int width, int height, int bpp,
                                                 unsigned int red_mask,
                                                 unsigned int green_mask,
                                                 unsigned int blue_mask)
{
    freeimg_bitmap *dib;
    unsigned int actual_bpp;
    unsigned int line;
    unsigned int pitch;
    unsigned int w;
    unsigned int h;
    size_t pixel_bytes = 0;

    if (width < 0 || height < 0) {
        return NULL;
    }
    actual_bpp = fi_default_bpp_for_type(type, (unsigned int)bpp);
    if (actual_bpp == 0U) {
        return NULL;
    }

    w = (unsigned int)width;
    h = (unsigned int)height;

    /* Overflow check on line & pitch */
    if (w > 0U && ((fi_u64)w * (fi_u64)actual_bpp) > (fi_u64)0x7FFFFFFFUL * 8U) {
        return NULL;
    }
    line  = fi_calc_line(w, actual_bpp);
    pitch = fi_calc_pitch(line);

    if (!header_only && w > 0U && h > 0U) {
        if ((size_t)h > (((size_t)-1) - 1024) / (size_t)pitch) {
            return NULL;
        }
        pixel_bytes = (size_t)pitch * (size_t)h;
    }

    dib = fi_bmp_alloc_struct();
    if (dib == NULL) {
        return NULL;
    }

    dib->type        = type;
    dib->line_bytes  = line;
    dib->pitch_bytes = pitch;

    dib->bih.size             = (fi_u32)sizeof(freeimg_bitmapinfoheader);
    dib->bih.width            = (fi_i32)w;
    dib->bih.height           = (fi_i32)h;
    dib->bih.planes           = 1U;
    dib->bih.bit_count        = (fi_u16)actual_bpp;
    dib->bih.size_image       = (fi_u32)((pixel_bytes <= 0xFFFFFFFFUL) ? pixel_bytes : 0UL);
    dib->bih.x_pels_per_meter = 2835; /* ~72 DPI */
    dib->bih.y_pels_per_meter = 2835;
    dib->bih.clr_used         = (type == FREEIMG_TYPE_BITMAP)
                                ? (fi_u32)fi_calc_used_palette_entries(actual_bpp) : 0U;
    dib->bih.clr_important    = dib->bih.clr_used;

    fi_bmp_init_masks(dib, actual_bpp, red_mask, green_mask, blue_mask);

    if (!header_only && pixel_bytes > 0) {
        dib->pixels = (fi_u8 *)freeimg_aligned_malloc(pixel_bytes, FI_PIXEL_ALIGNMENT);
        if (dib->pixels == NULL) {
            fi_bmp_free_struct(dib);
            return NULL;
        }
        dib->owns_pixels = 1;
        dib->has_pixels  = 1;
    } else {
        dib->pixels      = NULL;
        dib->owns_pixels = 0;
        dib->has_pixels  = header_only ? 0 : 1;
    }

    return dib;
}

freeimg_bitmap EXPORT *freeimg_allocate_header(int header_only, int width, int height, int bpp,
                                               unsigned int red_mask,
                                               unsigned int green_mask,
                                               unsigned int blue_mask)
{
    return freeimg_allocate_header_t(header_only, FREEIMG_TYPE_BITMAP,
                                     width, height, bpp,
                                     red_mask, green_mask, blue_mask);
}

freeimg_bitmap EXPORT *freeimg_allocate_t(freeimg_type type, int width, int height, int bpp,
                                          unsigned int red_mask,
                                          unsigned int green_mask,
                                          unsigned int blue_mask)
{
    return freeimg_allocate_header_t(0, type, width, height, bpp,
                                     red_mask, green_mask, blue_mask);
}

freeimg_bitmap EXPORT *freeimg_allocate(int width, int height, int bpp,
                                        unsigned int red_mask,
                                        unsigned int green_mask,
                                        unsigned int blue_mask)
{
    return freeimg_allocate_header_t(0, FREEIMG_TYPE_BITMAP, width, height, bpp,
                                     red_mask, green_mask, blue_mask);
}

freeimg_bitmap EXPORT *freeimg_allocate_header_for_bits(fi_u8 *ext_bits, unsigned int ext_pitch,
                                                        freeimg_type type, int width, int height,
                                                        int bpp,
                                                        unsigned int red_mask,
                                                        unsigned int green_mask,
                                                        unsigned int blue_mask)
{
    freeimg_bitmap *dib;
    if (ext_bits == NULL || width <= 0 || height <= 0) {
        return NULL;
    }
    dib = freeimg_allocate_header_t(1, type, width, height, bpp, red_mask, green_mask, blue_mask);
    if (dib == NULL) {
        return NULL;
    }
    dib->pixels      = ext_bits;
    dib->pitch_bytes = (ext_pitch > 0U) ? ext_pitch : dib->pitch_bytes;
    dib->owns_pixels = 0;
    dib->has_pixels  = 1;
    return dib;
}

void fi_bitmap_copy_header_meta(freeimg_bitmap *dst, const freeimg_bitmap *src)
{
    if (dst == NULL || src == NULL) {
        return;
    }
    dst->bih.x_pels_per_meter = src->bih.x_pels_per_meter;
    dst->bih.y_pels_per_meter = src->bih.y_pels_per_meter;
    if (src->bih.clr_used > 0U && src->bih.clr_used <= 256U &&
        dst->bih.clr_used == src->bih.clr_used) {
        memcpy(dst->palette, src->palette, src->bih.clr_used * sizeof(freeimg_rgbquad));
    }
    memcpy(dst->transparent_table, src->transparent_table, 256);
    dst->transparency_count = src->transparency_count;
    dst->is_transparent     = src->is_transparent;
    dst->has_bkgnd          = src->has_bkgnd;
    dst->bkgnd_color        = src->bkgnd_color;

    if (src->icc_profile.data != NULL && src->icc_profile.size > 0U) {
        freeimg_icc_profile *icc = freeimg_create_icc_profile(dst, src->icc_profile.data,
                                                              (long)src->icc_profile.size);
        if (icc != NULL) {
            icc->flags = src->icc_profile.flags;
        }
    }
    if (src->thumbnail != NULL) {
        freeimg_set_thumbnail(dst, src->thumbnail);
    }
    freeimg_clone_metadata(dst, src);
}

freeimg_bitmap EXPORT *freeimg_clone(const freeimg_bitmap *dib)
{
    freeimg_bitmap *out;
    unsigned int y;
    unsigned int h;

    if (dib == NULL) {
        return NULL;
    }
    out = freeimg_allocate_header_t(!dib->has_pixels,
                                    dib->type,
                                    (int)dib->bih.width,
                                    (int)dib->bih.height,
                                    (int)dib->bih.bit_count,
                                    dib->red_mask,
                                    dib->green_mask,
                                    dib->blue_mask);
    if (out == NULL) {
        return NULL;
    }

    if (dib->has_pixels && dib->pixels != NULL && out->pixels != NULL) {
        h = (unsigned int)dib->bih.height;
        if (dib->pitch_bytes == out->pitch_bytes) {
            memcpy(out->pixels, dib->pixels, (size_t)out->pitch_bytes * (size_t)h);
        } else {
            unsigned int copy_line = (dib->line_bytes < out->line_bytes) ? dib->line_bytes : out->line_bytes;
            for (y = 0; y < h; y++) {
                memcpy(out->pixels + (size_t)y * out->pitch_bytes,
                       dib->pixels + (size_t)y * dib->pitch_bytes,
                       copy_line);
            }
        }
    }

    fi_bitmap_copy_header_meta(out, dib);
    return out;
}

void EXPORT freeimg_unload(freeimg_bitmap *dib)
{
    if (dib == NULL) {
        return;
    }
    fi_bitmap_clear_all_metadata(dib);
    freeimg_destroy_icc_profile(dib);
    if (dib->thumbnail != NULL) {
        freeimg_unload(dib->thumbnail);
        dib->thumbnail = NULL;
    }
    if (dib->owns_pixels && dib->pixels != NULL) {
        freeimg_aligned_free(dib->pixels);
        dib->pixels = NULL;
    }
    fi_bmp_free_struct(dib);
}

int EXPORT freeimg_has_pixels(const freeimg_bitmap *dib)
{
    return (dib != NULL && dib->has_pixels && dib->pixels != NULL) ? 1 : 0;
}

/* =========================================================================
 * Metadata Table Accessor (Internal)
 * ========================================================================= */
fi_htab *fi_bitmap_get_md_table(freeimg_bitmap *dib, freeimg_md_model model, int create)
{
    int idx = (int)model;
    if (dib == NULL || idx < 0 || idx >= FREEIMG_MD_MODEL_COUNT) {
        return NULL;
    }
    if (dib->metadata[idx] == NULL && create) {
        dib->metadata[idx] = fi_htab_init(17, fi_hash_fnv1a_str, fi_cmp_str);
    }
    return dib->metadata[idx];
}

static void fi_md_free_key_cb(void *ptr, void *user_ctx)
{
    (void)user_ctx;
    g_freeimg_alloc.free_fn(ptr);
}

static void fi_md_free_tag_cb(void *ptr, void *user_ctx)
{
    (void)user_ctx;
    freeimg_delete_tag((freeimg_tag *)ptr);
}

void fi_bitmap_clear_all_metadata(freeimg_bitmap *dib)
{
    int i;
    if (dib == NULL) {
        return;
    }
    for (i = 0; i < FREEIMG_MD_MODEL_COUNT; i++) {
        if (dib->metadata[i] != NULL) {
            fi_htab_kill(dib->metadata[i], fi_md_free_key_cb, fi_md_free_tag_cb);
            dib->metadata[i] = NULL;
        }
    }
}

/* =========================================================================
 * Geometry, DIB Info & Palette Accessors
 * ========================================================================= */
freeimg_type EXPORT freeimg_get_image_type(const freeimg_bitmap *dib)
{
    return (dib != NULL) ? dib->type : FREEIMG_TYPE_UNKNOWN;
}

int EXPORT freeimg_is_little_endian(void)
{
    fi_u16 x = 0x0001U;
    return (*((const fi_u8 *)&x) == 0x01U) ? 1 : 0;
}

fi_u8 EXPORT *freeimg_get_bits(freeimg_bitmap *dib)
{
    return (dib != NULL && dib->has_pixels) ? dib->pixels : NULL;
}

fi_u8 EXPORT *freeimg_get_scanline(freeimg_bitmap *dib, int scanline)
{
    if (dib == NULL || !dib->has_pixels || dib->pixels == NULL) {
        return NULL;
    }
    if (scanline < 0 || scanline >= dib->bih.height) {
        return NULL;
    }
    return dib->pixels + ((size_t)scanline * (size_t)dib->pitch_bytes);
}

unsigned int EXPORT freeimg_get_colors_used(const freeimg_bitmap *dib)
{
    return (dib != NULL) ? (unsigned int)dib->bih.clr_used : 0U;
}

unsigned int EXPORT freeimg_get_bpp(const freeimg_bitmap *dib)
{
    return (dib != NULL) ? (unsigned int)dib->bih.bit_count : 0U;
}

unsigned int EXPORT freeimg_get_width(const freeimg_bitmap *dib)
{
    return (dib != NULL && dib->bih.width > 0) ? (unsigned int)dib->bih.width : 0U;
}

unsigned int EXPORT freeimg_get_height(const freeimg_bitmap *dib)
{
    return (dib != NULL && dib->bih.height > 0) ? (unsigned int)dib->bih.height : 0U;
}

unsigned int EXPORT freeimg_get_line(const freeimg_bitmap *dib)
{
    return (dib != NULL) ? dib->line_bytes : 0U;
}

unsigned int EXPORT freeimg_get_pitch(const freeimg_bitmap *dib)
{
    return (dib != NULL) ? dib->pitch_bytes : 0U;
}

unsigned int EXPORT freeimg_get_dib_size(const freeimg_bitmap *dib)
{
    size_t sz;
    if (dib == NULL) {
        return 0U;
    }
    sz = sizeof(freeimg_bitmapinfoheader)
       + (size_t)dib->bih.clr_used * sizeof(freeimg_rgbquad)
       + (dib->has_pixels ? (size_t)dib->pitch_bytes * (size_t)dib->bih.height : 0);
    return (unsigned int)sz;
}

size_t EXPORT freeimg_get_memory_size(const freeimg_bitmap *dib)
{
    size_t sz;
    if (dib == NULL) {
        return 0;
    }
    sz = sizeof(struct freeimg_bitmap);
    if (dib->owns_pixels && dib->has_pixels) {
        sz += (size_t)dib->pitch_bytes * (size_t)dib->bih.height;
    }
    sz += (size_t)dib->icc_profile.size;
    if (dib->thumbnail != NULL) {
        sz += freeimg_get_memory_size(dib->thumbnail);
    }
    return sz;
}

freeimg_rgbquad EXPORT *freeimg_get_palette(freeimg_bitmap *dib)
{
    if (dib == NULL || dib->bih.clr_used == 0U) {
        return NULL;
    }
    return dib->palette;
}

unsigned int EXPORT freeimg_get_dots_per_meter_x(const freeimg_bitmap *dib)
{
    return (dib != NULL && dib->bih.x_pels_per_meter > 0) ? (unsigned int)dib->bih.x_pels_per_meter : 0U;
}

unsigned int EXPORT freeimg_get_dots_per_meter_y(const freeimg_bitmap *dib)
{
    return (dib != NULL && dib->bih.y_pels_per_meter > 0) ? (unsigned int)dib->bih.y_pels_per_meter : 0U;
}

void EXPORT freeimg_set_dots_per_meter_x(freeimg_bitmap *dib, unsigned int res)
{
    if (dib != NULL) {
        dib->bih.x_pels_per_meter = (fi_i32)res;
    }
}

void EXPORT freeimg_set_dots_per_meter_y(freeimg_bitmap *dib, unsigned int res)
{
    if (dib != NULL) {
        dib->bih.y_pels_per_meter = (fi_i32)res;
    }
}

freeimg_bitmapinfoheader EXPORT *freeimg_get_info_header(freeimg_bitmap *dib)
{
    return (dib != NULL) ? &dib->bih : NULL;
}

freeimg_bitmapinfo EXPORT *freeimg_get_info(freeimg_bitmap *dib)
{
    return (dib != NULL) ? (freeimg_bitmapinfo *)&dib->bih : NULL;
}

freeimg_color_type EXPORT freeimg_get_color_type(const freeimg_bitmap *dib)
{
    unsigned int bpp;
    unsigned int i;

    if (dib == NULL) {
        return FREEIMG_COLOR_MINISBLACK;
    }

    if (dib->type != FREEIMG_TYPE_BITMAP) {
        switch (dib->type) {
            case FREEIMG_TYPE_RGB16:
            case FREEIMG_TYPE_RGBF:
                return FREEIMG_COLOR_RGB;
            case FREEIMG_TYPE_RGBA16:
            case FREEIMG_TYPE_RGBAF:
                return FREEIMG_COLOR_RGBALPHA;
            default:
                return FREEIMG_COLOR_MINISBLACK;
        }
    }

    bpp = dib->bih.bit_count;
    if (bpp == 1U) {
        if (dib->palette[0].red == 0U && dib->palette[0].green == 0U && dib->palette[0].blue == 0U &&
            dib->palette[1].red == 255U && dib->palette[1].green == 255U && dib->palette[1].blue == 255U) {
            return FREEIMG_COLOR_MINISBLACK;
        }
        if (dib->palette[0].red == 255U && dib->palette[0].green == 255U && dib->palette[0].blue == 255U &&
            dib->palette[1].red == 0U && dib->palette[1].green == 0U && dib->palette[1].blue == 0U) {
            return FREEIMG_COLOR_MINISWHITE;
        }
        return FREEIMG_COLOR_PALETTE;
    }

    if (bpp == 4U || bpp == 8U) {
        unsigned int n = (unsigned int)dib->bih.clr_used;
        int is_linear_black = 1;
        int is_linear_white = 1;
        for (i = 0; i < n; i++) {
            fi_u8 expected_b = (bpp == 8U) ? (fi_u8)i : (fi_u8)(i * 17U);
            fi_u8 expected_w = (fi_u8)(255U - expected_b);
            if (dib->palette[i].red != dib->palette[i].green ||
                dib->palette[i].red != dib->palette[i].blue) {
                return FREEIMG_COLOR_PALETTE;
            }
            if (dib->palette[i].red != expected_b) {
                is_linear_black = 0;
            }
            if (dib->palette[i].red != expected_w) {
                is_linear_white = 0;
            }
        }
        if (is_linear_black) {
            return FREEIMG_COLOR_MINISBLACK;
        }
        if (is_linear_white) {
            return FREEIMG_COLOR_MINISWHITE;
        }
        return FREEIMG_COLOR_PALETTE;
    }

    if (bpp == 32U) {
        if (dib->icc_profile.flags & FREEIMG_ICC_COLOR_IS_CMYK) {
            return FREEIMG_COLOR_CMYK;
        }
        if (dib->has_pixels && dib->pixels != NULL) {
            unsigned int y;
            unsigned int x;
            unsigned int h = (unsigned int)dib->bih.height;
            unsigned int w = (unsigned int)dib->bih.width;
            for (y = 0; y < h; y++) {
                const fi_u8 *row = dib->pixels + (size_t)y * dib->pitch_bytes;
                for (x = 0; x < w; x++) {
                    if (row[x * 4U + FREEIMG_RGBA_ALPHA] != 255U) {
                        return FREEIMG_COLOR_RGBALPHA;
                    }
                }
            }
        }
        return FREEIMG_COLOR_RGB;
    }

    return FREEIMG_COLOR_RGB;
}

unsigned int EXPORT freeimg_get_red_mask(const freeimg_bitmap *dib)
{
    return (dib != NULL) ? (unsigned int)dib->red_mask : 0U;
}

unsigned int EXPORT freeimg_get_green_mask(const freeimg_bitmap *dib)
{
    return (dib != NULL) ? (unsigned int)dib->green_mask : 0U;
}

unsigned int EXPORT freeimg_get_blue_mask(const freeimg_bitmap *dib)
{
    return (dib != NULL) ? (unsigned int)dib->blue_mask : 0U;
}

/* =========================================================================
 * Transparency, Background Color, Thumbnail & ICC Profile
 * ========================================================================= */
unsigned int EXPORT freeimg_get_transparency_count(const freeimg_bitmap *dib)
{
    return (dib != NULL && dib->transparency_count > 0) ? (unsigned int)dib->transparency_count : 0U;
}

fi_u8 EXPORT *freeimg_get_transparency_table(freeimg_bitmap *dib)
{
    return (dib != NULL) ? dib->transparent_table : NULL;
}

void EXPORT freeimg_set_transparent(freeimg_bitmap *dib, int enabled)
{
    if (dib == NULL) {
        return;
    }
    if (dib->bih.bit_count <= 8U || dib->bih.bit_count == 32U ||
        dib->type == FREEIMG_TYPE_RGBA16 || dib->type == FREEIMG_TYPE_RGBAF) {
        dib->is_transparent = enabled ? 1 : 0;
    } else {
        dib->is_transparent = 0;
    }
}

void EXPORT freeimg_set_transparency_table(freeimg_bitmap *dib, const fi_u8 *table, int count)
{
    if (dib == NULL || dib->bih.bit_count > 8U) {
        return;
    }
    if (count < 0) {
        count = 0;
    }
    if (count > 256) {
        count = 256;
    }
    if (table != NULL && count > 0) {
        memcpy(dib->transparent_table, table, (size_t)count);
        dib->transparency_count = count;
        dib->is_transparent     = 1;
    } else {
        dib->transparency_count = 0;
        dib->is_transparent     = 0;
    }
}

int EXPORT freeimg_is_transparent(const freeimg_bitmap *dib)
{
    if (dib == NULL) {
        return 0;
    }
    if (dib->bih.bit_count == 32U ||
        dib->type == FREEIMG_TYPE_RGBA16 ||
        dib->type == FREEIMG_TYPE_RGBAF) {
        return dib->is_transparent ? 1 : 0;
    }
    return (dib->is_transparent && dib->transparency_count > 0) ? 1 : 0;
}

void EXPORT freeimg_set_transparent_index(freeimg_bitmap *dib, int index)
{
    if (dib == NULL || dib->bih.bit_count > 8U) {
        return;
    }
    if (index < 0) {
        dib->transparency_count = 0;
        dib->is_transparent     = 0;
        return;
    }
    if (index >= 256) {
        return;
    }
    memset(dib->transparent_table, 0xFF, 256);
    dib->transparent_table[index] = 0x00;
    dib->transparency_count = index + 1;
    dib->is_transparent     = 1;
}

int EXPORT freeimg_get_transparent_index(const freeimg_bitmap *dib)
{
    int i;
    if (dib == NULL || !dib->is_transparent || dib->transparency_count <= 0) {
        return -1;
    }
    for (i = 0; i < dib->transparency_count && i < 256; i++) {
        if (dib->transparent_table[i] == 0x00U) {
            return i;
        }
    }
    return -1;
}

int EXPORT freeimg_has_background_color(const freeimg_bitmap *dib)
{
    return (dib != NULL && dib->has_bkgnd) ? 1 : 0;
}

int EXPORT freeimg_get_background_color(const freeimg_bitmap *dib, freeimg_rgbquad *bkcolor)
{
    if (dib == NULL || bkcolor == NULL || !dib->has_bkgnd) {
        return 0;
    }
    *bkcolor = dib->bkgnd_color;
    return 1;
}

int EXPORT freeimg_set_background_color(freeimg_bitmap *dib, const freeimg_rgbquad *bkcolor)
{
    if (dib == NULL) {
        return 0;
    }
    if (bkcolor == NULL) {
        dib->has_bkgnd = 0;
        memset(&dib->bkgnd_color, 0, sizeof(dib->bkgnd_color));
    } else {
        dib->has_bkgnd   = 1;
        dib->bkgnd_color = *bkcolor;
    }
    return 1;
}

freeimg_bitmap EXPORT *freeimg_get_thumbnail(const freeimg_bitmap *dib)
{
    return (dib != NULL) ? dib->thumbnail : NULL;
}

int EXPORT freeimg_set_thumbnail(freeimg_bitmap *dib, const freeimg_bitmap *thumbnail)
{
    freeimg_bitmap *copy = NULL;
    if (dib == NULL) {
        return 0;
    }
    if (thumbnail != NULL) {
        copy = freeimg_clone(thumbnail);
        if (copy == NULL) {
            return 0;
        }
    }
    if (dib->thumbnail != NULL) {
        freeimg_unload(dib->thumbnail);
    }
    dib->thumbnail = copy;
    return 1;
}

freeimg_icc_profile EXPORT *freeimg_get_icc_profile(freeimg_bitmap *dib)
{
    return (dib != NULL) ? &dib->icc_profile : NULL;
}

freeimg_icc_profile EXPORT *freeimg_create_icc_profile(freeimg_bitmap *dib,
                                                       const void *data,
                                                       long size)
{
    if (dib == NULL) {
        return NULL;
    }
    freeimg_destroy_icc_profile(dib);
    if (data != NULL && size > 0L) {
        dib->icc_profile.data = g_freeimg_alloc.malloc_fn((size_t)size);
        if (dib->icc_profile.data == NULL) {
            return NULL;
        }
        memcpy(dib->icc_profile.data, data, (size_t)size);
        dib->icc_profile.size = (fi_u32)size;
    }
    return &dib->icc_profile;
}

void EXPORT freeimg_destroy_icc_profile(freeimg_bitmap *dib)
{
    if (dib == NULL) {
        return;
    }
    if (dib->icc_profile.data != NULL) {
        g_freeimg_alloc.free_fn(dib->icc_profile.data);
        dib->icc_profile.data = NULL;
    }
    dib->icc_profile.size  = 0U;
    dib->icc_profile.flags = FREEIMG_ICC_DEFAULT;
}

/* =========================================================================
 * Pixel Index & Color Accessors
 * ========================================================================= */
int EXPORT freeimg_get_pixel_index(const freeimg_bitmap *dib, unsigned int x, unsigned int y, fi_u8 *value)
{
    const fi_u8 *bits;
    if (dib == NULL || value == NULL || !dib->has_pixels || dib->pixels == NULL) {
        return 0;
    }
    if (dib->type != FREEIMG_TYPE_BITMAP || x >= (unsigned int)dib->bih.width || y >= (unsigned int)dib->bih.height) {
        return 0;
    }
    bits = dib->pixels + (size_t)y * dib->pitch_bytes;
    switch (dib->bih.bit_count) {
        case 1U:
            *value = (fi_u8)((bits[x >> 3] & (0x80U >> (x & 7U))) != 0U ? 1U : 0U);
            return 1;
        case 4U:
            *value = (fi_u8)((x & 1U) ? (bits[x >> 1] & 0x0FU) : (bits[x >> 1] >> 4));
            return 1;
        case 8U:
            *value = bits[x];
            return 1;
        default:
            return 0;
    }
}

int EXPORT freeimg_set_pixel_index(freeimg_bitmap *dib, unsigned int x, unsigned int y, const fi_u8 *value)
{
    fi_u8 *bits;
    if (dib == NULL || value == NULL || !dib->has_pixels || dib->pixels == NULL) {
        return 0;
    }
    if (dib->type != FREEIMG_TYPE_BITMAP || x >= (unsigned int)dib->bih.width || y >= (unsigned int)dib->bih.height) {
        return 0;
    }
    bits = dib->pixels + (size_t)y * dib->pitch_bytes;
    switch (dib->bih.bit_count) {
        case 1U:
            if (*value == 0U) {
                bits[x >> 3] &= (fi_u8)(~(0x80U >> (x & 7U)));
            } else {
                bits[x >> 3] |= (fi_u8)(0x80U >> (x & 7U));
            }
            return 1;
        case 4U:
            if (x & 1U) {
                bits[x >> 1] = (fi_u8)((bits[x >> 1] & 0xF0U) | (*value & 0x0FU));
            } else {
                bits[x >> 1] = (fi_u8)((bits[x >> 1] & 0x0FU) | ((*value & 0x0FU) << 4));
            }
            return 1;
        case 8U:
            bits[x] = *value;
            return 1;
        default:
            return 0;
    }
}

int EXPORT freeimg_get_pixel_color(const freeimg_bitmap *dib, unsigned int x, unsigned int y, freeimg_rgbquad *value)
{
    const fi_u8 *bits;
    if (dib == NULL || value == NULL || !dib->has_pixels || dib->pixels == NULL) {
        return 0;
    }
    if (dib->type != FREEIMG_TYPE_BITMAP || x >= (unsigned int)dib->bih.width || y >= (unsigned int)dib->bih.height) {
        return 0;
    }
    bits = dib->pixels + (size_t)y * dib->pitch_bytes;
    switch (dib->bih.bit_count) {
        case 16U: {
            fi_u16 p = ((const fi_u16 *)bits)[x];
            if (dib->green_mask == FREEIMG_16_565_GREEN_MASK) {
                value->red      = (fi_u8)((((p & FREEIMG_16_565_RED_MASK)   >> FREEIMG_16_565_RED_SHIFT)   * 255U + 15U) / 31U);
                value->green    = (fi_u8)((((p & FREEIMG_16_565_GREEN_MASK) >> FREEIMG_16_565_GREEN_SHIFT) * 255U + 31U) / 63U);
                value->blue     = (fi_u8)((((p & FREEIMG_16_565_BLUE_MASK)  >> FREEIMG_16_565_BLUE_SHIFT)  * 255U + 15U) / 31U);
            } else {
                value->red      = (fi_u8)((((p & FREEIMG_16_555_RED_MASK)   >> FREEIMG_16_555_RED_SHIFT)   * 255U + 15U) / 31U);
                value->green    = (fi_u8)((((p & FREEIMG_16_555_GREEN_MASK) >> FREEIMG_16_555_GREEN_SHIFT) * 255U + 15U) / 31U);
                value->blue     = (fi_u8)((((p & FREEIMG_16_555_BLUE_MASK)  >> FREEIMG_16_555_BLUE_SHIFT)  * 255U + 15U) / 31U);
            }
            value->reserved = 255U;
            return 1;
        }
        case 24U:
            bits += x * 3U;
            value->red      = bits[FREEIMG_RGBA_RED];
            value->green    = bits[FREEIMG_RGBA_GREEN];
            value->blue     = bits[FREEIMG_RGBA_BLUE];
            value->reserved = 255U;
            return 1;
        case 32U:
            bits += x * 4U;
            value->red      = bits[FREEIMG_RGBA_RED];
            value->green    = bits[FREEIMG_RGBA_GREEN];
            value->blue     = bits[FREEIMG_RGBA_BLUE];
            value->reserved = bits[FREEIMG_RGBA_ALPHA];
            return 1;
        default:
            return 0;
    }
}

int EXPORT freeimg_set_pixel_color(freeimg_bitmap *dib, unsigned int x, unsigned int y, const freeimg_rgbquad *value)
{
    fi_u8 *bits;
    if (dib == NULL || value == NULL || !dib->has_pixels || dib->pixels == NULL) {
        return 0;
    }
    if (dib->type != FREEIMG_TYPE_BITMAP || x >= (unsigned int)dib->bih.width || y >= (unsigned int)dib->bih.height) {
        return 0;
    }
    bits = dib->pixels + (size_t)y * dib->pitch_bytes;
    switch (dib->bih.bit_count) {
        case 16U: {
            fi_u16 *p = ((fi_u16 *)bits) + x;
            if (dib->green_mask == FREEIMG_16_565_GREEN_MASK) {
                *p = (fi_u16)((((fi_u16)(value->red   >> 3)) << FREEIMG_16_565_RED_SHIFT)   |
                              (((fi_u16)(value->green >> 2)) << FREEIMG_16_565_GREEN_SHIFT) |
                              (((fi_u16)(value->blue  >> 3)) << FREEIMG_16_565_BLUE_SHIFT));
            } else {
                *p = (fi_u16)((((fi_u16)(value->red   >> 3)) << FREEIMG_16_555_RED_SHIFT)   |
                              (((fi_u16)(value->green >> 3)) << FREEIMG_16_555_GREEN_SHIFT) |
                              (((fi_u16)(value->blue  >> 3)) << FREEIMG_16_555_BLUE_SHIFT));
            }
            return 1;
        }
        case 24U:
            bits += x * 3U;
            bits[FREEIMG_RGBA_RED]   = value->red;
            bits[FREEIMG_RGBA_GREEN] = value->green;
            bits[FREEIMG_RGBA_BLUE]  = value->blue;
            return 1;
        case 32U:
            bits += x * 4U;
            bits[FREEIMG_RGBA_RED]   = value->red;
            bits[FREEIMG_RGBA_GREEN] = value->green;
            bits[FREEIMG_RGBA_BLUE]  = value->blue;
            bits[FREEIMG_RGBA_ALPHA] = value->reserved;
            return 1;
        default:
            return 0;
    }
}

/* =========================================================================
 * Sorted CSS / SVG / X11 Named Color Lookup (O(log n) Binary Search)
 * ========================================================================= */
typedef struct fi_named_color {
    const char *name;
    fi_u8 r;
    fi_u8 g;
    fi_u8 b;
} fi_named_color;

/* Strictly sorted alphabetically (lowercase) for O(log n) binary search */
static const fi_named_color g_fi_svg_colors[] = {
    { "aliceblue", 240, 248, 255 }, { "antiquewhite", 250, 235, 215 },
    { "aqua", 0, 255, 255 }, { "aquamarine", 127, 255, 212 },
    { "azure", 240, 255, 255 }, { "beige", 245, 245, 220 },
    { "bisque", 255, 228, 196 }, { "black", 0, 0, 0 },
    { "blanchedalmond", 255, 235, 205 }, { "blue", 0, 0, 255 },
    { "blueviolet", 138, 43, 226 }, { "brown", 165, 42, 42 },
    { "burlywood", 222, 184, 135 }, { "cadetblue", 95, 158, 160 },
    { "chartreuse", 127, 255, 0 }, { "chocolate", 210, 105, 30 },
    { "coral", 255, 127, 80 }, { "cornflowerblue", 100, 149, 237 },
    { "cornsilk", 255, 248, 220 }, { "crimson", 220, 20, 60 },
    { "cyan", 0, 255, 255 }, { "darkblue", 0, 0, 139 },
    { "darkcyan", 0, 139, 139 }, { "darkgoldenrod", 184, 134, 11 },
    { "darkgray", 169, 169, 169 }, { "darkgreen", 0, 100, 0 },
    { "darkgrey", 169, 169, 169 }, { "darkkhaki", 189, 183, 107 },
    { "darkmagenta", 139, 0, 139 }, { "darkolivegreen", 85, 107, 47 },
    { "darkorange", 255, 140, 0 }, { "darkorchid", 153, 50, 204 },
    { "darkred", 139, 0, 0 }, { "darksalmon", 233, 150, 122 },
    { "darkseagreen", 143, 188, 143 }, { "darkslateblue", 72, 61, 139 },
    { "darkslategray", 47, 79, 79 }, { "darkslategrey", 47, 79, 79 },
    { "darkturquoise", 0, 206, 209 }, { "darkviolet", 148, 0, 211 },
    { "deeppink", 255, 20, 147 }, { "deepskyblue", 0, 191, 255 },
    { "dimgray", 105, 105, 105 }, { "dimgrey", 105, 105, 105 },
    { "dodgerblue", 30, 144, 255 }, { "firebrick", 178, 34, 34 },
    { "floralwhite", 255, 250, 240 }, { "forestgreen", 34, 139, 34 },
    { "fuchsia", 255, 0, 255 }, { "gainsboro", 220, 220, 220 },
    { "ghostwhite", 248, 248, 255 }, { "gold", 255, 215, 0 },
    { "goldenrod", 218, 165, 32 }, { "gray", 128, 128, 128 },
    { "green", 0, 128, 0 }, { "greenyellow", 173, 255, 47 },
    { "grey", 128, 128, 128 }, { "honeydew", 240, 255, 240 },
    { "hotpink", 255, 105, 180 }, { "indianred", 205, 92, 92 },
    { "indigo", 75, 0, 130 }, { "ivory", 255, 255, 240 },
    { "khaki", 240, 230, 140 }, { "lavender", 230, 230, 250 },
    { "lavenderblush", 255, 240, 245 }, { "lawngreen", 124, 252, 0 },
    { "lemonchiffon", 255, 250, 205 }, { "lightblue", 173, 216, 230 },
    { "lightcoral", 240, 128, 128 }, { "lightcyan", 224, 255, 255 },
    { "lightgoldenrodyellow", 250, 250, 210 }, { "lightgray", 211, 211, 211 },
    { "lightgreen", 144, 238, 144 }, { "lightgrey", 211, 211, 211 },
    { "lightpink", 255, 182, 193 }, { "lightsalmon", 255, 160, 122 },
    { "lightseagreen", 32, 178, 170 }, { "lightskyblue", 135, 206, 250 },
    { "lightslategray", 119, 136, 153 }, { "lightslategrey", 119, 136, 153 },
    { "lightsteelblue", 176, 196, 222 }, { "lightyellow", 255, 255, 224 },
    { "lime", 0, 255, 0 }, { "limegreen", 50, 205, 50 },
    { "linen", 250, 240, 230 }, { "magenta", 255, 0, 255 },
    { "maroon", 128, 0, 0 }, { "mediumaquamarine", 102, 205, 170 },
    { "mediumblue", 0, 0, 205 }, { "mediumorchid", 186, 85, 211 },
    { "mediumpurple", 147, 112, 219 }, { "mediumseagreen", 60, 179, 113 },
    { "mediumslateblue", 123, 104, 238 }, { "mediumspringgreen", 0, 250, 154 },
    { "mediumturquoise", 72, 209, 204 }, { "mediumvioletred", 199, 21, 133 },
    { "midnightblue", 25, 25, 112 }, { "mintcream", 245, 255, 250 },
    { "mistyrose", 255, 228, 225 }, { "moccasin", 255, 228, 181 },
    { "navajowhite", 255, 222, 173 }, { "navy", 0, 0, 128 },
    { "oldlace", 253, 245, 230 }, { "olive", 128, 128, 0 },
    { "olivedrab", 107, 142, 35 }, { "orange", 255, 165, 0 },
    { "orangered", 255, 69, 0 }, { "orchid", 218, 112, 214 },
    { "palegoldenrod", 238, 232, 170 }, { "palegreen", 152, 251, 152 },
    { "paleturquoise", 175, 238, 238 }, { "palevioletred", 219, 112, 147 },
    { "papayawhip", 255, 239, 213 }, { "peachpuff", 255, 218, 185 },
    { "peru", 205, 133, 63 }, { "pink", 255, 192, 203 },
    { "plum", 221, 160, 221 }, { "powderblue", 176, 224, 230 },
    { "purple", 128, 0, 128 }, { "rebeccapurple", 102, 51, 153 },
    { "red", 255, 0, 0 }, { "rosybrown", 188, 143, 143 },
    { "royalblue", 65, 105, 225 }, { "saddlebrown", 139, 69, 19 },
    { "salmon", 250, 128, 114 }, { "sandybrown", 244, 164, 96 },
    { "seagreen", 46, 139, 87 }, { "seashell", 255, 245, 238 },
    { "sienna", 160, 82, 45 }, { "silver", 192, 192, 192 },
    { "skyblue", 135, 206, 235 }, { "slateblue", 106, 90, 205 },
    { "slategray", 112, 128, 144 }, { "slategrey", 112, 128, 144 },
    { "snow", 255, 250, 250 }, { "springgreen", 0, 255, 127 },
    { "steelblue", 70, 130, 180 }, { "tan", 210, 180, 140 },
    { "teal", 0, 128, 128 }, { "thistle", 216, 191, 216 },
    { "tomato", 255, 99, 71 }, { "turquoise", 64, 224, 208 },
    { "violet", 238, 130, 238 }, { "wheat", 245, 222, 179 },
    { "white", 255, 255, 255 }, { "whitesmoke", 245, 245, 245 },
    { "yellow", 255, 255, 0 }, { "yellowgreen", 154, 205, 50 }
};

static int fi_lookup_color_common(const char *name, int is_x11, fi_u8 *r, fi_u8 *g, fi_u8 *b)
{
    char norm[64];
    size_t len = 0;
    const char *p;
    size_t lo;
    size_t hi;

    if (name == NULL || r == NULL || g == NULL || b == NULL) {
        return 0;
    }

    /* Strip spaces and lowercase for matching X11 names like "dark slate gray" */
    for (p = name; *p != '\0' && len < sizeof(norm) - 1; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == ' ' || c == '\t') {
            continue;
        }
        if (c >= (unsigned char)'A' && c <= (unsigned char)'Z') {
            c = (unsigned char)(c + ('a' - 'A'));
        }
        norm[len++] = (char)c;
    }
    norm[len] = '\0';

    /* X11 gray0..gray100 / grey0..grey100 numeric aliases */
    if (is_x11 && len >= 5 &&
        (strncmp(norm, "gray", 4) == 0 || strncmp(norm, "grey", 4) == 0)) {
        const char *d = norm + 4;
        int val = 0;
        int ok = 1;
        while (*d != '\0') {
            if (*d < '0' || *d > '9') {
                ok = 0;
                break;
            }
            val = val * 10 + (*d - '0');
            d++;
        }
        if (ok && val >= 0 && val <= 100) {
            fi_u8 gv = (fi_u8)((val * 255 + 50) / 100);
            *r = gv;
            *g = gv;
            *b = gv;
            return 1;
        }
    }

    /* X11 differs from SVG on gray/green/maroon/purple */
    if (is_x11) {
        if (strcmp(norm, "gray") == 0 || strcmp(norm, "grey") == 0) {
            *r = 190; *g = 190; *b = 190; return 1;
        }
        if (strcmp(norm, "green") == 0) {
            *r = 0; *g = 255; *b = 0; return 1;
        }
        if (strcmp(norm, "maroon") == 0) {
            *r = 176; *g = 48; *b = 96; return 1;
        }
        if (strcmp(norm, "purple") == 0) {
            *r = 160; *g = 32; *b = 240; return 1;
        }
    }

    /* Binary search O(log n) in sorted table */
    lo = 0;
    hi = sizeof(g_fi_svg_colors) / sizeof(g_fi_svg_colors[0]);
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int cmp = strcmp(norm, g_fi_svg_colors[mid].name);
        if (cmp == 0) {
            *r = g_fi_svg_colors[mid].r;
            *g = g_fi_svg_colors[mid].g;
            *b = g_fi_svg_colors[mid].b;
            return 1;
        }
        if (cmp < 0) {
            hi = mid;
        } else {
            lo = mid + 1;
        }
    }
    return 0;
}

int EXPORT freeimg_lookup_x11_color(const char *color_name, fi_u8 *r, fi_u8 *g, fi_u8 *b)
{
    return fi_lookup_color_common(color_name, 1, r, g, b);
}

int EXPORT freeimg_lookup_svg_color(const char *color_name, fi_u8 *r, fi_u8 *g, fi_u8 *b)
{
    return fi_lookup_color_common(color_name, 0, r, g, b);
}
