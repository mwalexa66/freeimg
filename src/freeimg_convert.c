/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_convert.c
 * @brief Parallelized scanline and bitmap bit-depth / pixel-type conversion
 *        engine.
 */

#include "freeimg_convert.h"
#include "freeimg_bitmap.h"
#include "freeimg_thread.h"
#include <math.h>
#include <string.h>

/* Integer luminance Rec.601: 0.299*R + 0.587*G + 0.114*B */
#define FI_LUMA_U8(r, g, b) ((fi_u8)(((77U * (unsigned)(r) + 150U * (unsigned)(g) + 29U * (unsigned)(b) + 128U) >> 8)))

static fi_u8 fi_clamp_u8(double v)
{
    if (v <= 0.0) return 0U;
    if (v >= 255.0) return 255U;
    return (fi_u8)(v + 0.5);
}

static fi_u16 fi_clamp_u16(double v)
{
    if (v <= 0.0) return 0U;
    if (v >= 65535.0) return 65535U;
    return (fi_u16)(v + 0.5);
}

static void fi_fill_grey_palette(freeimg_bitmap *dib)
{
    freeimg_rgbquad *pal = freeimg_get_palette(dib);
    unsigned int n = freeimg_get_colors_used(dib);
    unsigned int i;
    if (pal == NULL || n == 0U) {
        return;
    }
    for (i = 0; i < n; i++) {
        fi_u8 v = (n > 1U) ? (fi_u8)((i * 255U) / (n - 1U)) : 0U;
        pal[i].red      = v;
        pal[i].green    = v;
        pal[i].blue     = v;
        pal[i].reserved = 0U;
    }
}

/* =========================================================================
 * Scanline Conversions: To 4-bit
 * ========================================================================= */
void EXPORT freeimg_convert_line_1_to_4(fi_u8 *target, const fi_u8 *source, int width)
{
    int x;
    memset(target, 0, (size_t)((width + 1) / 2));
    for (x = 0; x < width; x++) {
        fi_u8 bit = (fi_u8)((source[x >> 3] & (0x80U >> (x & 7))) ? 15U : 0U);
        if ((x & 1) == 0) {
            target[x >> 1] = (fi_u8)(bit << 4);
        } else {
            target[x >> 1] |= bit;
        }
    }
}

void EXPORT freeimg_convert_line_8_to_4(fi_u8 *target, const fi_u8 *source, int width,
                                        const freeimg_rgbquad *palette)
{
    int x;
    memset(target, 0, (size_t)((width + 1) / 2));
    for (x = 0; x < width; x++) {
        fi_u8 idx = source[x];
        fi_u8 v;
        if (palette != NULL) {
            v = (fi_u8)(FI_LUMA_U8(palette[idx].red, palette[idx].green, palette[idx].blue) >> 4);
        } else {
            v = (fi_u8)(idx >> 4);
        }
        if ((x & 1) == 0) {
            target[x >> 1] = (fi_u8)(v << 4);
        } else {
            target[x >> 1] |= v;
        }
    }
}

void EXPORT freeimg_convert_line_16_to_4_555(fi_u8 *target, const fi_u8 *source, int width)
{
    const fi_u16 *src = (const fi_u16 *)source;
    int x;
    memset(target, 0, (size_t)((width + 1) / 2));
    for (x = 0; x < width; x++) {
        fi_u16 p = src[x];
        fi_u8 r = (fi_u8)(((p & FREEIMG_16_555_RED_MASK)   >> FREEIMG_16_555_RED_SHIFT)   * 255U / 31U);
        fi_u8 g = (fi_u8)(((p & FREEIMG_16_555_GREEN_MASK) >> FREEIMG_16_555_GREEN_SHIFT) * 255U / 31U);
        fi_u8 b = (fi_u8)(((p & FREEIMG_16_555_BLUE_MASK)  >> FREEIMG_16_555_BLUE_SHIFT)  * 255U / 31U);
        fi_u8 v = (fi_u8)(FI_LUMA_U8(r, g, b) >> 4);
        if ((x & 1) == 0) target[x >> 1] = (fi_u8)(v << 4);
        else              target[x >> 1] |= v;
    }
}

void EXPORT freeimg_convert_line_16_to_4_565(fi_u8 *target, const fi_u8 *source, int width)
{
    const fi_u16 *src = (const fi_u16 *)source;
    int x;
    memset(target, 0, (size_t)((width + 1) / 2));
    for (x = 0; x < width; x++) {
        fi_u16 p = src[x];
        fi_u8 r = (fi_u8)(((p & FREEIMG_16_565_RED_MASK)   >> FREEIMG_16_565_RED_SHIFT)   * 255U / 31U);
        fi_u8 g = (fi_u8)(((p & FREEIMG_16_565_GREEN_MASK) >> FREEIMG_16_565_GREEN_SHIFT) * 255U / 63U);
        fi_u8 b = (fi_u8)(((p & FREEIMG_16_565_BLUE_MASK)  >> FREEIMG_16_565_BLUE_SHIFT)  * 255U / 31U);
        fi_u8 v = (fi_u8)(FI_LUMA_U8(r, g, b) >> 4);
        if ((x & 1) == 0) target[x >> 1] = (fi_u8)(v << 4);
        else              target[x >> 1] |= v;
    }
}

void EXPORT freeimg_convert_line_24_to_4(fi_u8 *target, const fi_u8 *source, int width)
{
    int x;
    memset(target, 0, (size_t)((width + 1) / 2));
    for (x = 0; x < width; x++) {
        fi_u8 v = (fi_u8)(FI_LUMA_U8(source[FREEIMG_RGBA_RED],
                                     source[FREEIMG_RGBA_GREEN],
                                     source[FREEIMG_RGBA_BLUE]) >> 4);
        source += 3;
        if ((x & 1) == 0) target[x >> 1] = (fi_u8)(v << 4);
        else              target[x >> 1] |= v;
    }
}

void EXPORT freeimg_convert_line_32_to_4(fi_u8 *target, const fi_u8 *source, int width)
{
    int x;
    memset(target, 0, (size_t)((width + 1) / 2));
    for (x = 0; x < width; x++) {
        fi_u8 v = (fi_u8)(FI_LUMA_U8(source[FREEIMG_RGBA_RED],
                                     source[FREEIMG_RGBA_GREEN],
                                     source[FREEIMG_RGBA_BLUE]) >> 4);
        source += 4;
        if ((x & 1) == 0) target[x >> 1] = (fi_u8)(v << 4);
        else              target[x >> 1] |= v;
    }
}

/* =========================================================================
 * Scanline Conversions: To 8-bit
 * ========================================================================= */
void EXPORT freeimg_convert_line_1_to_8(fi_u8 *target, const fi_u8 *source, int width)
{
    int x;
    for (x = 0; x < width; x++) {
        target[x] = (fi_u8)((source[x >> 3] & (0x80U >> (x & 7))) ? 1U : 0U);
    }
}

void EXPORT freeimg_convert_line_4_to_8(fi_u8 *target, const fi_u8 *source, int width)
{
    int x;
    for (x = 0; x < width; x++) {
        target[x] = (fi_u8)((x & 1) ? (source[x >> 1] & 0x0FU) : (source[x >> 1] >> 4));
    }
}

void EXPORT freeimg_convert_line_16_to_8_555(fi_u8 *target, const fi_u8 *source, int width)
{
    const fi_u16 *src = (const fi_u16 *)source;
    int x;
    for (x = 0; x < width; x++) {
        fi_u16 p = src[x];
        fi_u8 r = (fi_u8)(((p & FREEIMG_16_555_RED_MASK)   >> FREEIMG_16_555_RED_SHIFT)   * 255U / 31U);
        fi_u8 g = (fi_u8)(((p & FREEIMG_16_555_GREEN_MASK) >> FREEIMG_16_555_GREEN_SHIFT) * 255U / 31U);
        fi_u8 b = (fi_u8)(((p & FREEIMG_16_555_BLUE_MASK)  >> FREEIMG_16_555_BLUE_SHIFT)  * 255U / 31U);
        target[x] = FI_LUMA_U8(r, g, b);
    }
}

void EXPORT freeimg_convert_line_16_to_8_565(fi_u8 *target, const fi_u8 *source, int width)
{
    const fi_u16 *src = (const fi_u16 *)source;
    int x;
    for (x = 0; x < width; x++) {
        fi_u16 p = src[x];
        fi_u8 r = (fi_u8)(((p & FREEIMG_16_565_RED_MASK)   >> FREEIMG_16_565_RED_SHIFT)   * 255U / 31U);
        fi_u8 g = (fi_u8)(((p & FREEIMG_16_565_GREEN_MASK) >> FREEIMG_16_565_GREEN_SHIFT) * 255U / 63U);
        fi_u8 b = (fi_u8)(((p & FREEIMG_16_565_BLUE_MASK)  >> FREEIMG_16_565_BLUE_SHIFT)  * 255U / 31U);
        target[x] = FI_LUMA_U8(r, g, b);
    }
}

