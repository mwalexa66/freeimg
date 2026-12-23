/******************************************************************************
 * MIT License
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 ******************************************************************************/

/**
 * @file freeimg_draw.h
 * @brief Lightweight pure ANSI C89 2D anti-aliased raster drawing primitives
 *        (lines, rectangles, circles, ellipses) and non-recursive span-queue
 *        flood fill. All coordinates are top-left image coordinates (0, 0 = top-left)
 *        and alpha-blend cleanly onto 8-bit, 24-bit, and 32-bit bitmaps.
 */

#ifndef FREEIMG_DRAW_H
#define FREEIMG_DRAW_H

#include "freeimg_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Draw a line segment from (@p x0, @p y0) to (@p x1, @p y1).
 * @param dib         Target 8-bit, 24-bit, or 32-bit bitmap.
 * @param x0          Start X (top-left origin).
 * @param y0          Start Y (top-left origin).
 * @param x1          End X (top-left origin).
 * @param y1          End Y (top-left origin).
 * @param color       RGBA color (alpha in @c color->reserved; 0 treated as 255 for 24-bit? No: use exact alpha, pass 255 for opaque).
 * @param thickness   Stroke width in pixels (<= 1 draws 1-pixel Xiaolin Wu/Bresenham line).
 * @param antialiased Non-zero to enable smooth sub-pixel anti-aliasing.
 */
int EXPORT freeimg_draw_line(freeimg_bitmap *dib,
                             int x0, int y0,
                             int x1, int y1,
                             const freeimg_rgbquad *color,
                             int thickness,
                             int antialiased);

/**
 * @brief Draw a filled or outlined axis-aligned rectangle [@p left, @p right) x [@p top, @p bottom).
 */
int EXPORT freeimg_draw_rect(freeimg_bitmap *dib,
                             int left, int top,
                             int right, int bottom,
                             const freeimg_rgbquad *color,
                             int thickness,
                             int filled);

/**
 * @brief Draw a filled or outlined circle centered at (@p cx, @p cy) with @p radius.
 */
int EXPORT freeimg_draw_circle(freeimg_bitmap *dib,
                               int cx, int cy,
                               int radius,
                               const freeimg_rgbquad *color,
                               int thickness,
                               int filled,
                               int antialiased);

/**
 * @brief Draw a filled or outlined axis-aligned ellipse centered at (@p cx, @p cy)
 *        with semi-axes (@p rx, @p ry).
 */
int EXPORT freeimg_draw_ellipse(freeimg_bitmap *dib,
                                int cx, int cy,
                                int rx, int ry,
                                const freeimg_rgbquad *color,
                                int thickness,
                                int filled,
                                int antialiased);

/**
 * @brief Non-recursive scanline span-queue flood fill starting at (@p seed_x, @p seed_y).
 * @param dib        Target 8-bit, 24-bit, or 32-bit bitmap.
 * @param seed_x     Seed X in top-left image coordinates.
 * @param seed_y     Seed Y in top-left image coordinates.
 * @param fill_color Replacement RGBA color.
 * @param tolerance  Maximum per-channel absolute difference from the seed pixel (0 = exact).
 * @return Number of pixels filled, or 0 if out of bounds / already filled.
 */
int EXPORT freeimg_flood_fill(freeimg_bitmap *dib,
                              int seed_x, int seed_y,
                              const freeimg_rgbquad *fill_color,
                              int tolerance);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_DRAW_H */
