/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_convert.h
 * @brief Fast parallelized scanline and bitmap bit-depth / pixel-type
 *        conversions and raw-buffer import/export routines.
 */

#ifndef FREEIMG_CONVERT_H
#define FREEIMG_CONVERT_H

#include "freeimg_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Scanline Conversion Primitives
 * ========================================================================= */
void EXPORT freeimg_convert_line_1_to_4(fi_u8 *target, const fi_u8 *source, int width);
void EXPORT freeimg_convert_line_8_to_4(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette);
void EXPORT freeimg_convert_line_16_to_4_555(fi_u8 *target, const fi_u8 *source, int width);
void EXPORT freeimg_convert_line_16_to_4_565(fi_u8 *target, const fi_u8 *source, int width);
void EXPORT freeimg_convert_line_24_to_4(fi_u8 *target, const fi_u8 *source, int width);
void EXPORT freeimg_convert_line_32_to_4(fi_u8 *target, const fi_u8 *source, int width);

void EXPORT freeimg_convert_line_1_to_8(fi_u8 *target, const fi_u8 *source, int width);
void EXPORT freeimg_convert_line_4_to_8(fi_u8 *target, const fi_u8 *source, int width);
void EXPORT freeimg_convert_line_16_to_8_555(fi_u8 *target, const fi_u8 *source, int width);
void EXPORT freeimg_convert_line_16_to_8_565(fi_u8 *target, const fi_u8 *source, int width);
void EXPORT freeimg_convert_line_24_to_8(fi_u8 *target, const fi_u8 *source, int width);
void EXPORT freeimg_convert_line_32_to_8(fi_u8 *target, const fi_u8 *source, int width);

void EXPORT freeimg_convert_line_1_to_16_555(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette);
void EXPORT freeimg_convert_line_4_to_16_555(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette);
void EXPORT freeimg_convert_line_8_to_16_555(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette);
void EXPORT freeimg_convert_line_16_565_to_16_555(fi_u8 *target, const fi_u8 *source, int width);
void EXPORT freeimg_convert_line_24_to_16_555(fi_u8 *target, const fi_u8 *source, int width);
void EXPORT freeimg_convert_line_32_to_16_555(fi_u8 *target, const fi_u8 *source, int width);

void EXPORT freeimg_convert_line_1_to_16_565(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette);
void EXPORT freeimg_convert_line_4_to_16_565(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette);
void EXPORT freeimg_convert_line_8_to_16_565(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette);
void EXPORT freeimg_convert_line_16_555_to_16_565(fi_u8 *target, const fi_u8 *source, int width);
void EXPORT freeimg_convert_line_24_to_16_565(fi_u8 *target, const fi_u8 *source, int width);
void EXPORT freeimg_convert_line_32_to_16_565(fi_u8 *target, const fi_u8 *source, int width);

void EXPORT freeimg_convert_line_1_to_24(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette);
void EXPORT freeimg_convert_line_4_to_24(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette);
void EXPORT freeimg_convert_line_8_to_24(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette);
void EXPORT freeimg_convert_line_16_to_24_555(fi_u8 *target, const fi_u8 *source, int width);
void EXPORT freeimg_convert_line_16_to_24_565(fi_u8 *target, const fi_u8 *source, int width);
void EXPORT freeimg_convert_line_32_to_24(fi_u8 *target, const fi_u8 *source, int width);

void EXPORT freeimg_convert_line_1_to_32(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette);
void EXPORT freeimg_convert_line_1_to_32_map_transparency(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette, const fi_u8 *table, int transparent_pixels);
void EXPORT freeimg_convert_line_4_to_32(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette);
void EXPORT freeimg_convert_line_4_to_32_map_transparency(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette, const fi_u8 *table, int transparent_pixels);
void EXPORT freeimg_convert_line_8_to_32(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette);
void EXPORT freeimg_convert_line_8_to_32_map_transparency(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette, const fi_u8 *table, int transparent_pixels);
void EXPORT freeimg_convert_line_16_to_32_555(fi_u8 *target, const fi_u8 *source, int width);
void EXPORT freeimg_convert_line_16_to_32_565(fi_u8 *target, const fi_u8 *source, int width);
void EXPORT freeimg_convert_line_24_to_32(fi_u8 *target, const fi_u8 *source, int width);

/* =========================================================================
 * High-Level Bitmap Bit-Depth & Type Conversions (Parallelized)
 * ========================================================================= */
freeimg_bitmap EXPORT *freeimg_convert_to_4bits(freeimg_bitmap *dib);
freeimg_bitmap EXPORT *freeimg_convert_to_8bits(freeimg_bitmap *dib);
freeimg_bitmap EXPORT *freeimg_convert_to_greyscale(freeimg_bitmap *dib);
freeimg_bitmap EXPORT *freeimg_convert_to_16bits_555(freeimg_bitmap *dib);
freeimg_bitmap EXPORT *freeimg_convert_to_16bits_565(freeimg_bitmap *dib);
freeimg_bitmap EXPORT *freeimg_convert_to_24bits(freeimg_bitmap *dib);
freeimg_bitmap EXPORT *freeimg_convert_to_32bits(freeimg_bitmap *dib);

freeimg_bitmap EXPORT *freeimg_convert_from_raw_bits(fi_u8 *bits, int width, int height, int pitch,
                                                     unsigned int bpp,
                                                     unsigned int red_mask,
                                                     unsigned int green_mask,
                                                     unsigned int blue_mask,
                                                     int topdown);

freeimg_bitmap EXPORT *freeimg_convert_from_raw_bits_ex(int copy_source, fi_u8 *bits,
                                                        freeimg_type type, int width, int height,
                                                        int pitch, unsigned int bpp,
                                                        unsigned int red_mask,
                                                        unsigned int green_mask,
                                                        unsigned int blue_mask,
                                                        int topdown);

void EXPORT freeimg_convert_to_raw_bits(fi_u8 *bits, freeimg_bitmap *dib, int pitch,
                                        unsigned int bpp,
                                        unsigned int red_mask,
                                        unsigned int green_mask,
                                        unsigned int blue_mask,
                                        int topdown);

freeimg_bitmap EXPORT *freeimg_convert_to_float(freeimg_bitmap *dib);
freeimg_bitmap EXPORT *freeimg_convert_to_rgbf(freeimg_bitmap *dib);
freeimg_bitmap EXPORT *freeimg_convert_to_rgbaf(freeimg_bitmap *dib);
freeimg_bitmap EXPORT *freeimg_convert_to_uint16(freeimg_bitmap *dib);
freeimg_bitmap EXPORT *freeimg_convert_to_rgb16(freeimg_bitmap *dib);
freeimg_bitmap EXPORT *freeimg_convert_to_rgba16(freeimg_bitmap *dib);
freeimg_bitmap EXPORT *freeimg_convert_to_standard_type(freeimg_bitmap *src, int scale_linear);
freeimg_bitmap EXPORT *freeimg_convert_to_type(freeimg_bitmap *src, freeimg_type dst_type, int scale_linear);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_CONVERT_H */