void EXPORT freeimg_convert_line_24_to_8(fi_u8 *target, const fi_u8 *source, int width)
{
    int x;
    for (x = 0; x < width; x++) {
        target[x] = FI_LUMA_U8(source[FREEIMG_RGBA_RED],
                               source[FREEIMG_RGBA_GREEN],
                               source[FREEIMG_RGBA_BLUE]);
        source += 3;
    }
}

void EXPORT freeimg_convert_line_32_to_8(fi_u8 *target, const fi_u8 *source, int width)
{
    int x;
    for (x = 0; x < width; x++) {
        target[x] = FI_LUMA_U8(source[FREEIMG_RGBA_RED],
                               source[FREEIMG_RGBA_GREEN],
                               source[FREEIMG_RGBA_BLUE]);
        source += 4;
    }
}

/* =========================================================================
 * Scanline Conversions: To 16-bit 555 / 565
 * ========================================================================= */
static fi_u16 fi_rgb_to_555(fi_u8 r, fi_u8 g, fi_u8 b)
{
    return (fi_u16)((((fi_u16)(r >> 3)) << FREEIMG_16_555_RED_SHIFT) |
                    (((fi_u16)(g >> 3)) << FREEIMG_16_555_GREEN_SHIFT) |
                    (((fi_u16)(b >> 3)) << FREEIMG_16_555_BLUE_SHIFT));
}

static fi_u16 fi_rgb_to_565(fi_u8 r, fi_u8 g, fi_u8 b)
{
    return (fi_u16)((((fi_u16)(r >> 3)) << FREEIMG_16_565_RED_SHIFT) |
                    (((fi_u16)(g >> 2)) << FREEIMG_16_565_GREEN_SHIFT) |
                    (((fi_u16)(b >> 3)) << FREEIMG_16_565_BLUE_SHIFT));
}

void EXPORT freeimg_convert_line_1_to_16_555(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette)
{
    fi_u16 *dst = (fi_u16 *)target;
    int x;
    for (x = 0; x < width; x++) {
        unsigned idx = (source[x >> 3] & (0x80U >> (x & 7))) ? 1U : 0U;
        dst[x] = fi_rgb_to_555(palette[idx].red, palette[idx].green, palette[idx].blue);
    }
}

void EXPORT freeimg_convert_line_4_to_16_555(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette)
{
    fi_u16 *dst = (fi_u16 *)target;
    int x;
    for (x = 0; x < width; x++) {
        unsigned idx = (x & 1) ? (source[x >> 1] & 0x0FU) : (source[x >> 1] >> 4);
        dst[x] = fi_rgb_to_555(palette[idx].red, palette[idx].green, palette[idx].blue);
    }
}

void EXPORT freeimg_convert_line_8_to_16_555(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette)
{
    fi_u16 *dst = (fi_u16 *)target;
    int x;
    for (x = 0; x < width; x++) {
        unsigned idx = source[x];
        dst[x] = fi_rgb_to_555(palette[idx].red, palette[idx].green, palette[idx].blue);
    }
}

void EXPORT freeimg_convert_line_16_565_to_16_555(fi_u8 *target, const fi_u8 *source, int width)
{
    const fi_u16 *src = (const fi_u16 *)source;
    fi_u16 *dst = (fi_u16 *)target;
    int x;
    for (x = 0; x < width; x++) {
        fi_u16 p = src[x];
        dst[x] = (fi_u16)(((p & 0xFFC0U) >> 1) | (p & 0x001FU));
    }
}

void EXPORT freeimg_convert_line_24_to_16_555(fi_u8 *target, const fi_u8 *source, int width)
{
    fi_u16 *dst = (fi_u16 *)target;
    int x;
    for (x = 0; x < width; x++) {
        dst[x] = fi_rgb_to_555(source[FREEIMG_RGBA_RED], source[FREEIMG_RGBA_GREEN], source[FREEIMG_RGBA_BLUE]);
        source += 3;
    }
}

void EXPORT freeimg_convert_line_32_to_16_555(fi_u8 *target, const fi_u8 *source, int width)
{
    fi_u16 *dst = (fi_u16 *)target;
    int x;
    for (x = 0; x < width; x++) {
        dst[x] = fi_rgb_to_555(source[FREEIMG_RGBA_RED], source[FREEIMG_RGBA_GREEN], source[FREEIMG_RGBA_BLUE]);
        source += 4;
    }
}

void EXPORT freeimg_convert_line_1_to_16_565(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette)
{
    fi_u16 *dst = (fi_u16 *)target;
    int x;
    for (x = 0; x < width; x++) {
        unsigned idx = (source[x >> 3] & (0x80U >> (x & 7))) ? 1U : 0U;
        dst[x] = fi_rgb_to_565(palette[idx].red, palette[idx].green, palette[idx].blue);
    }
}

void EXPORT freeimg_convert_line_4_to_16_565(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette)
{
    fi_u16 *dst = (fi_u16 *)target;
    int x;
    for (x = 0; x < width; x++) {
        unsigned idx = (x & 1) ? (source[x >> 1] & 0x0FU) : (source[x >> 1] >> 4);
        dst[x] = fi_rgb_to_565(palette[idx].red, palette[idx].green, palette[idx].blue);
    }
}

void EXPORT freeimg_convert_line_8_to_16_565(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette)
{
    fi_u16 *dst = (fi_u16 *)target;
    int x;
    for (x = 0; x < width; x++) {
        unsigned idx = source[x];
        dst[x] = fi_rgb_to_565(palette[idx].red, palette[idx].green, palette[idx].blue);
    }
}

void EXPORT freeimg_convert_line_16_555_to_16_565(fi_u8 *target, const fi_u8 *source, int width)
{
    const fi_u16 *src = (const fi_u16 *)source;
    fi_u16 *dst = (fi_u16 *)target;
    int x;
    for (x = 0; x < width; x++) {
        fi_u16 p = src[x];
        dst[x] = (fi_u16)(((p & 0x7FE0U) << 1) | (p & 0x001FU));
    }
}

void EXPORT freeimg_convert_line_24_to_16_565(fi_u8 *target, const fi_u8 *source, int width)
{
    fi_u16 *dst = (fi_u16 *)target;
    int x;
    for (x = 0; x < width; x++) {
        dst[x] = fi_rgb_to_565(source[FREEIMG_RGBA_RED], source[FREEIMG_RGBA_GREEN], source[FREEIMG_RGBA_BLUE]);
        source += 3;
    }
}

void EXPORT freeimg_convert_line_32_to_16_565(fi_u8 *target, const fi_u8 *source, int width)
{
    fi_u16 *dst = (fi_u16 *)target;
    int x;
    for (x = 0; x < width; x++) {
        dst[x] = fi_rgb_to_565(source[FREEIMG_RGBA_RED], source[FREEIMG_RGBA_GREEN], source[FREEIMG_RGBA_BLUE]);
        source += 4;
    }
}

/* =========================================================================
 * Scanline Conversions: To 24-bit
 * ========================================================================= */
void EXPORT freeimg_convert_line_1_to_24(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette)
{
    int x;
    for (x = 0; x < width; x++) {
        unsigned idx = (source[x >> 3] & (0x80U >> (x & 7))) ? 1U : 0U;
        target[FREEIMG_RGBA_RED]   = palette[idx].red;
        target[FREEIMG_RGBA_GREEN] = palette[idx].green;
        target[FREEIMG_RGBA_BLUE]  = palette[idx].blue;
        target += 3;
    }
}

void EXPORT freeimg_convert_line_4_to_24(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette)
{
    int x;
    for (x = 0; x < width; x++) {
        unsigned idx = (x & 1) ? (source[x >> 1] & 0x0FU) : (source[x >> 1] >> 4);
        target[FREEIMG_RGBA_RED]   = palette[idx].red;
        target[FREEIMG_RGBA_GREEN] = palette[idx].green;
        target[FREEIMG_RGBA_BLUE]  = palette[idx].blue;
        target += 3;
    }
}

void EXPORT freeimg_convert_line_8_to_24(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette)
{
    int x;
    for (x = 0; x < width; x++) {
        unsigned idx = source[x];
        target[FREEIMG_RGBA_RED]   = palette[idx].red;
        target[FREEIMG_RGBA_GREEN] = palette[idx].green;
        target[FREEIMG_RGBA_BLUE]  = palette[idx].blue;
        target += 3;
    }
}

