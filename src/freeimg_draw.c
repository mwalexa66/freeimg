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
 * @file freeimg_draw.c
 * @brief Strict ANSI C89 anti-aliased 2D raster drawing primitives (lines,
 *        rectangles, circles, ellipses) and non-recursive span-queue flood fill.
 */

#include "freeimg_draw.h"
#include "freeimg_bitmap.h"
#include "freeimg_alloc.h"
#include "core/fi_bitset.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static fi_u8 fi_d_clamp_u8(double v) {
    if (v <= 0.0) return 0U;
    if (v >= 255.0) return 255U;
    return (fi_u8)(v + 0.5);
}

static double fi_d_clamp01(double v) {
    if (v <= 0.0) return 0.0;
    if (v >= 1.0) return 1.0;
    return v;
}

static void fi_draw_plot(freeimg_bitmap *dib, int w, int h, int bpp,
                         int x, int y, const freeimg_rgbquad *col, double cov) {
    fi_u8 *row;
    double sa;
    if (x < 0 || x >= w || y < 0 || y >= h || cov <= 0.0) return;
    if (cov > 1.0) cov = 1.0;

    sa = ((double)col->reserved / 255.0) * cov;
    if (sa <= 0.0) return;

    row = freeimg_get_scanline(dib, (unsigned)(h - 1 - y));
    if (bpp == 8) {
        double src_l = 0.299 * (double)col->red + 0.587 * (double)col->green + 0.114 * (double)col->blue;
        row[x] = fi_d_clamp_u8(src_l * sa + (double)row[x] * (1.0 - sa));
    } else if (bpp == 24) {
        fi_u8 *p = row + x * 3;
        double inv = 1.0 - sa;
        p[FREEIMG_RGBA_RED]   = fi_d_clamp_u8((double)col->red * sa + (double)p[FREEIMG_RGBA_RED] * inv);
        p[FREEIMG_RGBA_GREEN] = fi_d_clamp_u8((double)col->green * sa + (double)p[FREEIMG_RGBA_GREEN] * inv);
        p[FREEIMG_RGBA_BLUE]  = fi_d_clamp_u8((double)col->blue * sa + (double)p[FREEIMG_RGBA_BLUE] * inv);
    } else if (bpp == 32) {
        fi_u8 *p = row + x * 4;
        double da = (double)p[FREEIMG_RGBA_ALPHA] / 255.0;
        double oa = sa + da * (1.0 - sa);
        if (oa > 1e-8) {
            double inv_oa = 1.0 / oa;
            double k_d = da * (1.0 - sa);
            p[FREEIMG_RGBA_RED]   = fi_d_clamp_u8(((double)col->red * sa + (double)p[FREEIMG_RGBA_RED] * k_d) * inv_oa);
            p[FREEIMG_RGBA_GREEN] = fi_d_clamp_u8(((double)col->green * sa + (double)p[FREEIMG_RGBA_GREEN] * k_d) * inv_oa);
            p[FREEIMG_RGBA_BLUE]  = fi_d_clamp_u8(((double)col->blue * sa + (double)p[FREEIMG_RGBA_BLUE] * k_d) * inv_oa);
            p[FREEIMG_RGBA_ALPHA] = fi_d_clamp_u8(oa * 255.0);
        }
    }
}

