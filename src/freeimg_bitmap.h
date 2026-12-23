/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_bitmap.h
 * @brief Core bitmap allocation (slab-pooled headers + 32-byte aligned pixel
 *        buffers), pixel/scanline accessors, palettes, transparency, ICC
 *        profiles, thumbnails, and named color lookup.
 */

#ifndef FREEIMG_BITMAP_H
#define FREEIMG_BITMAP_H

#include "freeimg_types.h"
#include "core/fi_htab.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Allocation, Cloning, Views & Teardown
 * ========================================================================= */
freeimg_bitmap EXPORT *freeimg_allocate(int width, int height, int bpp,
                                        unsigned int red_mask,
                                        unsigned int green_mask,
                                        unsigned int blue_mask);

freeimg_bitmap EXPORT *freeimg_allocate_t(freeimg_type type, int width, int height,
                                          int bpp,
                                          unsigned int red_mask,
                                          unsigned int green_mask,
                                          unsigned int blue_mask);

freeimg_bitmap EXPORT *freeimg_allocate_header(int header_only, int width, int height, int bpp,
                                               unsigned int red_mask,
                                               unsigned int green_mask,
                                               unsigned int blue_mask);

freeimg_bitmap EXPORT *freeimg_allocate_header_t(int header_only, freeimg_type type,
                                                 int width, int height, int bpp,
                                                 unsigned int red_mask,
                                                 unsigned int green_mask,
                                                 unsigned int blue_mask);

freeimg_bitmap EXPORT *freeimg_allocate_header_for_bits(fi_u8 *ext_bits, unsigned int ext_pitch,
                                                        freeimg_type type, int width, int height,
                                                        int bpp,
                                                        unsigned int red_mask,
                                                        unsigned int green_mask,
                                                        unsigned int blue_mask);

freeimg_bitmap EXPORT *freeimg_clone(const freeimg_bitmap *dib);
void           EXPORT  freeimg_unload(freeimg_bitmap *dib);
int            EXPORT  freeimg_has_pixels(const freeimg_bitmap *dib);

/* =========================================================================
 * Geometry, Type, Palette & DIB Info Accessors
 * ========================================================================= */
freeimg_type              EXPORT  freeimg_get_image_type(const freeimg_bitmap *dib);
int                       EXPORT  freeimg_is_little_endian(void);
fi_u8                     EXPORT *freeimg_get_bits(freeimg_bitmap *dib);
fi_u8                     EXPORT *freeimg_get_scanline(freeimg_bitmap *dib, int scanline);
unsigned int              EXPORT  freeimg_get_colors_used(const freeimg_bitmap *dib);
unsigned int              EXPORT  freeimg_get_bpp(const freeimg_bitmap *dib);
unsigned int              EXPORT  freeimg_get_width(const freeimg_bitmap *dib);
unsigned int              EXPORT  freeimg_get_height(const freeimg_bitmap *dib);
unsigned int              EXPORT  freeimg_get_line(const freeimg_bitmap *dib);
unsigned int              EXPORT  freeimg_get_pitch(const freeimg_bitmap *dib);
unsigned int              EXPORT  freeimg_get_dib_size(const freeimg_bitmap *dib);
size_t                    EXPORT  freeimg_get_memory_size(const freeimg_bitmap *dib);
freeimg_rgbquad           EXPORT *freeimg_get_palette(freeimg_bitmap *dib);
unsigned int              EXPORT  freeimg_get_dots_per_meter_x(const freeimg_bitmap *dib);
unsigned int              EXPORT  freeimg_get_dots_per_meter_y(const freeimg_bitmap *dib);
void                      EXPORT  freeimg_set_dots_per_meter_x(freeimg_bitmap *dib, unsigned int res);
void                      EXPORT  freeimg_set_dots_per_meter_y(freeimg_bitmap *dib, unsigned int res);
freeimg_bitmapinfoheader  EXPORT *freeimg_get_info_header(freeimg_bitmap *dib);
freeimg_bitmapinfo        EXPORT *freeimg_get_info(freeimg_bitmap *dib);
freeimg_color_type        EXPORT  freeimg_get_color_type(const freeimg_bitmap *dib);
unsigned int              EXPORT  freeimg_get_red_mask(const freeimg_bitmap *dib);
unsigned int              EXPORT  freeimg_get_green_mask(const freeimg_bitmap *dib);
unsigned int              EXPORT  freeimg_get_blue_mask(const freeimg_bitmap *dib);