void EXPORT freeimg_convert_line_16_to_24_555(fi_u8 *target, const fi_u8 *source, int width)
{
    const fi_u16 *src = (const fi_u16 *)source;
    int x;
    for (x = 0; x < width; x++) {
        fi_u16 p = src[x];
        target[FREEIMG_RGBA_RED]   = (fi_u8)((((p & FREEIMG_16_555_RED_MASK)   >> FREEIMG_16_555_RED_SHIFT)   * 255U + 15U) / 31U);
        target[FREEIMG_RGBA_GREEN] = (fi_u8)((((p & FREEIMG_16_555_GREEN_MASK) >> FREEIMG_16_555_GREEN_SHIFT) * 255U + 15U) / 31U);
        target[FREEIMG_RGBA_BLUE]  = (fi_u8)((((p & FREEIMG_16_555_BLUE_MASK)  >> FREEIMG_16_555_BLUE_SHIFT)  * 255U + 15U) / 31U);
        target += 3;
    }
}

void EXPORT freeimg_convert_line_16_to_24_565(fi_u8 *target, const fi_u8 *source, int width)
{
    const fi_u16 *src = (const fi_u16 *)source;
    int x;
    for (x = 0; x < width; x++) {
        fi_u16 p = src[x];
        target[FREEIMG_RGBA_RED]   = (fi_u8)((((p & FREEIMG_16_565_RED_MASK)   >> FREEIMG_16_565_RED_SHIFT)   * 255U + 15U) / 31U);
        target[FREEIMG_RGBA_GREEN] = (fi_u8)((((p & FREEIMG_16_565_GREEN_MASK) >> FREEIMG_16_565_GREEN_SHIFT) * 255U + 31U) / 63U);
        target[FREEIMG_RGBA_BLUE]  = (fi_u8)((((p & FREEIMG_16_565_BLUE_MASK)  >> FREEIMG_16_565_BLUE_SHIFT)  * 255U + 15U) / 31U);
        target += 3;
    }
}

void EXPORT freeimg_convert_line_32_to_24(fi_u8 *target, const fi_u8 *source, int width)
{
    int x;
    for (x = 0; x < width; x++) {
        target[0] = source[0];
        target[1] = source[1];
        target[2] = source[2];
        target += 3;
        source += 4;
    }
}

/* =========================================================================
 * Scanline Conversions: To 32-bit
 * ========================================================================= */
void EXPORT freeimg_convert_line_1_to_32(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette)
{
    int x;
    for (x = 0; x < width; x++) {
        unsigned idx = (source[x >> 3] & (0x80U >> (x & 7))) ? 1U : 0U;
        target[FREEIMG_RGBA_RED]   = palette[idx].red;
        target[FREEIMG_RGBA_GREEN] = palette[idx].green;
        target[FREEIMG_RGBA_BLUE]  = palette[idx].blue;
        target[FREEIMG_RGBA_ALPHA] = 255U;
        target += 4;
    }
}

void EXPORT freeimg_convert_line_1_to_32_map_transparency(fi_u8 *target, const fi_u8 *source, int width,
                                                          const freeimg_rgbquad *palette,
                                                          const fi_u8 *table, int transparent_pixels)
{
    int x;
    for (x = 0; x < width; x++) {
        unsigned idx = (source[x >> 3] & (0x80U >> (x & 7))) ? 1U : 0U;
        target[FREEIMG_RGBA_RED]   = palette[idx].red;
        target[FREEIMG_RGBA_GREEN] = palette[idx].green;
        target[FREEIMG_RGBA_BLUE]  = palette[idx].blue;
        target[FREEIMG_RGBA_ALPHA] = (table != NULL && (int)idx < transparent_pixels) ? table[idx] : 255U;
        target += 4;
    }
}

void EXPORT freeimg_convert_line_4_to_32(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette)
{
    int x;
    for (x = 0; x < width; x++) {
        unsigned idx = (x & 1) ? (source[x >> 1] & 0x0FU) : (source[x >> 1] >> 4);
        target[FREEIMG_RGBA_RED]   = palette[idx].red;
        target[FREEIMG_RGBA_GREEN] = palette[idx].green;
        target[FREEIMG_RGBA_BLUE]  = palette[idx].blue;
        target[FREEIMG_RGBA_ALPHA] = 255U;
        target += 4;
    }
}

void EXPORT freeimg_convert_line_4_to_32_map_transparency(fi_u8 *target, const fi_u8 *source, int width,
                                                          const freeimg_rgbquad *palette,
                                                          const fi_u8 *table, int transparent_pixels)
{
    int x;
    for (x = 0; x < width; x++) {
        unsigned idx = (x & 1) ? (source[x >> 1] & 0x0FU) : (source[x >> 1] >> 4);
        target[FREEIMG_RGBA_RED]   = palette[idx].red;
        target[FREEIMG_RGBA_GREEN] = palette[idx].green;
        target[FREEIMG_RGBA_BLUE]  = palette[idx].blue;
        target[FREEIMG_RGBA_ALPHA] = (table != NULL && (int)idx < transparent_pixels) ? table[idx] : 255U;
        target += 4;
    }
}

void EXPORT freeimg_convert_line_8_to_32(fi_u8 *target, const fi_u8 *source, int width, const freeimg_rgbquad *palette)
{
    int x;
    for (x = 0; x < width; x++) {
        unsigned idx = source[x];
        target[FREEIMG_RGBA_RED]   = palette[idx].red;
        target[FREEIMG_RGBA_GREEN] = palette[idx].green;
        target[FREEIMG_RGBA_BLUE]  = palette[idx].blue;
        target[FREEIMG_RGBA_ALPHA] = 255U;
        target += 4;
    }
}

void EXPORT freeimg_convert_line_8_to_32_map_transparency(fi_u8 *target, const fi_u8 *source, int width,
                                                          const freeimg_rgbquad *palette,
                                                          const fi_u8 *table, int transparent_pixels)
{
    int x;
    for (x = 0; x < width; x++) {
        unsigned idx = source[x];
        target[FREEIMG_RGBA_RED]   = palette[idx].red;
        target[FREEIMG_RGBA_GREEN] = palette[idx].green;
        target[FREEIMG_RGBA_BLUE]  = palette[idx].blue;
        target[FREEIMG_RGBA_ALPHA] = (table != NULL && (int)idx < transparent_pixels) ? table[idx] : 255U;
        target += 4;
    }
}

void EXPORT freeimg_convert_line_16_to_32_555(fi_u8 *target, const fi_u8 *source, int width)
{
    const fi_u16 *src = (const fi_u16 *)source;
    int x;
    for (x = 0; x < width; x++) {
        fi_u16 p = src[x];
        target[FREEIMG_RGBA_RED]   = (fi_u8)((((p & FREEIMG_16_555_RED_MASK)   >> FREEIMG_16_555_RED_SHIFT)   * 255U + 15U) / 31U);
        target[FREEIMG_RGBA_GREEN] = (fi_u8)((((p & FREEIMG_16_555_GREEN_MASK) >> FREEIMG_16_555_GREEN_SHIFT) * 255U + 15U) / 31U);
        target[FREEIMG_RGBA_BLUE]  = (fi_u8)((((p & FREEIMG_16_555_BLUE_MASK)  >> FREEIMG_16_555_BLUE_SHIFT)  * 255U + 15U) / 31U);
        target[FREEIMG_RGBA_ALPHA] = 255U;
        target += 4;
    }
}

void EXPORT freeimg_convert_line_16_to_32_565(fi_u8 *target, const fi_u8 *source, int width)
{
    const fi_u16 *src = (const fi_u16 *)source;
    int x;
    for (x = 0; x < width; x++) {
        fi_u16 p = src[x];
        target[FREEIMG_RGBA_RED]   = (fi_u8)((((p & FREEIMG_16_565_RED_MASK)   >> FREEIMG_16_565_RED_SHIFT)   * 255U + 15U) / 31U);
        target[FREEIMG_RGBA_GREEN] = (fi_u8)((((p & FREEIMG_16_565_GREEN_MASK) >> FREEIMG_16_565_GREEN_SHIFT) * 255U + 31U) / 63U);
        target[FREEIMG_RGBA_BLUE]  = (fi_u8)((((p & FREEIMG_16_565_BLUE_MASK)  >> FREEIMG_16_565_BLUE_SHIFT)  * 255U + 15U) / 31U);
        target[FREEIMG_RGBA_ALPHA] = 255U;
        target += 4;
    }
}

void EXPORT freeimg_convert_line_24_to_32(fi_u8 *target, const fi_u8 *source, int width)
{
    int x;
    for (x = 0; x < width; x++) {
        target[0] = source[0];
        target[1] = source[1];
        target[2] = source[2];
        target[3] = 255U;
        target += 4;
        source += 3;
    }
}