static int fi_draw_check(freeimg_bitmap *dib, const freeimg_rgbquad *col, int *w, int *h, int *bpp) {
    if (!dib || !col || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    *w = (int)freeimg_get_width(dib);
    *h = (int)freeimg_get_height(dib);
    *bpp = (int)freeimg_get_bpp(dib);
    if (*w <= 0 || *h <= 0 || (*bpp != 8 && *bpp != 24 && *bpp != 32)) return 0;
    return 1;
}

/* =========================================================================
 * Line (Xiaolin Wu AA / Bresenham / Thick Anti-Aliased Capsule)
 * ========================================================================= */

static double fi_fpart(double x) {
    return x - floor(x);
}

int freeimg_draw_line(freeimg_bitmap *dib,
                      int x0, int y0, int x1, int y1,
                      const freeimg_rgbquad *color,
                      int thickness, int antialiased) {
    int w, h, bpp;
    if (!fi_draw_check(dib, color, &w, &h, &bpp)) return 0;
    if (thickness <= 1) {
        if (!antialiased) {
            int dx = abs(x1 - x0), sx = (x0 < x1) ? 1 : -1;
            int dy = -abs(y1 - y0), sy = (y0 < y1) ? 1 : -1;
            int err = dx + dy;
            for (;;) {
                fi_draw_plot(dib, w, h, bpp, x0, y0, color, 1.0);
                if (x0 == x1 && y0 == y1) break;
                {
                    int e2 = 2 * err;
                    if (e2 >= dy) { err += dy; x0 += sx; }
                    if (e2 <= dx) { err += dx; y0 += sy; }
                }
            }
        } else {
            /* Xiaolin Wu anti-aliased line */
            int steep = abs(y1 - y0) > abs(x1 - x0);
            double dx, dy, grad, xend, yend, xgap, intery;
            int xpxl1, ypxl1, xpxl2, ypxl2, x;
            if (steep) { int t = x0; x0 = y0; y0 = t; t = x1; x1 = y1; y1 = t; }
            if (x0 > x1) { int t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
            dx = (double)(x1 - x0);
            dy = (double)(y1 - y0);
            grad = (fabs(dx) < 1e-8) ? 1.0 : (dy / dx);

            xend = (double)x0;
            yend = (double)y0;
            xgap = 1.0 - fi_fpart(xend + 0.5);
            xpxl1 = x0;
            ypxl1 = (int)floor(yend);
            if (steep) {
                fi_draw_plot(dib, w, h, bpp, ypxl1, xpxl1, color, (1.0 - fi_fpart(yend)) * xgap);
                fi_draw_plot(dib, w, h, bpp, ypxl1 + 1, xpxl1, color, fi_fpart(yend) * xgap);
            } else {
                fi_draw_plot(dib, w, h, bpp, xpxl1, ypxl1, color, (1.0 - fi_fpart(yend)) * xgap);
                fi_draw_plot(dib, w, h, bpp, xpxl1, ypxl1 + 1, color, fi_fpart(yend) * xgap);
            }
            intery = yend + grad;

            xend = (double)x1;
            yend = (double)y1;
            xgap = fi_fpart(xend + 0.5);
            xpxl2 = x1;
            ypxl2 = (int)floor(yend);
            if (steep) {
                fi_draw_plot(dib, w, h, bpp, ypxl2, xpxl2, color, (1.0 - fi_fpart(yend)) * xgap);
                fi_draw_plot(dib, w, h, bpp, ypxl2 + 1, xpxl2, color, fi_fpart(yend) * xgap);
            } else {
                fi_draw_plot(dib, w, h, bpp, xpxl2, ypxl2, color, (1.0 - fi_fpart(yend)) * xgap);
                fi_draw_plot(dib, w, h, bpp, xpxl2, ypxl2 + 1, color, fi_fpart(yend) * xgap);
            }

            for (x = xpxl1 + 1; x < xpxl2; x++) {
                int iy = (int)floor(intery);
                double fp = fi_fpart(intery);
                if (steep) {
                    fi_draw_plot(dib, w, h, bpp, iy, x, color, 1.0 - fp);
                    fi_draw_plot(dib, w, h, bpp, iy + 1, x, color, fp);
                } else {
                    fi_draw_plot(dib, w, h, bpp, x, iy, color, 1.0 - fp);
                    fi_draw_plot(dib, w, h, bpp, x, iy + 1, color, fp);
                }
                intery += grad;
            }
        }
        return 1;
    }

    /* Thick capsule SDF rasterizer */
    {
        double half_t = 0.5 * (double)thickness;
        int pad = (int)ceil(half_t) + 2;
        int min_x = ((x0 < x1) ? x0 : x1) - pad;
        int max_x = ((x0 > x1) ? x0 : x1) + pad;
        int min_y = ((y0 < y1) ? y0 : y1) - pad;
        int max_y = ((y0 > y1) ? y0 : y1) + pad;
        double vx = (double)(x1 - x0);
        double vy = (double)(y1 - y0);
        double len2 = vx * vx + vy * vy;
        int y, x;

        if (min_x < 0) min_x = 0;
        if (min_y < 0) min_y = 0;
        if (max_x >= w) max_x = w - 1;
        if (max_y >= h) max_y = h - 1;

        for (y = min_y; y <= max_y; y++) {
            for (x = min_x; x <= max_x; x++) {
                double px = (double)(x - x0);
                double py = (double)(y - y0);
                double t = (len2 > 1e-12) ? ((px * vx + py * vy) / len2) : 0.0;
                double dx, dy, dist, cov;
                if (t < 0.0) t = 0.0; else if (t > 1.0) t = 1.0;
                dx = px - t * vx;
                dy = py - t * vy;
                dist = sqrt(dx * dx + dy * dy);
                if (antialiased) cov = fi_d_clamp01(half_t + 0.5 - dist);
                else cov = (dist <= half_t) ? 1.0 : 0.0;
                if (cov > 0.0) fi_draw_plot(dib, w, h, bpp, x, y, color, cov);
            }
        }
    }
    return 1;
}

/* =========================================================================
 * Rectangle
 * ========================================================================= */

int freeimg_draw_rect(freeimg_bitmap *dib,
                      int left, int top, int right, int bottom,
                      const freeimg_rgbquad *color,
                      int thickness, int filled) {
    int w, h, bpp, y, x;
    if (!fi_draw_check(dib, color, &w, &h, &bpp)) return 0;
    if (left > right) { int t = left; left = right; right = t; }
    if (top > bottom) { int t = top; top = bottom; bottom = t; }
    if (right <= 0 || bottom <= 0 || left >= w || top >= h) return 1;

    if (filled) {
        int x0 = (left < 0) ? 0 : left;
        int y0 = (top < 0) ? 0 : top;
        int x1 = (right > w) ? w : right;
        int y1 = (bottom > h) ? h : bottom;
        for (y = y0; y < y1; y++) {
            for (x = x0; x < x1; x++) {
                fi_draw_plot(dib, w, h, bpp, x, y, color, 1.0);
            }
        }
        return 1;
    }

    if (thickness < 1) thickness = 1;
    {
        int x0 = (left < 0) ? 0 : left;
        int y0 = (top < 0) ? 0 : top;
        int x1 = (right > w) ? w : right;
        int y1 = (bottom > h) ? h : bottom;
        for (y = y0; y < y1; y++) {
            for (x = x0; x < x1; x++) {
                if (x < left + thickness || x >= right - thickness ||
                    y < top + thickness || y >= bottom - thickness) {
                    fi_draw_plot(dib, w, h, bpp, x, y, color, 1.0);
                }
            }
        }
    }
    return 1;
}

/* =========================================================================
 * Circle & Ellipse (Anti-Aliased SDF Coverage)
 * ========================================================================= */

int freeimg_draw_circle(freeimg_bitmap *dib,
                        int cx, int cy, int radius,
                        const freeimg_rgbquad *color,
                        int thickness, int filled, int antialiased) {
    int w, h, bpp, pad, min_x, max_x, min_y, max_y, y, x;
    double half_t;
    if (!fi_draw_check(dib, color, &w, &h, &bpp) || radius <= 0) return 0;
    if (thickness < 1) thickness = 1;
    half_t = 0.5 * (double)thickness;
    pad = radius + (filled ? 2 : ((int)ceil(half_t) + 2));

    min_x = cx - pad; if (min_x < 0) min_x = 0;
    max_x = cx + pad; if (max_x >= w) max_x = w - 1;
    min_y = cy - pad; if (min_y < 0) min_y = 0;
    max_y = cy + pad; if (max_y >= h) max_y = h - 1;

    for (y = min_y; y <= max_y; y++) {
        double dy = (double)(y - cy);
        for (x = min_x; x <= max_x; x++) {
            double dx = (double)(x - cx);
            double d = sqrt(dx * dx + dy * dy) - (double)radius;
            double cov;
            if (filled) {
                cov = antialiased ? fi_d_clamp01(0.5 - d) : ((d <= 0.0) ? 1.0 : 0.0);
            } else {
                double ad = fabs(d);
                cov = antialiased ? fi_d_clamp01(half_t + 0.5 - ad) : ((ad <= half_t) ? 1.0 : 0.0);
            }
            if (cov > 0.0) fi_draw_plot(dib, w, h, bpp, x, y, color, cov);
        }
    }
    return 1;
}

int freeimg_draw_ellipse(freeimg_bitmap *dib,
                         int cx, int cy, int rx, int ry,
                         const freeimg_rgbquad *color,
                         int thickness, int filled, int antialiased) {
    int w, h, bpp, pad_x, pad_y, min_x, max_x, min_y, max_y, y, x;
    double half_t, inv_rx2, inv_ry2;
    if (!fi_draw_check(dib, color, &w, &h, &bpp) || rx <= 0 || ry <= 0) return 0;
    if (rx == ry) return freeimg_draw_circle(dib, cx, cy, rx, color, thickness, filled, antialiased);

    if (thickness < 1) thickness = 1;
    half_t = 0.5 * (double)thickness;
    pad_x = rx + (filled ? 2 : ((int)ceil(half_t) + 2));
    pad_y = ry + (filled ? 2 : ((int)ceil(half_t) + 2));
    inv_rx2 = 1.0 / ((double)rx * (double)rx);
    inv_ry2 = 1.0 / ((double)ry * (double)ry);

    min_x = cx - pad_x; if (min_x < 0) min_x = 0;
    max_x = cx + pad_x; if (max_x >= w) max_x = w - 1;
    min_y = cy - pad_y; if (min_y < 0) min_y = 0;
    max_y = cy + pad_y; if (max_y >= h) max_y = h - 1;

    for (y = min_y; y <= max_y; y++) {
        double dy = (double)(y - cy);
        for (x = min_x; x <= max_x; x++) {
            double dx = (double)(x - cx);
            double f = dx * dx * inv_rx2 + dy * dy * inv_ry2 - 1.0;
            double gx = 2.0 * dx * inv_rx2;
            double gy = 2.0 * dy * inv_ry2;
            double gnorm = sqrt(gx * gx + gy * gy);
            double d = (gnorm > 1e-8) ? (f / gnorm) : ((f <= 0.0) ? -(double)((rx < ry) ? rx : ry) : 1e6);
            double cov;
            if (filled) {
                cov = antialiased ? fi_d_clamp01(0.5 - d) : ((f <= 0.0) ? 1.0 : 0.0);
            } else {
                double ad = fabs(d);
                cov = antialiased ? fi_d_clamp01(half_t + 0.5 - ad) : ((ad <= half_t) ? 1.0 : 0.0);
            }
            if (cov > 0.0) fi_draw_plot(dib, w, h, bpp, x, y, color, cov);
        }
    }
    return 1;
}

/* =========================================================================
 * Non-Recursive Scanline Span-Queue Flood Fill (fi_bitset Visited Mask)
 * ========================================================================= */

typedef struct fi_span {
    int y;
    int xl;
    int xr;
} fi_span;

static int fi_match_seed(const fi_u8 *row, int x, int bpp, const fi_u8 seed[4], int tol) {
    if (bpp == 8) {
        return abs((int)row[x] - (int)seed[0]) <= tol;
    } else if (bpp == 24) {
        const fi_u8 *p = row + x * 3;
        return abs((int)p[FREEIMG_RGBA_RED] - (int)seed[FREEIMG_RGBA_RED]) <= tol &&
               abs((int)p[FREEIMG_RGBA_GREEN] - (int)seed[FREEIMG_RGBA_GREEN]) <= tol &&
               abs((int)p[FREEIMG_RGBA_BLUE] - (int)seed[FREEIMG_RGBA_BLUE]) <= tol;
    } else {
        const fi_u8 *p = row + x * 4;
        return abs((int)p[FREEIMG_RGBA_RED] - (int)seed[FREEIMG_RGBA_RED]) <= tol &&
               abs((int)p[FREEIMG_RGBA_GREEN] - (int)seed[FREEIMG_RGBA_GREEN]) <= tol &&
               abs((int)p[FREEIMG_RGBA_BLUE] - (int)seed[FREEIMG_RGBA_BLUE]) <= tol &&
               abs((int)p[FREEIMG_RGBA_ALPHA] - (int)seed[FREEIMG_RGBA_ALPHA]) <= tol;
    }
}

static void fi_write_fill(fi_u8 *row, int x, int bpp, const fi_u8 fill[4]) {
    if (bpp == 8) {
        row[x] = fill[0];
    } else if (bpp == 24) {
        fi_u8 *p = row + x * 3;
        p[FREEIMG_RGBA_RED]   = fill[FREEIMG_RGBA_RED];
        p[FREEIMG_RGBA_GREEN] = fill[FREEIMG_RGBA_GREEN];
        p[FREEIMG_RGBA_BLUE]  = fill[FREEIMG_RGBA_BLUE];
    } else {
        fi_u8 *p = row + x * 4;
        p[FREEIMG_RGBA_RED]   = fill[FREEIMG_RGBA_RED];
        p[FREEIMG_RGBA_GREEN] = fill[FREEIMG_RGBA_GREEN];
        p[FREEIMG_RGBA_BLUE]  = fill[FREEIMG_RGBA_BLUE];
        p[FREEIMG_RGBA_ALPHA] = fill[FREEIMG_RGBA_ALPHA];
    }
}

static int fi_push_span(fi_span **stk, size_t *top, size_t *cap, int y, int xl, int xr) {
    if (*top >= *cap) {
        size_t ncap = (*cap == 0) ? 256 : (*cap * 2);
        fi_span *ns = (fi_span *)g_freeimg_alloc.realloc_fn(*stk, ncap * sizeof(fi_span));
        if (!ns) return 0;
        *stk = ns;
        *cap = ncap;
    }
    (*stk)[*top].y = y;
    (*stk)[*top].xl = xl;
    (*stk)[*top].xr = xr;
    (*top)++;
    return 1;
}

int freeimg_flood_fill(freeimg_bitmap *dib,
                       int seed_x, int seed_y,
                       const freeimg_rgbquad *fill_color,
                       int tolerance) {
    int w, h, bpp, filled = 0;
    fi_u8 seed[4], fill[4];
    fi_u8 *srow;
    fi_bitset visited;
    fi_span *stk = NULL;
    size_t top = 0, cap = 0;

    if (!fi_draw_check(dib, fill_color, &w, &h, &bpp)) return 0;
    if (seed_x < 0 || seed_x >= w || seed_y < 0 || seed_y >= h) return 0;
    if (tolerance < 0) tolerance = 0;

    memset(seed, 0, sizeof(seed));
    memset(fill, 0, sizeof(fill));
    srow = freeimg_get_scanline(dib, (unsigned)(h - 1 - seed_y));
    if (bpp == 8) {
        seed[0] = srow[seed_x];
        fill[0] = (fi_u8)((77U * (unsigned)fill_color->red + 150U * (unsigned)fill_color->green +
                           29U * (unsigned)fill_color->blue + 128U) >> 8);
    } else if (bpp == 24) {
        memcpy(seed, srow + seed_x * 3, 3);
        fill[FREEIMG_RGBA_RED]   = fill_color->red;
        fill[FREEIMG_RGBA_GREEN] = fill_color->green;
        fill[FREEIMG_RGBA_BLUE]  = fill_color->blue;
    } else {
        memcpy(seed, srow + seed_x * 4, 4);
        fill[FREEIMG_RGBA_RED]   = fill_color->red;
        fill[FREEIMG_RGBA_GREEN] = fill_color->green;
        fill[FREEIMG_RGBA_BLUE]  = fill_color->blue;
        fill[FREEIMG_RGBA_ALPHA] = fill_color->reserved;
    }

    fi_bitset_init_stack(&visited, (size_t)w * (size_t)h);
    if (visited.words == NULL) return 0;
    if (!fi_push_span(&stk, &top, &cap, seed_y, seed_x, seed_x)) {
        fi_bitset_destroy_stack(&visited);
        return 0;
    }

    while (top > 0) {
        fi_span sp = stk[--top];
        int y = sp.y;
        int x = sp.xl;
        fi_u8 *row = freeimg_get_scanline(dib, (unsigned)(h - 1 - y));
        size_t row_off = (size_t)y * (size_t)w;

        while (x <= sp.xr) {
            int xl, xr, k, ny;
            while (x <= sp.xr &&
                   (fi_bitset_test(&visited, row_off + (size_t)x) ||
                    !fi_match_seed(row, x, bpp, seed, tolerance))) {
                x++;
            }
            if (x > sp.xr) break;

            xl = x;
            while (xl > 0 &&
                   !fi_bitset_test(&visited, row_off + (size_t)(xl - 1)) &&
                   fi_match_seed(row, xl - 1, bpp, seed, tolerance)) {
                xl--;
            }
            xr = x;
            while (xr + 1 < w &&
                   !fi_bitset_test(&visited, row_off + (size_t)(xr + 1)) &&
                   fi_match_seed(row, xr + 1, bpp, seed, tolerance)) {
                xr++;
            }

            for (k = xl; k <= xr; k++) {
                fi_bitset_set_grow(&visited, row_off + (size_t)k);
                fi_write_fill(row, k, bpp, fill);
                filled++;
            }

            for (ny = y - 1; ny <= y + 1; ny += 2) {
                if (ny >= 0 && ny < h) {
                    if (!fi_push_span(&stk, &top, &cap, ny, xl, xr)) {
                        top = 0;
                        break;
                    }
                }
            }
            x = xr + 1;
        }
    }

    g_freeimg_alloc.free_fn(stk);
    fi_bitset_destroy_stack(&visited);
    return filled;
}