/* =========================================================================
 * Transparency, Background Color, Thumbnail & ICC Profile
 * ========================================================================= */
unsigned int        EXPORT  freeimg_get_transparency_count(const freeimg_bitmap *dib);
fi_u8               EXPORT *freeimg_get_transparency_table(freeimg_bitmap *dib);
void                EXPORT  freeimg_set_transparent(freeimg_bitmap *dib, int enabled);
void                EXPORT  freeimg_set_transparency_table(freeimg_bitmap *dib, const fi_u8 *table, int count);
int                 EXPORT  freeimg_is_transparent(const freeimg_bitmap *dib);
void                EXPORT  freeimg_set_transparent_index(freeimg_bitmap *dib, int index);
int                 EXPORT  freeimg_get_transparent_index(const freeimg_bitmap *dib);

int                 EXPORT  freeimg_has_background_color(const freeimg_bitmap *dib);
int                 EXPORT  freeimg_get_background_color(const freeimg_bitmap *dib, freeimg_rgbquad *bkcolor);
int                 EXPORT  freeimg_set_background_color(freeimg_bitmap *dib, const freeimg_rgbquad *bkcolor);

freeimg_bitmap      EXPORT *freeimg_get_thumbnail(const freeimg_bitmap *dib);
int                 EXPORT  freeimg_set_thumbnail(freeimg_bitmap *dib, const freeimg_bitmap *thumbnail);

freeimg_icc_profile EXPORT *freeimg_get_icc_profile(freeimg_bitmap *dib);
freeimg_icc_profile EXPORT *freeimg_create_icc_profile(freeimg_bitmap *dib, const void *data, long size);
void                EXPORT  freeimg_destroy_icc_profile(freeimg_bitmap *dib);

/* =========================================================================
 * Pixel Accessors & Named Color Lookup (O(log n) Binary Search)
 * ========================================================================= */
int EXPORT freeimg_get_pixel_index(const freeimg_bitmap *dib, unsigned int x, unsigned int y, fi_u8 *value);
int EXPORT freeimg_get_pixel_color(const freeimg_bitmap *dib, unsigned int x, unsigned int y, freeimg_rgbquad *value);
int EXPORT freeimg_set_pixel_index(freeimg_bitmap *dib, unsigned int x, unsigned int y, const fi_u8 *value);
int EXPORT freeimg_set_pixel_color(freeimg_bitmap *dib, unsigned int x, unsigned int y, const freeimg_rgbquad *value);

int EXPORT freeimg_lookup_x11_color(const char *color_name, fi_u8 *r, fi_u8 *g, fi_u8 *b);
int EXPORT freeimg_lookup_svg_color(const char *color_name, fi_u8 *r, fi_u8 *g, fi_u8 *b);

/* =========================================================================
 * Internal Helpers (Shared Across Library Modules)
 * ========================================================================= */
unsigned int fi_calc_line(unsigned int width, unsigned int bpp);
unsigned int fi_calc_pitch(unsigned int line);
unsigned int fi_calc_used_palette_entries(unsigned int bpp);
unsigned int fi_default_bpp_for_type(freeimg_type type, unsigned int req_bpp);
fi_htab     *fi_bitmap_get_md_table(freeimg_bitmap *dib, freeimg_md_model model, int create);
void         fi_bitmap_clear_all_metadata(freeimg_bitmap *dib);
void         fi_bitmap_copy_header_meta(freeimg_bitmap *dst, const freeimg_bitmap *src);
void         freeimg_bitmap_pool_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_BITMAP_H */