/* =========================================================================
 * Parallel Scanline Conversion Dispatcher
 * ========================================================================= */
typedef struct fi_conv_ctx {
    freeimg_bitmap *src;
    freeimg_bitmap *dst;
    int             mode;
} fi_conv_ctx;

enum {
    FI_CM_TO_4 = 1,
    FI_CM_TO_8,
    FI_CM_TO_GREY,
    FI_CM_TO_16_555,
    FI_CM_TO_16_565,
    FI_CM_TO_24,
    FI_CM_TO_32
};

static void fi_conv_rows_worker(size_t y_start, size_t y_end, void *user_ctx)
{
    fi_conv_ctx *ctx = (fi_conv_ctx *)user_ctx;
    freeimg_bitmap *src = ctx->src;
    freeimg_bitmap *dst = ctx->dst;
    int w = (int)freeimg_get_width(src);
    unsigned int sbpp = freeimg_get_bpp(src);
    const freeimg_rgbquad *spal = freeimg_get_palette(src);
    int is565 = (freeimg_get_green_mask(src) == FREEIMG_16_565_GREEN_MASK);
    int use_trans = freeimg_is_transparent(src);
    const fi_u8 *ttbl = freeimg_get_transparency_table(src);
    int tcnt = (int)freeimg_get_transparency_count(src);
    size_t y;

    for (y = y_start; y < y_end; y++) {
        const fi_u8 *srow = freeimg_get_scanline(src, (int)y);
        fi_u8 *drow = freeimg_get_scanline(dst, (int)y);

        switch (ctx->mode) {
            case FI_CM_TO_4:
                if      (sbpp == 1U)  freeimg_convert_line_1_to_4(drow, srow, w);
                else if (sbpp == 8U)  freeimg_convert_line_8_to_4(drow, srow, w, spal);
                else if (sbpp == 16U) { if (is565) freeimg_convert_line_16_to_4_565(drow, srow, w); else freeimg_convert_line_16_to_4_555(drow, srow, w); }
                else if (sbpp == 24U) freeimg_convert_line_24_to_4(drow, srow, w);
                else if (sbpp == 32U) freeimg_convert_line_32_to_4(drow, srow, w);
                break;

            case FI_CM_TO_8:
                if      (sbpp == 1U)  freeimg_convert_line_1_to_8(drow, srow, w);
                else if (sbpp == 4U)  freeimg_convert_line_4_to_8(drow, srow, w);
                else if (sbpp == 16U) { if (is565) freeimg_convert_line_16_to_8_565(drow, srow, w); else freeimg_convert_line_16_to_8_555(drow, srow, w); }
                else if (sbpp == 24U) freeimg_convert_line_24_to_8(drow, srow, w);
                else if (sbpp == 32U) freeimg_convert_line_32_to_8(drow, srow, w);
                break;

            case FI_CM_TO_GREY:
                if (sbpp == 1U || sbpp == 4U || sbpp == 8U) {
                    int x;
                    for (x = 0; x < w; x++) {
                        unsigned idx = 0U;
                        if (sbpp == 1U) idx = (srow[x >> 3] & (0x80U >> (x & 7))) ? 1U : 0U;
                        else if (sbpp == 4U) idx = (x & 1) ? (srow[x >> 1] & 0x0FU) : (srow[x >> 1] >> 4);
                        else idx = srow[x];
                        drow[x] = (spal != NULL) ? FI_LUMA_U8(spal[idx].red, spal[idx].green, spal[idx].blue) : (fi_u8)idx;
                    }
                } else if (sbpp == 16U) {
                    if (is565) freeimg_convert_line_16_to_8_565(drow, srow, w);
                    else       freeimg_convert_line_16_to_8_555(drow, srow, w);
                } else if (sbpp == 24U) {
                    freeimg_convert_line_24_to_8(drow, srow, w);
                } else if (sbpp == 32U) {
                    freeimg_convert_line_32_to_8(drow, srow, w);
                }
                break;

            case FI_CM_TO_16_555:
                if      (sbpp == 1U)  freeimg_convert_line_1_to_16_555(drow, srow, w, spal);
                else if (sbpp == 4U)  freeimg_convert_line_4_to_16_555(drow, srow, w, spal);
                else if (sbpp == 8U)  freeimg_convert_line_8_to_16_555(drow, srow, w, spal);
                else if (sbpp == 16U) { if (is565) freeimg_convert_line_16_565_to_16_555(drow, srow, w); else memcpy(drow, srow, (size_t)w * 2); }
                else if (sbpp == 24U) freeimg_convert_line_24_to_16_555(drow, srow, w);
                else if (sbpp == 32U) freeimg_convert_line_32_to_16_555(drow, srow, w);
                break;

            case FI_CM_TO_16_565:
                if      (sbpp == 1U)  freeimg_convert_line_1_to_16_565(drow, srow, w, spal);
                else if (sbpp == 4U)  freeimg_convert_line_4_to_16_565(drow, srow, w, spal);
                else if (sbpp == 8U)  freeimg_convert_line_8_to_16_565(drow, srow, w, spal);
                else if (sbpp == 16U) { if (!is565) freeimg_convert_line_16_555_to_16_565(drow, srow, w); else memcpy(drow, srow, (size_t)w * 2); }
                else if (sbpp == 24U) freeimg_convert_line_24_to_16_565(drow, srow, w);
                else if (sbpp == 32U) freeimg_convert_line_32_to_16_565(drow, srow, w);
                break;

            case FI_CM_TO_24:
                if      (sbpp == 1U)  freeimg_convert_line_1_to_24(drow, srow, w, spal);
                else if (sbpp == 4U)  freeimg_convert_line_4_to_24(drow, srow, w, spal);
                else if (sbpp == 8U)  freeimg_convert_line_8_to_24(drow, srow, w, spal);
                else if (sbpp == 16U) { if (is565) freeimg_convert_line_16_to_24_565(drow, srow, w); else freeimg_convert_line_16_to_24_555(drow, srow, w); }
                else if (sbpp == 32U) freeimg_convert_line_32_to_24(drow, srow, w);
                break;

            case FI_CM_TO_32:
                if (sbpp == 1U) {
                    if (use_trans) freeimg_convert_line_1_to_32_map_transparency(drow, srow, w, spal, ttbl, tcnt);
                    else           freeimg_convert_line_1_to_32(drow, srow, w, spal);
                } else if (sbpp == 4U) {
                    if (use_trans) freeimg_convert_line_4_to_32_map_transparency(drow, srow, w, spal, ttbl, tcnt);
                    else           freeimg_convert_line_4_to_32(drow, srow, w, spal);
                } else if (sbpp == 8U) {
                    if (use_trans) freeimg_convert_line_8_to_32_map_transparency(drow, srow, w, spal, ttbl, tcnt);
                    else           freeimg_convert_line_8_to_32(drow, srow, w, spal);
                } else if (sbpp == 16U) {
                    if (is565) freeimg_convert_line_16_to_32_565(drow, srow, w);
                    else       freeimg_convert_line_16_to_32_555(drow, srow, w);
                } else if (sbpp == 24U) {
                    freeimg_convert_line_24_to_32(drow, srow, w);
                }
                break;

            default:
                break;
        }
    }
}

static freeimg_bitmap *fi_run_bitmap_conv(freeimg_bitmap *src, int dst_bpp,
                                          unsigned int rm, unsigned int gm, unsigned int bm,
                                          int mode, int copy_pal)
{
    freeimg_bitmap *dst;
    fi_conv_ctx ctx;
    unsigned int h;

    if (src == NULL || freeimg_get_image_type(src) != FREEIMG_TYPE_BITMAP) {
        return NULL;
    }
    h = freeimg_get_height(src);
    dst = freeimg_allocate((int)freeimg_get_width(src), (int)h, dst_bpp, rm, gm, bm);
    if (dst == NULL) {
        return NULL;
    }
    fi_bitmap_copy_header_meta(dst, src);
    if (dst_bpp <= 8) {
        fi_fill_grey_palette(dst);
        if (copy_pal && freeimg_get_colors_used(src) > 0U &&
            freeimg_get_colors_used(src) <= freeimg_get_colors_used(dst)) {
            memcpy(freeimg_get_palette(dst), freeimg_get_palette(src),
                   freeimg_get_colors_used(src) * sizeof(freeimg_rgbquad));
        }
    }

    ctx.src  = src;
    ctx.dst  = dst;
    ctx.mode = mode;
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)h, 64,
                                    fi_conv_rows_worker, &ctx);
    return dst;
}

freeimg_bitmap EXPORT *freeimg_convert_to_4bits(freeimg_bitmap *dib)
{
    if (dib == NULL) return NULL;
    if (freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return NULL;
    if (freeimg_get_bpp(dib) == 4U) return freeimg_clone(dib);
    return fi_run_bitmap_conv(dib, 4, 0, 0, 0, FI_CM_TO_4, 0);
}

freeimg_bitmap EXPORT *freeimg_convert_to_8bits(freeimg_bitmap *dib)
{
    freeimg_type t;
    if (dib == NULL) return NULL;
    t = freeimg_get_image_type(dib);
    if (t == FREEIMG_TYPE_UINT16) {
        unsigned int w = freeimg_get_width(dib), h = freeimg_get_height(dib), y, x;
        freeimg_bitmap *dst = freeimg_allocate((int)w, (int)h, 8, 0, 0, 0);
        if (dst == NULL) return NULL;
        fi_fill_grey_palette(dst);
        fi_bitmap_copy_header_meta(dst, dib);
        for (y = 0; y < h; y++) {
            const fi_u16 *s = (const fi_u16 *)freeimg_get_scanline(dib, (int)y);
            fi_u8 *d = freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) d[x] = (fi_u8)(s[x] >> 8);
        }
        return dst;
    }
    if (t != FREEIMG_TYPE_BITMAP) return NULL;
    if (freeimg_get_bpp(dib) == 8U) return freeimg_clone(dib);
    return fi_run_bitmap_conv(dib, 8, 0, 0, 0, FI_CM_TO_8, (freeimg_get_bpp(dib) < 8U));
}

freeimg_bitmap EXPORT *freeimg_convert_to_greyscale(freeimg_bitmap *dib)
{
    if (dib == NULL) return NULL;
    if (freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) {
        freeimg_bitmap *std_bmp = freeimg_convert_to_standard_type(dib, 1);
        freeimg_bitmap *res;
        if (std_bmp == NULL) return NULL;
        res = freeimg_convert_to_greyscale(std_bmp);
        freeimg_unload(std_bmp);
        return res;
    }
    return fi_run_bitmap_conv(dib, 8, 0, 0, 0, FI_CM_TO_GREY, 0);
}

freeimg_bitmap EXPORT *freeimg_convert_to_16bits_555(freeimg_bitmap *dib)
{
    if (dib == NULL || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return NULL;
    if (freeimg_get_bpp(dib) == 16U && freeimg_get_green_mask(dib) == FREEIMG_16_555_GREEN_MASK) {
        return freeimg_clone(dib);
    }
    return fi_run_bitmap_conv(dib, 16, FREEIMG_16_555_RED_MASK, FREEIMG_16_555_GREEN_MASK, FREEIMG_16_555_BLUE_MASK, FI_CM_TO_16_555, 0);
}

freeimg_bitmap EXPORT *freeimg_convert_to_16bits_565(freeimg_bitmap *dib)
{
    if (dib == NULL || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return NULL;
    if (freeimg_get_bpp(dib) == 16U && freeimg_get_green_mask(dib) == FREEIMG_16_565_GREEN_MASK) {
        return freeimg_clone(dib);
    }
    return fi_run_bitmap_conv(dib, 16, FREEIMG_16_565_RED_MASK, FREEIMG_16_565_GREEN_MASK, FREEIMG_16_565_BLUE_MASK, FI_CM_TO_16_565, 0);
}

freeimg_bitmap EXPORT *freeimg_convert_to_24bits(freeimg_bitmap *dib)
{
    freeimg_type t;
    if (dib == NULL) return NULL;
    t = freeimg_get_image_type(dib);
    if (t == FREEIMG_TYPE_RGB16 || t == FREEIMG_TYPE_RGBA16) {
        unsigned int w = freeimg_get_width(dib), h = freeimg_get_height(dib), y, x;
        freeimg_bitmap *dst = freeimg_allocate((int)w, (int)h, 24, 0, 0, 0);
        if (dst == NULL) return NULL;
        fi_bitmap_copy_header_meta(dst, dib);
        for (y = 0; y < h; y++) {
            fi_u8 *d = freeimg_get_scanline(dst, (int)y);
            if (t == FREEIMG_TYPE_RGB16) {
                const freeimg_rgb16 *s = (const freeimg_rgb16 *)freeimg_get_scanline(dib, (int)y);
                for (x = 0; x < w; x++, d += 3) {
                    d[FREEIMG_RGBA_RED]   = (fi_u8)(s[x].red >> 8);
                    d[FREEIMG_RGBA_GREEN] = (fi_u8)(s[x].green >> 8);
                    d[FREEIMG_RGBA_BLUE]  = (fi_u8)(s[x].blue >> 8);
                }
            } else {
                const freeimg_rgba16 *s = (const freeimg_rgba16 *)freeimg_get_scanline(dib, (int)y);
                for (x = 0; x < w; x++, d += 3) {
                    d[FREEIMG_RGBA_RED]   = (fi_u8)(s[x].red >> 8);
                    d[FREEIMG_RGBA_GREEN] = (fi_u8)(s[x].green >> 8);
                    d[FREEIMG_RGBA_BLUE]  = (fi_u8)(s[x].blue >> 8);
                }
            }
        }
        return dst;
    }
    if (t != FREEIMG_TYPE_BITMAP) return NULL;
    if (freeimg_get_bpp(dib) == 24U) return freeimg_clone(dib);
    return fi_run_bitmap_conv(dib, 24, 0, 0, 0, FI_CM_TO_24, 0);
}

freeimg_bitmap EXPORT *freeimg_convert_to_32bits(freeimg_bitmap *dib)
{
    freeimg_type t;
    if (dib == NULL) return NULL;
    t = freeimg_get_image_type(dib);
    if (t == FREEIMG_TYPE_RGB16 || t == FREEIMG_TYPE_RGBA16) {
        unsigned int w = freeimg_get_width(dib), h = freeimg_get_height(dib), y, x;
        freeimg_bitmap *dst = freeimg_allocate((int)w, (int)h, 32, 0, 0, 0);
        if (dst == NULL) return NULL;
        fi_bitmap_copy_header_meta(dst, dib);
        for (y = 0; y < h; y++) {
            fi_u8 *d = freeimg_get_scanline(dst, (int)y);
            if (t == FREEIMG_TYPE_RGB16) {
                const freeimg_rgb16 *s = (const freeimg_rgb16 *)freeimg_get_scanline(dib, (int)y);
                for (x = 0; x < w; x++, d += 4) {
                    d[FREEIMG_RGBA_RED]   = (fi_u8)(s[x].red >> 8);
                    d[FREEIMG_RGBA_GREEN] = (fi_u8)(s[x].green >> 8);
                    d[FREEIMG_RGBA_BLUE]  = (fi_u8)(s[x].blue >> 8);
                    d[FREEIMG_RGBA_ALPHA] = 255U;
                }
            } else {
                const freeimg_rgba16 *s = (const freeimg_rgba16 *)freeimg_get_scanline(dib, (int)y);
                for (x = 0; x < w; x++, d += 4) {
                    d[FREEIMG_RGBA_RED]   = (fi_u8)(s[x].red >> 8);
                    d[FREEIMG_RGBA_GREEN] = (fi_u8)(s[x].green >> 8);
                    d[FREEIMG_RGBA_BLUE]  = (fi_u8)(s[x].blue >> 8);
                    d[FREEIMG_RGBA_ALPHA] = (fi_u8)(s[x].alpha >> 8);
                }
            }
        }
        return dst;
    }
    if (t != FREEIMG_TYPE_BITMAP) return NULL;
    if (freeimg_get_bpp(dib) == 32U) return freeimg_clone(dib);
    return fi_run_bitmap_conv(dib, 32, 0, 0, 0, FI_CM_TO_32, 0);
}

/* =========================================================================
 * Raw Bits Import & Export
 * ========================================================================= */
freeimg_bitmap EXPORT *freeimg_convert_from_raw_bits_ex(int copy_source, fi_u8 *bits,
                                                        freeimg_type type, int width, int height,
                                                        int pitch, unsigned int bpp,
                                                        unsigned int red_mask,
                                                        unsigned int green_mask,
                                                        unsigned int blue_mask,
                                                        int topdown)
{
    freeimg_bitmap *dib;
    int y;
    unsigned int line;

    if (bits == NULL || width <= 0 || height <= 0) {
        return NULL;
    }
    if (!copy_source && !topdown) {
        return freeimg_allocate_header_for_bits(bits, (unsigned int)pitch, type, width, height,
                                                (int)bpp, red_mask, green_mask, blue_mask);
    }

    dib = freeimg_allocate_t(type, width, height, (int)bpp, red_mask, green_mask, blue_mask);
    if (dib == NULL) {
        return NULL;
    }
    line = freeimg_get_line(dib);
    for (y = 0; y < height; y++) {
        int dst_y = topdown ? (height - 1 - y) : y;
        memcpy(freeimg_get_scanline(dib, dst_y), bits + (size_t)y * (size_t)pitch, line);
    }
    return dib;
}

freeimg_bitmap EXPORT *freeimg_convert_from_raw_bits(fi_u8 *bits, int width, int height, int pitch,
                                                     unsigned int bpp,
                                                     unsigned int red_mask,
                                                     unsigned int green_mask,
                                                     unsigned int blue_mask,
                                                     int topdown)
{
    return freeimg_convert_from_raw_bits_ex(1, bits, FREEIMG_TYPE_BITMAP, width, height, pitch,
                                            bpp, red_mask, green_mask, blue_mask, topdown);
}

void EXPORT freeimg_convert_to_raw_bits(fi_u8 *bits, freeimg_bitmap *dib, int pitch,
                                        unsigned int bpp,
                                        unsigned int red_mask,
                                        unsigned int green_mask,
                                        unsigned int blue_mask,
                                        int topdown)
{
    freeimg_bitmap *tmp = dib;
    int need_free = 0;
    unsigned int h;
    unsigned int y;
    unsigned int line;

    if (bits == NULL || dib == NULL) {
        return;
    }
    if (freeimg_get_image_type(dib) == FREEIMG_TYPE_BITMAP && freeimg_get_bpp(dib) != bpp) {
        switch (bpp) {
            case 8U:  tmp = freeimg_convert_to_8bits(dib); break;
            case 16U: tmp = (green_mask == FREEIMG_16_565_GREEN_MASK) ? freeimg_convert_to_16bits_565(dib) : freeimg_convert_to_16bits_555(dib); break;
            case 24U: tmp = freeimg_convert_to_24bits(dib); break;
            case 32U: tmp = freeimg_convert_to_32bits(dib); break;
            default:  break;
        }
        if (tmp != dib) {
            need_free = 1;
        }
    }
    (void)red_mask;
    (void)blue_mask;
    if (tmp == NULL) {
        return;
    }

    h    = freeimg_get_height(tmp);
    line = freeimg_get_line(tmp);
    for (y = 0; y < h; y++) {
        unsigned int src_y = topdown ? (h - 1U - y) : y;
        memcpy(bits + (size_t)y * (size_t)pitch, freeimg_get_scanline(tmp, (int)src_y), line);
    }
    if (need_free) {
        freeimg_unload(tmp);
    }
}

/* =========================================================================
 * High-Precision Type Conversions (UINT16 / RGB16 / RGBA16 / FLOAT / RGBF / RGBAF)
 * ========================================================================= */
freeimg_bitmap EXPORT *freeimg_convert_to_float(freeimg_bitmap *dib)
{
    freeimg_type t;
    unsigned int w, h, y, x;
    freeimg_bitmap *dst;

    if (dib == NULL) return NULL;
    t = freeimg_get_image_type(dib);
    if (t == FREEIMG_TYPE_FLOAT) return freeimg_clone(dib);

    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    dst = freeimg_allocate_t(FREEIMG_TYPE_FLOAT, (int)w, (int)h, 32, 0, 0, 0);
    if (dst == NULL) return NULL;
    fi_bitmap_copy_header_meta(dst, dib);

    if (t == FREEIMG_TYPE_BITMAP) {
        freeimg_bitmap *g = (freeimg_get_bpp(dib) == 8U && freeimg_get_color_type(dib) == FREEIMG_COLOR_MINISBLACK)
                            ? dib : freeimg_convert_to_greyscale(dib);
        if (g == NULL) { freeimg_unload(dst); return NULL; }
        for (y = 0; y < h; y++) {
            const fi_u8 *s = freeimg_get_scanline(g, (int)y);
            float *d = (float *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) d[x] = (float)s[x] / 255.0f;
        }
        if (g != dib) freeimg_unload(g);
    } else if (t == FREEIMG_TYPE_UINT16) {
        for (y = 0; y < h; y++) {
            const fi_u16 *s = (const fi_u16 *)freeimg_get_scanline(dib, (int)y);
            float *d = (float *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) d[x] = (float)s[x] / 65535.0f;
        }
    } else if (t == FREEIMG_TYPE_RGBF) {
        for (y = 0; y < h; y++) {
            const freeimg_rgbf *s = (const freeimg_rgbf *)freeimg_get_scanline(dib, (int)y);
            float *d = (float *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) d[x] = 0.299f * s[x].red + 0.587f * s[x].green + 0.114f * s[x].blue;
        }
    } else if (t == FREEIMG_TYPE_DOUBLE) {
        for (y = 0; y < h; y++) {
            const double *s = (const double *)freeimg_get_scanline(dib, (int)y);
            float *d = (float *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) d[x] = (float)s[x];
        }
    } else {
        freeimg_unload(dst);
        return NULL;
    }
    return dst;
}

freeimg_bitmap EXPORT *freeimg_convert_to_rgbf(freeimg_bitmap *dib)
{
    freeimg_type t;
    unsigned int w, h, y, x;
    freeimg_bitmap *dst;

    if (dib == NULL) return NULL;
    t = freeimg_get_image_type(dib);
    if (t == FREEIMG_TYPE_RGBF) return freeimg_clone(dib);

    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    dst = freeimg_allocate_t(FREEIMG_TYPE_RGBF, (int)w, (int)h, 96, 0, 0, 0);
    if (dst == NULL) return NULL;
    fi_bitmap_copy_header_meta(dst, dib);

    if (t == FREEIMG_TYPE_BITMAP) {
        freeimg_bitmap *rgb = (freeimg_get_bpp(dib) == 24U) ? dib : freeimg_convert_to_24bits(dib);
        if (rgb == NULL) { freeimg_unload(dst); return NULL; }
        for (y = 0; y < h; y++) {
            const fi_u8 *s = freeimg_get_scanline(rgb, (int)y);
            freeimg_rgbf *d = (freeimg_rgbf *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++, s += 3) {
                d[x].red   = (float)s[FREEIMG_RGBA_RED]   / 255.0f;
                d[x].green = (float)s[FREEIMG_RGBA_GREEN] / 255.0f;
                d[x].blue  = (float)s[FREEIMG_RGBA_BLUE]  / 255.0f;
            }
        }
        if (rgb != dib) freeimg_unload(rgb);
    } else if (t == FREEIMG_TYPE_RGB16) {
        for (y = 0; y < h; y++) {
            const freeimg_rgb16 *s = (const freeimg_rgb16 *)freeimg_get_scanline(dib, (int)y);
            freeimg_rgbf *d = (freeimg_rgbf *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) {
                d[x].red   = (float)s[x].red   / 65535.0f;
                d[x].green = (float)s[x].green / 65535.0f;
                d[x].blue  = (float)s[x].blue  / 65535.0f;
            }
        }
    } else if (t == FREEIMG_TYPE_RGBA16) {
        for (y = 0; y < h; y++) {
            const freeimg_rgba16 *s = (const freeimg_rgba16 *)freeimg_get_scanline(dib, (int)y);
            freeimg_rgbf *d = (freeimg_rgbf *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) {
                d[x].red   = (float)s[x].red   / 65535.0f;
                d[x].green = (float)s[x].green / 65535.0f;
                d[x].blue  = (float)s[x].blue  / 65535.0f;
            }
        }
    } else if (t == FREEIMG_TYPE_RGBAF) {
        for (y = 0; y < h; y++) {
            const freeimg_rgbaf *s = (const freeimg_rgbaf *)freeimg_get_scanline(dib, (int)y);
            freeimg_rgbf *d = (freeimg_rgbf *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) {
                d[x].red   = s[x].red;
                d[x].green = s[x].green;
                d[x].blue  = s[x].blue;
            }
        }
    } else if (t == FREEIMG_TYPE_FLOAT) {
        for (y = 0; y < h; y++) {
            const float *s = (const float *)freeimg_get_scanline(dib, (int)y);
            freeimg_rgbf *d = (freeimg_rgbf *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) {
                d[x].red = d[x].green = d[x].blue = s[x];
            }
        }
    } else {
        freeimg_unload(dst);
        return NULL;
    }
    return dst;
}

freeimg_bitmap EXPORT *freeimg_convert_to_rgbaf(freeimg_bitmap *dib)
{
    freeimg_type t;
    unsigned int w, h, y, x;
    freeimg_bitmap *dst;

    if (dib == NULL) return NULL;
    t = freeimg_get_image_type(dib);
    if (t == FREEIMG_TYPE_RGBAF) return freeimg_clone(dib);

    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    dst = freeimg_allocate_t(FREEIMG_TYPE_RGBAF, (int)w, (int)h, 128, 0, 0, 0);
    if (dst == NULL) return NULL;
    fi_bitmap_copy_header_meta(dst, dib);

    if (t == FREEIMG_TYPE_BITMAP) {
        freeimg_bitmap *rgba = (freeimg_get_bpp(dib) == 32U) ? dib : freeimg_convert_to_32bits(dib);
        if (rgba == NULL) { freeimg_unload(dst); return NULL; }
        for (y = 0; y < h; y++) {
            const fi_u8 *s = freeimg_get_scanline(rgba, (int)y);
            freeimg_rgbaf *d = (freeimg_rgbaf *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++, s += 4) {
                d[x].red   = (float)s[FREEIMG_RGBA_RED]   / 255.0f;
                d[x].green = (float)s[FREEIMG_RGBA_GREEN] / 255.0f;
                d[x].blue  = (float)s[FREEIMG_RGBA_BLUE]  / 255.0f;
                d[x].alpha = (float)s[FREEIMG_RGBA_ALPHA] / 255.0f;
            }
        }
        if (rgba != dib) freeimg_unload(rgba);
    } else if (t == FREEIMG_TYPE_RGBF) {
        for (y = 0; y < h; y++) {
            const freeimg_rgbf *s = (const freeimg_rgbf *)freeimg_get_scanline(dib, (int)y);
            freeimg_rgbaf *d = (freeimg_rgbaf *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) {
                d[x].red   = s[x].red;
                d[x].green = s[x].green;
                d[x].blue  = s[x].blue;
                d[x].alpha = 1.0f;
            }
        }
    } else if (t == FREEIMG_TYPE_RGBA16) {
        for (y = 0; y < h; y++) {
            const freeimg_rgba16 *s = (const freeimg_rgba16 *)freeimg_get_scanline(dib, (int)y);
            freeimg_rgbaf *d = (freeimg_rgbaf *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) {
                d[x].red   = (float)s[x].red   / 65535.0f;
                d[x].green = (float)s[x].green / 65535.0f;
                d[x].blue  = (float)s[x].blue  / 65535.0f;
                d[x].alpha = (float)s[x].alpha / 65535.0f;
            }
        }
    } else {
        freeimg_unload(dst);
        return NULL;
    }
    return dst;
}

freeimg_bitmap EXPORT *freeimg_convert_to_uint16(freeimg_bitmap *dib)
{
    freeimg_type t;
    unsigned int w, h, y, x;
    freeimg_bitmap *dst;

    if (dib == NULL) return NULL;
    t = freeimg_get_image_type(dib);
    if (t == FREEIMG_TYPE_UINT16) return freeimg_clone(dib);

    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    dst = freeimg_allocate_t(FREEIMG_TYPE_UINT16, (int)w, (int)h, 16, 0, 0, 0);
    if (dst == NULL) return NULL;
    fi_bitmap_copy_header_meta(dst, dib);

    if (t == FREEIMG_TYPE_BITMAP) {
        freeimg_bitmap *g = freeimg_convert_to_greyscale(dib);
        if (g == NULL) { freeimg_unload(dst); return NULL; }
        for (y = 0; y < h; y++) {
            const fi_u8 *s = freeimg_get_scanline(g, (int)y);
            fi_u16 *d = (fi_u16 *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) d[x] = (fi_u16)(((fi_u16)s[x] << 8) | s[x]);
        }
        freeimg_unload(g);
    } else if (t == FREEIMG_TYPE_RGB16) {
        for (y = 0; y < h; y++) {
            const freeimg_rgb16 *s = (const freeimg_rgb16 *)freeimg_get_scanline(dib, (int)y);
            fi_u16 *d = (fi_u16 *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) {
                d[x] = fi_clamp_u16(0.299 * s[x].red + 0.587 * s[x].green + 0.114 * s[x].blue);
            }
        }
    } else if (t == FREEIMG_TYPE_FLOAT) {
        for (y = 0; y < h; y++) {
            const float *s = (const float *)freeimg_get_scanline(dib, (int)y);
            fi_u16 *d = (fi_u16 *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) d[x] = fi_clamp_u16((double)s[x] * 65535.0);
        }
    } else {
        freeimg_unload(dst);
        return NULL;
    }
    return dst;
}

freeimg_bitmap EXPORT *freeimg_convert_to_rgb16(freeimg_bitmap *dib)
{
    freeimg_type t;
    unsigned int w, h, y, x;
    freeimg_bitmap *dst;

    if (dib == NULL) return NULL;
    t = freeimg_get_image_type(dib);
    if (t == FREEIMG_TYPE_RGB16) return freeimg_clone(dib);

    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    dst = freeimg_allocate_t(FREEIMG_TYPE_RGB16, (int)w, (int)h, 48, 0, 0, 0);
    if (dst == NULL) return NULL;
    fi_bitmap_copy_header_meta(dst, dib);

    if (t == FREEIMG_TYPE_BITMAP) {
        freeimg_bitmap *rgb = (freeimg_get_bpp(dib) == 24U) ? dib : freeimg_convert_to_24bits(dib);
        if (rgb == NULL) { freeimg_unload(dst); return NULL; }
        for (y = 0; y < h; y++) {
            const fi_u8 *s = freeimg_get_scanline(rgb, (int)y);
            freeimg_rgb16 *d = (freeimg_rgb16 *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++, s += 3) {
                d[x].red   = (fi_u16)(((fi_u16)s[FREEIMG_RGBA_RED]   << 8) | s[FREEIMG_RGBA_RED]);
                d[x].green = (fi_u16)(((fi_u16)s[FREEIMG_RGBA_GREEN] << 8) | s[FREEIMG_RGBA_GREEN]);
                d[x].blue  = (fi_u16)(((fi_u16)s[FREEIMG_RGBA_BLUE]  << 8) | s[FREEIMG_RGBA_BLUE]);
            }
        }
        if (rgb != dib) freeimg_unload(rgb);
    } else if (t == FREEIMG_TYPE_RGBA16) {
        for (y = 0; y < h; y++) {
            const freeimg_rgba16 *s = (const freeimg_rgba16 *)freeimg_get_scanline(dib, (int)y);
            freeimg_rgb16 *d = (freeimg_rgb16 *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) {
                d[x].red = s[x].red; d[x].green = s[x].green; d[x].blue = s[x].blue;
            }
        }
    } else if (t == FREEIMG_TYPE_UINT16) {
        for (y = 0; y < h; y++) {
            const fi_u16 *s = (const fi_u16 *)freeimg_get_scanline(dib, (int)y);
            freeimg_rgb16 *d = (freeimg_rgb16 *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) {
                d[x].red = d[x].green = d[x].blue = s[x];
            }
        }
    } else if (t == FREEIMG_TYPE_RGBF) {
        for (y = 0; y < h; y++) {
            const freeimg_rgbf *s = (const freeimg_rgbf *)freeimg_get_scanline(dib, (int)y);
            freeimg_rgb16 *d = (freeimg_rgb16 *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) {
                d[x].red   = fi_clamp_u16((double)s[x].red   * 65535.0);
                d[x].green = fi_clamp_u16((double)s[x].green * 65535.0);
                d[x].blue  = fi_clamp_u16((double)s[x].blue  * 65535.0);
            }
        }
    } else {
        freeimg_unload(dst);
        return NULL;
    }
    return dst;
}

freeimg_bitmap EXPORT *freeimg_convert_to_rgba16(freeimg_bitmap *dib)
{
    freeimg_type t;
    unsigned int w, h, y, x;
    freeimg_bitmap *dst;

    if (dib == NULL) return NULL;
    t = freeimg_get_image_type(dib);
    if (t == FREEIMG_TYPE_RGBA16) return freeimg_clone(dib);

    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    dst = freeimg_allocate_t(FREEIMG_TYPE_RGBA16, (int)w, (int)h, 64, 0, 0, 0);
    if (dst == NULL) return NULL;
    fi_bitmap_copy_header_meta(dst, dib);

    if (t == FREEIMG_TYPE_BITMAP) {
        freeimg_bitmap *rgba = (freeimg_get_bpp(dib) == 32U) ? dib : freeimg_convert_to_32bits(dib);
        if (rgba == NULL) { freeimg_unload(dst); return NULL; }
        for (y = 0; y < h; y++) {
            const fi_u8 *s = freeimg_get_scanline(rgba, (int)y);
            freeimg_rgba16 *d = (freeimg_rgba16 *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++, s += 4) {
                d[x].red   = (fi_u16)(((fi_u16)s[FREEIMG_RGBA_RED]   << 8) | s[FREEIMG_RGBA_RED]);
                d[x].green = (fi_u16)(((fi_u16)s[FREEIMG_RGBA_GREEN] << 8) | s[FREEIMG_RGBA_GREEN]);
                d[x].blue  = (fi_u16)(((fi_u16)s[FREEIMG_RGBA_BLUE]  << 8) | s[FREEIMG_RGBA_BLUE]);
                d[x].alpha = (fi_u16)(((fi_u16)s[FREEIMG_RGBA_ALPHA] << 8) | s[FREEIMG_RGBA_ALPHA]);
            }
        }
        if (rgba != dib) freeimg_unload(rgba);
    } else if (t == FREEIMG_TYPE_RGB16) {
        for (y = 0; y < h; y++) {
            const freeimg_rgb16 *s = (const freeimg_rgb16 *)freeimg_get_scanline(dib, (int)y);
            freeimg_rgba16 *d = (freeimg_rgba16 *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) {
                d[x].red = s[x].red; d[x].green = s[x].green; d[x].blue = s[x].blue; d[x].alpha = 65535U;
            }
        }
    } else if (t == FREEIMG_TYPE_RGBAF) {
        for (y = 0; y < h; y++) {
            const freeimg_rgbaf *s = (const freeimg_rgbaf *)freeimg_get_scanline(dib, (int)y);
            freeimg_rgba16 *d = (freeimg_rgba16 *)freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) {
                d[x].red   = fi_clamp_u16((double)s[x].red   * 65535.0);
                d[x].green = fi_clamp_u16((double)s[x].green * 65535.0);
                d[x].blue  = fi_clamp_u16((double)s[x].blue  * 65535.0);
                d[x].alpha = fi_clamp_u16((double)s[x].alpha * 65535.0);
            }
        }
    } else {
        freeimg_unload(dst);
        return NULL;
    }
    return dst;
}

freeimg_bitmap EXPORT *freeimg_convert_to_standard_type(freeimg_bitmap *src, int scale_linear)
{
    freeimg_type t;
    unsigned int w, h, y, x;
    freeimg_bitmap *dst;

    if (src == NULL) return NULL;
    t = freeimg_get_image_type(src);
    if (t == FREEIMG_TYPE_BITMAP) return freeimg_clone(src);

    w = freeimg_get_width(src);
    h = freeimg_get_height(src);

    if (t == FREEIMG_TYPE_RGB16) return freeimg_convert_to_24bits(src);
    if (t == FREEIMG_TYPE_RGBA16) return freeimg_convert_to_32bits(src);
    if (t == FREEIMG_TYPE_RGBF || t == FREEIMG_TYPE_RGBAF) {
        int bpp = (t == FREEIMG_TYPE_RGBAF) ? 32 : 24;
        dst = freeimg_allocate((int)w, (int)h, bpp, 0, 0, 0);
        if (dst == NULL) return NULL;
        fi_bitmap_copy_header_meta(dst, src);
        for (y = 0; y < h; y++) {
            fi_u8 *d = freeimg_get_scanline(dst, (int)y);
            if (t == FREEIMG_TYPE_RGBF) {
                const freeimg_rgbf *s = (const freeimg_rgbf *)freeimg_get_scanline(src, (int)y);
                for (x = 0; x < w; x++, d += 3) {
                    d[FREEIMG_RGBA_RED]   = fi_clamp_u8((double)s[x].red   * 255.0);
                    d[FREEIMG_RGBA_GREEN] = fi_clamp_u8((double)s[x].green * 255.0);
                    d[FREEIMG_RGBA_BLUE]  = fi_clamp_u8((double)s[x].blue  * 255.0);
                }
            } else {
                const freeimg_rgbaf *s = (const freeimg_rgbaf *)freeimg_get_scanline(src, (int)y);
                for (x = 0; x < w; x++, d += 4) {
                    d[FREEIMG_RGBA_RED]   = fi_clamp_u8((double)s[x].red   * 255.0);
                    d[FREEIMG_RGBA_GREEN] = fi_clamp_u8((double)s[x].green * 255.0);
                    d[FREEIMG_RGBA_BLUE]  = fi_clamp_u8((double)s[x].blue  * 255.0);
                    d[FREEIMG_RGBA_ALPHA] = fi_clamp_u8((double)s[x].alpha * 255.0);
                }
            }
        }
        return dst;
    }

    /* Scalar single-channel types -> 8-bit greyscale */
    dst = freeimg_allocate((int)w, (int)h, 8, 0, 0, 0);
    if (dst == NULL) return NULL;
    fi_fill_grey_palette(dst);
    fi_bitmap_copy_header_meta(dst, src);

    if (scale_linear && w > 0U && h > 0U) {
        double minv = 1e300, maxv = -1e300, scale;
        for (y = 0; y < h; y++) {
            const void *row = freeimg_get_scanline(src, (int)y);
            for (x = 0; x < w; x++) {
                double v = 0.0;
                if      (t == FREEIMG_TYPE_UINT16)  v = (double)((const fi_u16 *)row)[x];
                else if (t == FREEIMG_TYPE_INT16)   v = (double)((const fi_i16 *)row)[x];
                else if (t == FREEIMG_TYPE_UINT32)  v = (double)((const fi_u32 *)row)[x];
                else if (t == FREEIMG_TYPE_INT32)   v = (double)((const fi_i32 *)row)[x];
                else if (t == FREEIMG_TYPE_FLOAT)   v = (double)((const float *)row)[x];
                else if (t == FREEIMG_TYPE_DOUBLE)  v = ((const double *)row)[x];
                else if (t == FREEIMG_TYPE_COMPLEX) {
                    const freeimg_complex *c = &((const freeimg_complex *)row)[x];
                    v = sqrt(c->r * c->r + c->i * c->i);
                }
                if (v < minv) minv = v;
                if (v > maxv) maxv = v;
            }
        }
        scale = (maxv > minv) ? (255.0 / (maxv - minv)) : 0.0;
        for (y = 0; y < h; y++) {
            const void *row = freeimg_get_scanline(src, (int)y);
            fi_u8 *d = freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) {
                double v = 0.0;
                if      (t == FREEIMG_TYPE_UINT16)  v = (double)((const fi_u16 *)row)[x];
                else if (t == FREEIMG_TYPE_INT16)   v = (double)((const fi_i16 *)row)[x];
                else if (t == FREEIMG_TYPE_UINT32)  v = (double)((const fi_u32 *)row)[x];
                else if (t == FREEIMG_TYPE_INT32)   v = (double)((const fi_i32 *)row)[x];
                else if (t == FREEIMG_TYPE_FLOAT)   v = (double)((const float *)row)[x];
                else if (t == FREEIMG_TYPE_DOUBLE)  v = ((const double *)row)[x];
                else if (t == FREEIMG_TYPE_COMPLEX) {
                    const freeimg_complex *c = &((const freeimg_complex *)row)[x];
                    v = sqrt(c->r * c->r + c->i * c->i);
                }
                d[x] = fi_clamp_u8((v - minv) * scale);
            }
        }
    } else {
        for (y = 0; y < h; y++) {
            const void *row = freeimg_get_scanline(src, (int)y);
            fi_u8 *d = freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) {
                double v = 0.0;
                if      (t == FREEIMG_TYPE_UINT16) v = (double)((const fi_u16 *)row)[x] / 257.0;
                else if (t == FREEIMG_TYPE_FLOAT)  v = (double)((const float *)row)[x] * 255.0;
                else if (t == FREEIMG_TYPE_DOUBLE) v = ((const double *)row)[x] * 255.0;
                d[x] = fi_clamp_u8(v);
            }
        }
    }
    return dst;
}

freeimg_bitmap EXPORT *freeimg_convert_to_type(freeimg_bitmap *src, freeimg_type dst_type, int scale_linear)
{
    if (src == NULL) return NULL;
    if (freeimg_get_image_type(src) == dst_type) return freeimg_clone(src);
    switch (dst_type) {
        case FREEIMG_TYPE_BITMAP: return freeimg_convert_to_standard_type(src, scale_linear);
        case FREEIMG_TYPE_UINT16: return freeimg_convert_to_uint16(src);
        case FREEIMG_TYPE_RGB16:  return freeimg_convert_to_rgb16(src);
        case FREEIMG_TYPE_RGBA16: return freeimg_convert_to_rgba16(src);
        case FREEIMG_TYPE_FLOAT:  return freeimg_convert_to_float(src);
        case FREEIMG_TYPE_RGBF:   return freeimg_convert_to_rgbf(src);
        case FREEIMG_TYPE_RGBAF:  return freeimg_convert_to_rgbaf(src);
        default:                  return NULL;
    }
}
