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
 * @file freeimg_transform.c
 * @brief Strict ANSI C89 parallel implementation of 2D affine & projective
 *        perspective warps, O(1) monotone-deque morphological operators,
 *        Otsu & integral-image adaptive thresholding, PSNR, SSIM, and 64-bit
 *        perceptual hashing (aHash, dHash, 2D-DCT pHash).
 */

#include "freeimg_transform.h"
#include "freeimg_bitmap.h"
#include "freeimg_metadata.h"
#include "freeimg_alloc.h"
#include "freeimg_thread.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef FI_PI
#  define FI_PI 3.14159265358979323846
#endif

static fi_u8 fi_t_clamp_u8(double v) {
    if (v <= 0.0) return 0U;
    if (v >= 255.0) return 255U;
    return (fi_u8)(v + 0.5);
}

static int fi_t_clamp_int(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void fi_t_copy_meta_and_palette(freeimg_bitmap *dst, const freeimg_bitmap *src) {
    freeimg_icc_profile *icc;
    if (!dst || !src) return;
    freeimg_clone_metadata(dst, src);
    icc = freeimg_get_icc_profile((freeimg_bitmap *)src);
    if (icc && icc->data && icc->size > 0) {
        freeimg_create_icc_profile(dst, icc->data, icc->size);
    }
    if (freeimg_get_image_type(src) == FREEIMG_TYPE_BITMAP &&
        freeimg_get_bpp(src) == 8 && freeimg_get_bpp(dst) == 8) {
        const freeimg_rgbquad *sp = freeimg_get_palette((freeimg_bitmap *)src);
        freeimg_rgbquad *dp = freeimg_get_palette(dst);
        if (sp && dp) memcpy(dp, sp, 256 * sizeof(freeimg_rgbquad));
    }
}

static void fi_t_init_mono_palette(freeimg_bitmap *dib) {
    freeimg_rgbquad *pal = freeimg_get_palette(dib);
    if (!pal) return;
    pal[0].red = 0; pal[0].green = 0; pal[0].blue = 0; pal[0].reserved = 0;
    pal[1].red = 255; pal[1].green = 255; pal[1].blue = 255; pal[1].reserved = 0;
}

static fi_u8 *fi_t_extract_luma(const freeimg_bitmap *dib, int *out_w, int *out_h) {
    int w, h, bpp, y, x;
    fi_u8 *lum;
    if (!dib || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return NULL;
    w = (int)freeimg_get_width(dib);
    h = (int)freeimg_get_height(dib);
    bpp = (int)freeimg_get_bpp(dib);
    if (w <= 0 || h <= 0 || (bpp != 8 && bpp != 24 && bpp != 32)) return NULL;

    lum = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)w * (size_t)h);
    if (!lum) return NULL;

    for (y = 0; y < h; y++) {
        const fi_u8 *row = freeimg_get_scanline((freeimg_bitmap *)dib, (unsigned)(h - 1 - y));
        fi_u8 *dst = lum + (size_t)y * (size_t)w;
        if (bpp == 8) {
            const freeimg_rgbquad *pal = freeimg_get_palette((freeimg_bitmap *)dib);
            if (pal) {
                for (x = 0; x < w; x++) {
                    const freeimg_rgbquad *c = &pal[row[x]];
                    dst[x] = (fi_u8)((77U * (unsigned)c->red + 150U * (unsigned)c->green +
                                      29U * (unsigned)c->blue + 128U) >> 8);
                }
            } else {
                memcpy(dst, row, (size_t)w);
            }
        } else {
            int step = bpp / 8;
            for (x = 0; x < w; x++) {
                const fi_u8 *p = row + x * step;
                dst[x] = (fi_u8)((77U * (unsigned)p[FREEIMG_RGBA_RED] +
                                  150U * (unsigned)p[FREEIMG_RGBA_GREEN] +
                                  29U * (unsigned)p[FREEIMG_RGBA_BLUE] + 128U) >> 8);
            }
        }
    }
    *out_w = w;
    *out_h = h;
    return lum;
}

/* =========================================================================
 * Affine & Perspective Geometry Warps
 * ========================================================================= */

static double fi_catmull_w(double x) {
    double ax = fabs(x);
    if (ax < 1.0) return 0.5 * (2.0 - 5.0 * ax * ax + 3.0 * ax * ax * ax);
    if (ax < 2.0) return 0.5 * (4.0 - 8.0 * ax + 5.0 * ax * ax - ax * ax * ax);
    return 0.0;
}

static void fi_sample_pixel(const freeimg_bitmap *src, int sw, int sh, int nch,
                            double sx, double sy, freeimg_filter filter,
                            const fi_u8 bk[4], fi_u8 *dst_px) {
    int c;
    if (sx < -0.5 || sy < -0.5 || sx > (double)(sw - 1) + 0.5 || sy > (double)(sh - 1) + 0.5) {
        for (c = 0; c < nch; c++) dst_px[c] = bk[c];
        return;
    }

    if (filter == FREEIMG_FILTER_BOX) {
        int ix = fi_t_clamp_int((int)floor(sx + 0.5), 0, sw - 1);
        int iy = fi_t_clamp_int((int)floor(sy + 0.5), 0, sh - 1);
        const fi_u8 *row = freeimg_get_scanline((freeimg_bitmap *)src, (unsigned)(sh - 1 - iy));
        for (c = 0; c < nch; c++) dst_px[c] = row[ix * nch + c];
    } else if (filter == FREEIMG_FILTER_BILINEAR) {
        int x0 = (int)floor(sx);
        int y0 = (int)floor(sy);
        double fx = sx - (double)x0;
        double fy = sy - (double)y0;
        int cx0 = fi_t_clamp_int(x0, 0, sw - 1);
        int cx1 = fi_t_clamp_int(x0 + 1, 0, sw - 1);
        int cy0 = fi_t_clamp_int(y0, 0, sh - 1);
        int cy1 = fi_t_clamp_int(y0 + 1, 0, sh - 1);
        const fi_u8 *r0 = freeimg_get_scanline((freeimg_bitmap *)src, (unsigned)(sh - 1 - cy0));
        const fi_u8 *r1 = freeimg_get_scanline((freeimg_bitmap *)src, (unsigned)(sh - 1 - cy1));
        for (c = 0; c < nch; c++) {
            double v00 = (double)r0[cx0 * nch + c];
            double v10 = (double)r0[cx1 * nch + c];
            double v01 = (double)r1[cx0 * nch + c];
            double v11 = (double)r1[cx1 * nch + c];
            double v = (1.0 - fy) * ((1.0 - fx) * v00 + fx * v10) +
                       fy * ((1.0 - fx) * v01 + fx * v11);
            dst_px[c] = fi_t_clamp_u8(v);
        }
    } else {
        /* Bicubic (Catmull-Rom 4x4) */
        int x0 = (int)floor(sx);
        int y0 = (int)floor(sy);
        double fx = sx - (double)x0;
        double fy = sy - (double)y0;
        double wx[4], wy[4];
        double acc[4];
        int j, i;
        acc[0] = acc[1] = acc[2] = acc[3] = 0.0;
        for (i = 0; i < 4; i++) {
            wx[i] = fi_catmull_w(fx - (double)(i - 1));
            wy[i] = fi_catmull_w(fy - (double)(i - 1));
        }
        for (j = 0; j < 4; j++) {
            int cy = fi_t_clamp_int(y0 + j - 1, 0, sh - 1);
            const fi_u8 *row = freeimg_get_scanline((freeimg_bitmap *)src, (unsigned)(sh - 1 - cy));
            for (i = 0; i < 4; i++) {
                int cx = fi_t_clamp_int(x0 + i - 1, 0, sw - 1);
                double wgt = wy[j] * wx[i];
                const fi_u8 *sp = row + cx * nch;
                for (c = 0; c < nch; c++) acc[c] += (double)sp[c] * wgt;
            }
        }
        for (c = 0; c < nch; c++) dst_px[c] = fi_t_clamp_u8(acc[c]);
    }
}

typedef struct fi_warp_ctx {
    const freeimg_bitmap *src;
    freeimg_bitmap       *dst;
    int                   sw, sh, dw, dh, nch;
    int                   is_persp;
    double                inv[9];
    freeimg_filter        filter;
    fi_u8                 bk[4];
} fi_warp_ctx;

static void fi_warp_worker(size_t start, size_t end, void *uctx) {
    const fi_warp_ctx *ctx = (const fi_warp_ctx *)uctx;
    const double *inv = ctx->inv;
    size_t y;
    int x;

    for (y = start; y < end; y++) {
        fi_u8 *drow = freeimg_get_scanline(ctx->dst, (unsigned)(ctx->dh - 1 - (int)y));
        double yd = (double)y;
        for (x = 0; x < ctx->dw; x++) {
            double xd = (double)x;
            double sx, sy;
            if (!ctx->is_persp) {
                sx = inv[0] * xd + inv[1] * yd + inv[2];
                sy = inv[3] * xd + inv[4] * yd + inv[5];
                fi_sample_pixel(ctx->src, ctx->sw, ctx->sh, ctx->nch, sx, sy, ctx->filter,
                                ctx->bk, drow + x * ctx->nch);
            } else {
                double den = inv[6] * xd + inv[7] * yd + inv[8];
                if (fabs(den) < 1e-12) {
                    int c;
                    for (c = 0; c < ctx->nch; c++) drow[x * ctx->nch + c] = ctx->bk[c];
                } else {
                    sx = (inv[0] * xd + inv[1] * yd + inv[2]) / den;
                    sy = (inv[3] * xd + inv[4] * yd + inv[5]) / den;
                    fi_sample_pixel(ctx->src, ctx->sw, ctx->sh, ctx->nch, sx, sy, ctx->filter,
                                    ctx->bk, drow + x * ctx->nch);
                }
            }
        }
    }
}

static void fi_fill_bk(const void *bkcolor, int bpp, fi_u8 bk[4]) {
    memset(bk, 0, 4);
    if (!bkcolor) return;
    if (bpp == 8) {
        bk[0] = *(const fi_u8 *)bkcolor;
    } else {
        const freeimg_rgbquad *q = (const freeimg_rgbquad *)bkcolor;
        bk[FREEIMG_RGBA_RED]   = q->red;
        bk[FREEIMG_RGBA_GREEN] = q->green;
        bk[FREEIMG_RGBA_BLUE]  = q->blue;
        bk[FREEIMG_RGBA_ALPHA] = q->reserved;
    }
}

freeimg_bitmap *freeimg_affine_transform(freeimg_bitmap *dib,
                                         const double m[6],
                                         int dst_w, int dst_h,
                                         freeimg_filter filter,
                                         const void *bkcolor) {
    fi_warp_ctx ctx;
    freeimg_bitmap *out;
    double det;
    int bpp;

    if (!dib || !m || dst_w <= 0 || dst_h <= 0) return NULL;
    if (freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return NULL;
    bpp = (int)freeimg_get_bpp(dib);
    if (bpp != 8 && bpp != 24 && bpp != 32) return NULL;

    det = m[0] * m[4] - m[1] * m[3];
    if (fabs(det) < 1e-12) return NULL;

    out = freeimg_allocate(dst_w, dst_h, bpp, 0, 0, 0);
    if (!out) return NULL;

    memset(&ctx, 0, sizeof(ctx));
    ctx.src = dib; ctx.dst = out;
    ctx.sw = (int)freeimg_get_width(dib);
    ctx.sh = (int)freeimg_get_height(dib);
    ctx.dw = dst_w; ctx.dh = dst_h;
    ctx.nch = bpp / 8;
    ctx.is_persp = 0;
    ctx.filter = filter;
    fi_fill_bk(bkcolor, bpp, ctx.bk);

    ctx.inv[0] =  m[4] / det;
    ctx.inv[1] = -m[1] / det;
    ctx.inv[2] = (m[1] * m[5] - m[4] * m[2]) / det;
    ctx.inv[3] = -m[3] / det;
    ctx.inv[4] =  m[0] / det;
    ctx.inv[5] = (m[3] * m[2] - m[0] * m[5]) / det;

    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)dst_h, 32, fi_warp_worker, &ctx);
    fi_t_copy_meta_and_palette(out, dib);
    return out;
}

freeimg_bitmap *freeimg_perspective_transform(freeimg_bitmap *dib,
                                              const double h[9],
                                              int dst_w, int dst_h,
                                              freeimg_filter filter,
                                              const void *bkcolor) {
    fi_warp_ctx ctx;
    freeimg_bitmap *out;
    double det;
    int bpp;

    if (!dib || !h || dst_w <= 0 || dst_h <= 0) return NULL;
    if (freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return NULL;
    bpp = (int)freeimg_get_bpp(dib);
    if (bpp != 8 && bpp != 24 && bpp != 32) return NULL;

    det = h[0] * (h[4] * h[8] - h[5] * h[7])
        - h[1] * (h[3] * h[8] - h[5] * h[6])
        + h[2] * (h[3] * h[7] - h[4] * h[6]);
    if (fabs(det) < 1e-12) return NULL;

    out = freeimg_allocate(dst_w, dst_h, bpp, 0, 0, 0);
    if (!out) return NULL;

    memset(&ctx, 0, sizeof(ctx));
    ctx.src = dib; ctx.dst = out;
    ctx.sw = (int)freeimg_get_width(dib);
    ctx.sh = (int)freeimg_get_height(dib);
    ctx.dw = dst_w; ctx.dh = dst_h;
    ctx.nch = bpp / 8;
    ctx.is_persp = 1;
    ctx.filter = filter;
    fi_fill_bk(bkcolor, bpp, ctx.bk);

    ctx.inv[0] =  (h[4] * h[8] - h[5] * h[7]) / det;
    ctx.inv[1] = -(h[1] * h[8] - h[2] * h[7]) / det;
    ctx.inv[2] =  (h[1] * h[5] - h[2] * h[4]) / det;
    ctx.inv[3] = -(h[3] * h[8] - h[5] * h[6]) / det;
    ctx.inv[4] =  (h[0] * h[8] - h[2] * h[6]) / det;
    ctx.inv[5] = -(h[0] * h[5] - h[2] * h[3]) / det;
    ctx.inv[6] =  (h[3] * h[7] - h[4] * h[6]) / det;
    ctx.inv[7] = -(h[0] * h[7] - h[1] * h[6]) / det;
    ctx.inv[8] =  (h[0] * h[4] - h[1] * h[3]) / det;

    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)dst_h, 32, fi_warp_worker, &ctx);
    fi_t_copy_meta_and_palette(out, dib);
    return out;
}

/* =========================================================================
 * O(1)-Per-Pixel Separable Monotone-Deque Morphology
 * ========================================================================= */

typedef struct fi_morph_ctx {
    const fi_u8 *src;
    fi_u8       *dst;
    int          w, h, nch, rad, is_dilate;
} fi_morph_ctx;

/* 1D sliding-window min/max over len samples with stride `step` using monotone deque */
static void fi_morph_1d(const fi_u8 *src, fi_u8 *dst, int len, int step, int rad, int is_dilate,
                        int *dq_idx, fi_u8 *dq_val) {
    int head = 0, tail = 0;
    int i, in_pos, win_lo;
    /* Pre-fill window for center = 0 (covers indices [-rad..rad] clamped to [0..len-1]) */
    for (i = 0; i <= rad; i++) {
        int sx = fi_t_clamp_int(i, 0, len - 1);
        fi_u8 v = src[sx * step];
        if (is_dilate) {
            while (tail > head && dq_val[tail - 1] <= v) tail--;
        } else {
            while (tail > head && dq_val[tail - 1] >= v) tail--;
        }
        dq_idx[tail] = i;
        dq_val[tail] = v;
        tail++;
    }
    for (i = 0; i < len; i++) {
        win_lo = i - rad;
        while (head < tail && dq_idx[head] < win_lo) head++;
        dst[i * step] = dq_val[head];

        in_pos = i + rad + 1;
        if (i + 1 < len) {
            int sx = fi_t_clamp_int(in_pos, 0, len - 1);
            fi_u8 v = src[sx * step];
            if (is_dilate) {
                while (tail > head && dq_val[tail - 1] <= v) tail--;
            } else {
                while (tail > head && dq_val[tail - 1] >= v) tail--;
            }
            dq_idx[tail] = in_pos;
            dq_val[tail] = v;
            tail++;
        }
    }
}

static void fi_morph_h_worker(size_t start, size_t end, void *uctx) {
    const fi_morph_ctx *ctx = (const fi_morph_ctx *)uctx;
    int w = ctx->w, nch = ctx->nch, rad = ctx->rad;
    int col_ch = (nch == 4) ? 3 : nch;
    int cap = w + rad + 4;
    int *dq_idx = (int *)g_freeimg_alloc.malloc_fn((size_t)cap * sizeof(int));
    fi_u8 *dq_val = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)cap);
    size_t row_bytes = (size_t)w * (size_t)nch;
    size_t y;
    int c, x;

    if (!dq_idx || !dq_val) {
        g_freeimg_alloc.free_fn(dq_idx);
        g_freeimg_alloc.free_fn(dq_val);
        return;
    }
    for (y = start; y < end; y++) {
        const fi_u8 *sr = ctx->src + y * row_bytes;
        fi_u8 *dr = ctx->dst + y * row_bytes;
        for (c = 0; c < col_ch; c++) {
            fi_morph_1d(sr + c, dr + c, w, nch, rad, ctx->is_dilate, dq_idx, dq_val);
        }
        if (nch == 4) {
            for (x = 0; x < w; x++) dr[x * 4 + FREEIMG_RGBA_ALPHA] = sr[x * 4 + FREEIMG_RGBA_ALPHA];
        }
    }
    g_freeimg_alloc.free_fn(dq_idx);
    g_freeimg_alloc.free_fn(dq_val);
}

static void fi_morph_v_worker(size_t start, size_t end, void *uctx) {
    const fi_morph_ctx *ctx = (const fi_morph_ctx *)uctx;
    int w = ctx->w, h = ctx->h, nch = ctx->nch, rad = ctx->rad;
    int col_ch = (nch == 4) ? 3 : nch;
    int row_stride = w * nch;
    int cap = h + rad + 4;
    int *dq_idx = (int *)g_freeimg_alloc.malloc_fn((size_t)cap * sizeof(int));
    fi_u8 *dq_val = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)cap);
    size_t x;
    int c, y;

    if (!dq_idx || !dq_val) {
        g_freeimg_alloc.free_fn(dq_idx);
        g_freeimg_alloc.free_fn(dq_val);
        return;
    }
    for (x = start; x < end; x++) {
        size_t off = x * (size_t)nch;
        for (c = 0; c < col_ch; c++) {
            fi_morph_1d(ctx->src + off + (size_t)c, ctx->dst + off + (size_t)c,
                        h, row_stride, rad, ctx->is_dilate, dq_idx, dq_val);
        }
        if (nch == 4) {
            for (y = 0; y < h; y++) {
                ctx->dst[(size_t)y * (size_t)row_stride + off + FREEIMG_RGBA_ALPHA] =
                    ctx->src[(size_t)y * (size_t)row_stride + off + FREEIMG_RGBA_ALPHA];
            }
        }
    }
    g_freeimg_alloc.free_fn(dq_idx);
    g_freeimg_alloc.free_fn(dq_val);
}

static freeimg_bitmap *fi_morph_pass(freeimg_bitmap *dib, int radius, int is_dilate) {
    int w, h, bpp, nch, y;
    fi_u8 *buf_a, *buf_b;
    fi_morph_ctx ctx;
    freeimg_bitmap *out;

    w = (int)freeimg_get_width(dib);
    h = (int)freeimg_get_height(dib);
    bpp = (int)freeimg_get_bpp(dib);
    nch = bpp / 8;

    buf_a = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)w * (size_t)h * (size_t)nch);
    buf_b = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)w * (size_t)h * (size_t)nch);
    if (!buf_a || !buf_b) {
        g_freeimg_alloc.free_fn(buf_a);
        g_freeimg_alloc.free_fn(buf_b);
        return NULL;
    }
    for (y = 0; y < h; y++) {
        memcpy(buf_a + (size_t)y * (size_t)w * (size_t)nch,
               freeimg_get_scanline(dib, (unsigned)y), (size_t)w * (size_t)nch);
    }

    ctx.w = w; ctx.h = h; ctx.nch = nch; ctx.rad = radius; ctx.is_dilate = is_dilate;
    ctx.src = buf_a; ctx.dst = buf_b;
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)h, 32, fi_morph_h_worker, &ctx);

    ctx.src = buf_b; ctx.dst = buf_a;
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)w, 32, fi_morph_v_worker, &ctx);

    out = freeimg_allocate(w, h, bpp, 0, 0, 0);
    if (out) {
        for (y = 0; y < h; y++) {
            memcpy(freeimg_get_scanline(out, (unsigned)y),
                   buf_a + (size_t)y * (size_t)w * (size_t)nch, (size_t)w * (size_t)nch);
        }
        fi_t_copy_meta_and_palette(out, dib);
    }
    g_freeimg_alloc.free_fn(buf_a);
    g_freeimg_alloc.free_fn(buf_b);
    return out;
}

freeimg_bitmap *freeimg_morph(freeimg_bitmap *dib, freeimg_morph_op op, int radius) {
    int bpp;
    if (!dib || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return NULL;
    bpp = (int)freeimg_get_bpp(dib);
    if (bpp != 8 && bpp != 24 && bpp != 32) return NULL;
    if (radius <= 0) return freeimg_clone(dib);

    switch (op) {
        case FREEIMG_MORPH_ERODE:
            return fi_morph_pass(dib, radius, 0);
        case FREEIMG_MORPH_DILATE:
            return fi_morph_pass(dib, radius, 1);
        case FREEIMG_MORPH_OPEN: {
            freeimg_bitmap *tmp = fi_morph_pass(dib, radius, 0);
            freeimg_bitmap *out = tmp ? fi_morph_pass(tmp, radius, 1) : NULL;
            if (tmp) freeimg_unload(tmp);
            return out;
        }
        case FREEIMG_MORPH_CLOSE: {
            freeimg_bitmap *tmp = fi_morph_pass(dib, radius, 1);
            freeimg_bitmap *out = tmp ? fi_morph_pass(tmp, radius, 0) : NULL;
            if (tmp) freeimg_unload(tmp);
            return out;
        }
        case FREEIMG_MORPH_GRADIENT: {
            freeimg_bitmap *dil = fi_morph_pass(dib, radius, 1);
            freeimg_bitmap *ero = dil ? fi_morph_pass(dib, radius, 0) : NULL;
            int w = (int)freeimg_get_width(dib);
            int h = (int)freeimg_get_height(dib);
            int nch = bpp / 8;
            int col_ch = (nch == 4) ? 3 : nch;
            int y, x, c;
            if (!dil || !ero) {
                if (dil) freeimg_unload(dil);
                if (ero) freeimg_unload(ero);
                return NULL;
            }
            for (y = 0; y < h; y++) {
                fi_u8 *dr = freeimg_get_scanline(dil, (unsigned)y);
                const fi_u8 *er = freeimg_get_scanline(ero, (unsigned)y);
                for (x = 0; x < w; x++) {
                    for (c = 0; c < col_ch; c++) {
                        int d = (int)dr[x * nch + c] - (int)er[x * nch + c];
                        dr[x * nch + c] = (fi_u8)(d > 0 ? d : 0);
                    }
                }
            }
            freeimg_unload(ero);
            return dil;
        }
        default:
            return NULL;
    }
}

/* =========================================================================
 * Otsu & Integral-Image Adaptive Thresholding
 * ========================================================================= */

freeimg_bitmap *freeimg_threshold_otsu(freeimg_bitmap *dib, fi_u8 *out_threshold) {
    int w = 0, h = 0, i, y, x;
    fi_u8 *lum;
    fi_u32 hist[256];
    double total, sum = 0.0, sum_b = 0.0, max_var = -1.0;
    fi_u32 w_b = 0;
    fi_u8 best_t = 128U;
    freeimg_bitmap *out;

    lum = fi_t_extract_luma(dib, &w, &h);
    if (!lum) return NULL;

    memset(hist, 0, sizeof(hist));
    total = (double)w * (double)h;
    for (i = 0; i < w * h; i++) hist[lum[i]]++;
    for (i = 0; i < 256; i++) sum += (double)i * (double)hist[i];

    for (i = 0; i < 256; i++) {
        double w_f, m_b, m_f, var_between;
        w_b += hist[i];
        if (w_b == 0U) continue;
        w_f = total - (double)w_b;
        if (w_f <= 0.0) break;
        sum_b += (double)i * (double)hist[i];
        m_b = sum_b / (double)w_b;
        m_f = (sum - sum_b) / w_f;
        var_between = (double)w_b * w_f * (m_b - m_f) * (m_b - m_f);
        if (var_between > max_var) {
            max_var = var_between;
            best_t = (fi_u8)i;
        }
    }
    if (out_threshold) *out_threshold = best_t;

    out = freeimg_allocate(w, h, 1, 0, 0, 0);
    if (out) {
        fi_t_init_mono_palette(out);
        for (y = 0; y < h; y++) {
            const fi_u8 *lr = lum + (size_t)y * (size_t)w;
            fi_u8 *dr = freeimg_get_scanline(out, (unsigned)(h - 1 - y));
            memset(dr, 0, (size_t)((w + 7) / 8));
            for (x = 0; x < w; x++) {
                if (lr[x] > best_t) {
                    dr[x >> 3] |= (fi_u8)(0x80U >> (x & 7));
                }
            }
        }
    }
    g_freeimg_alloc.free_fn(lum);
    return out;
}

typedef struct fi_adapt_ctx {
    const fi_u8  *lum;
    const fi_u64 *sat;
    freeimg_bitmap *dst;
    int           w, h, half;
    double        c_off;
} fi_adapt_ctx;

static void fi_adapt_worker(size_t start, size_t end, void *uctx) {
    const fi_adapt_ctx *ctx = (const fi_adapt_ctx *)uctx;
    int w = ctx->w, h = ctx->h, half = ctx->half;
    int sw = w + 1;
    size_t y;
    int x;

    for (y = start; y < end; y++) {
        int iy = (int)y;
        int y0 = fi_t_clamp_int(iy - half, 0, h - 1);
        int y1 = fi_t_clamp_int(iy + half, 0, h - 1);
        const fi_u8 *lr = ctx->lum + y * (size_t)w;
        fi_u8 *dr = freeimg_get_scanline(ctx->dst, (unsigned)(h - 1 - iy));
        memset(dr, 0, (size_t)((w + 7) / 8));
        for (x = 0; x < w; x++) {
            int x0 = fi_t_clamp_int(x - half, 0, w - 1);
            int x1 = fi_t_clamp_int(x + half, 0, w - 1);
            fi_u64 sum = ctx->sat[(size_t)(y1 + 1) * (size_t)sw + (size_t)(x1 + 1)]
                       - ctx->sat[(size_t)y0 * (size_t)sw + (size_t)(x1 + 1)]
                       - ctx->sat[(size_t)(y1 + 1) * (size_t)sw + (size_t)x0]
                       + ctx->sat[(size_t)y0 * (size_t)sw + (size_t)x0];
            double area = (double)((x1 - x0 + 1) * (y1 - y0 + 1));
            double mean = (double)sum / area;
            if ((double)lr[x] > mean - ctx->c_off) {
                dr[x >> 3] |= (fi_u8)(0x80U >> (x & 7));
            }
        }
    }
}

freeimg_bitmap *freeimg_threshold_adaptive(freeimg_bitmap *dib, int block_size, double c_offset) {
    int w = 0, h = 0, y, x, sw;
    fi_u8 *lum;
    fi_u64 *sat;
    freeimg_bitmap *out;
    fi_adapt_ctx ctx;

    lum = fi_t_extract_luma(dib, &w, &h);
    if (!lum) return NULL;
    if (block_size < 3) block_size = 3;
    if ((block_size & 1) == 0) block_size++;

    sw = w + 1;
    sat = (fi_u64 *)g_freeimg_alloc.calloc_fn((size_t)(h + 1) * (size_t)sw, sizeof(fi_u64));
    if (!sat) { g_freeimg_alloc.free_fn(lum); return NULL; }

    for (y = 0; y < h; y++) {
        fi_u64 row_acc = 0;
        const fi_u8 *lr = lum + (size_t)y * (size_t)w;
        fi_u64 *prev = sat + (size_t)y * (size_t)sw;
        fi_u64 *cur  = sat + (size_t)(y + 1) * (size_t)sw;
        for (x = 0; x < w; x++) {
            row_acc += (fi_u64)lr[x];
            cur[x + 1] = prev[x + 1] + row_acc;
        }
    }

    out = freeimg_allocate(w, h, 1, 0, 0, 0);
    if (out) {
        fi_t_init_mono_palette(out);
        ctx.lum = lum; ctx.sat = sat; ctx.dst = out;
        ctx.w = w; ctx.h = h; ctx.half = block_size / 2; ctx.c_off = c_offset;
        freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)h, 64, fi_adapt_worker, &ctx);
    }

    g_freeimg_alloc.free_fn(sat);
    g_freeimg_alloc.free_fn(lum);
    return out;
}

/* =========================================================================
 * Quality Metrics (PSNR, SSIM) & Perceptual Hashing
 * ========================================================================= */

double freeimg_compare_psnr(const freeimg_bitmap *a, const freeimg_bitmap *b) {
    int w, h, bpp, nch, col_ch, y, x, c;
    double sse = 0.0, mse;
    size_t n_samples;

    if (!a || !b) return -1.0;
    if (freeimg_get_image_type(a) != FREEIMG_TYPE_BITMAP ||
        freeimg_get_image_type(b) != FREEIMG_TYPE_BITMAP) return -1.0;
    w = (int)freeimg_get_width(a);
    h = (int)freeimg_get_height(a);
    bpp = (int)freeimg_get_bpp(a);
    if (w != (int)freeimg_get_width(b) || h != (int)freeimg_get_height(b) ||
        bpp != (int)freeimg_get_bpp(b)) return -1.0;
    if (w <= 0 || h <= 0 || (bpp != 8 && bpp != 24 && bpp != 32)) return -1.0;

    nch = bpp / 8;
    col_ch = (nch == 4) ? 3 : nch;
    for (y = 0; y < h; y++) {
        const fi_u8 *ra = freeimg_get_scanline((freeimg_bitmap *)a, (unsigned)y);
        const fi_u8 *rb = freeimg_get_scanline((freeimg_bitmap *)b, (unsigned)y);
        for (x = 0; x < w; x++) {
            for (c = 0; c < col_ch; c++) {
                double d = (double)ra[x * nch + c] - (double)rb[x * nch + c];
                sse += d * d;
            }
        }
    }
    n_samples = (size_t)w * (size_t)h * (size_t)col_ch;
    mse = sse / (double)n_samples;
    if (mse <= 1e-12) return 999.0;
    return 10.0 * log10((255.0 * 255.0) / mse);
}

double freeimg_compare_ssim(const freeimg_bitmap *a, const freeimg_bitmap *b) {
    int wa = 0, ha = 0, wb = 0, hb = 0;
    fi_u8 *la, *lb;
    const double c1 = 6.5025;   /* (0.01 * 255)^2 */
    const double c2 = 58.5225;  /* (0.03 * 255)^2 */
    double ssim_sum = 0.0;
    size_t win_cnt = 0;
    int win, step, y, x, wy, wx;

    la = fi_t_extract_luma(a, &wa, &ha);
    lb = fi_t_extract_luma(b, &wb, &hb);
    if (!la || !lb || wa != wb || ha != hb) {
        g_freeimg_alloc.free_fn(la);
        g_freeimg_alloc.free_fn(lb);
        return -2.0;
    }

    win = (wa < 8 || ha < 8) ? ((wa < ha) ? wa : ha) : 8;
    step = (win >= 8) ? 4 : 1;

    for (y = 0; y + win <= ha; y += step) {
        for (x = 0; x + win <= wa; x += step) {
            double sa = 0.0, sb = 0.0, saa = 0.0, sbb = 0.0, sab = 0.0;
            double n = (double)(win * win);
            double ma, mb, va, vb, cov, num, den;
            for (wy = 0; wy < win; wy++) {
                const fi_u8 *pa = la + (size_t)(y + wy) * (size_t)wa + (size_t)x;
                const fi_u8 *pb = lb + (size_t)(y + wy) * (size_t)wa + (size_t)x;
                for (wx = 0; wx < win; wx++) {
                    double va_p = (double)pa[wx];
                    double vb_p = (double)pb[wx];
                    sa += va_p; sb += vb_p;
                    saa += va_p * va_p; sbb += vb_p * vb_p;
                    sab += va_p * vb_p;
                }
            }
            ma = sa / n;
            mb = sb / n;
            va = saa / n - ma * ma; if (va < 0.0) va = 0.0;
            vb = sbb / n - mb * mb; if (vb < 0.0) vb = 0.0;
            cov = sab / n - ma * mb;
            num = (2.0 * ma * mb + c1) * (2.0 * cov + c2);
            den = (ma * ma + mb * mb + c1) * (va + vb + c2);
            ssim_sum += num / den;
            win_cnt++;
        }
    }

    g_freeimg_alloc.free_fn(la);
    g_freeimg_alloc.free_fn(lb);
    return (win_cnt > 0) ? (ssim_sum / (double)win_cnt) : -2.0;
}

static void fi_downsample_luma(const fi_u8 *lum, int sw, int sh, double *dst, int dw, int dh) {
    int y, x;
    for (y = 0; y < dh; y++) {
        double sy = ((double)y + 0.5) * (double)sh / (double)dh - 0.5;
        int y0 = fi_t_clamp_int((int)floor(sy), 0, sh - 1);
        int y1 = fi_t_clamp_int(y0 + 1, 0, sh - 1);
        double fy = sy - floor(sy);
        if (sy <= 0.0) fy = 0.0; else if (sy >= (double)(sh - 1)) fy = 0.0;
        for (x = 0; x < dw; x++) {
            double sx = ((double)x + 0.5) * (double)sw / (double)dw - 0.5;
            int x0 = fi_t_clamp_int((int)floor(sx), 0, sw - 1);
            int x1 = fi_t_clamp_int(x0 + 1, 0, sw - 1);
            double fx = sx - floor(sx);
            double v00, v10, v01, v11;
            if (sx <= 0.0) fx = 0.0; else if (sx >= (double)(sw - 1)) fx = 0.0;
            v00 = (double)lum[(size_t)y0 * (size_t)sw + (size_t)x0];
            v10 = (double)lum[(size_t)y0 * (size_t)sw + (size_t)x1];
            v01 = (double)lum[(size_t)y1 * (size_t)sw + (size_t)x0];
            v11 = (double)lum[(size_t)y1 * (size_t)sw + (size_t)x1];
            dst[y * dw + x] = (1.0 - fy) * ((1.0 - fx) * v00 + fx * v10) +
                              fy * ((1.0 - fx) * v01 + fx * v11);
        }
    }
}

static int fi_cmp_double(const void *a, const void *b) {
    double da = *(const double *)a;
    double db = *(const double *)b;
    return (da < db) ? -1 : ((da > db) ? 1 : 0);
}

fi_u64 freeimg_perceptual_hash(const freeimg_bitmap *dib, freeimg_phash_algo algo) {
    int w = 0, h = 0;
    fi_u8 *lum = fi_t_extract_luma(dib, &w, &h);
    fi_u64 hash = 0;

    if (!lum) return 0;

    if (algo == FREEIMG_PHASH_AHASH) {
        double small_img[64];
        double mean = 0.0;
        int i;
        fi_downsample_luma(lum, w, h, small_img, 8, 8);
        for (i = 0; i < 64; i++) mean += small_img[i];
        mean /= 64.0;
        for (i = 0; i < 64; i++) {
            if (small_img[i] >= mean) hash |= ((fi_u64)1 << i);
        }
    } else if (algo == FREEIMG_PHASH_DHASH) {
        double small_img[72]; /* 9x8 */
        int y, x, bit = 0;
        fi_downsample_luma(lum, w, h, small_img, 9, 8);
        for (y = 0; y < 8; y++) {
            for (x = 0; x < 8; x++, bit++) {
                if (small_img[y * 9 + x] > small_img[y * 9 + x + 1]) {
                    hash |= ((fi_u64)1 << bit);
                }
            }
        }
    } else {
        /* pHash: 32x32 separable 2D DCT-II -> top-left 8x8 -> median threshold */
        double img32[32 * 32];
        double tmp[32 * 8];
        double dct8[64];
        double sorted[63];
        double cos_tbl[8][32];
        double med;
        int u, v, x, y, i;

        fi_downsample_luma(lum, w, h, img32, 32, 32);
        for (u = 0; u < 8; u++) {
            double alpha = (u == 0) ? sqrt(1.0 / 32.0) : sqrt(2.0 / 32.0);
            for (x = 0; x < 32; x++) {
                cos_tbl[u][x] = alpha * cos(FI_PI * (2.0 * (double)x + 1.0) * (double)u / 64.0);
            }
        }
        /* Row DCT (only first 8 frequencies needed!) */
        for (y = 0; y < 32; y++) {
            for (u = 0; u < 8; u++) {
                double s = 0.0;
                for (x = 0; x < 32; x++) s += img32[y * 32 + x] * cos_tbl[u][x];
                tmp[y * 8 + u] = s;
            }
        }
        /* Column DCT (only first 8 frequencies needed!) */
        for (v = 0; v < 8; v++) {
            for (u = 0; u < 8; u++) {
                double s = 0.0;
                for (y = 0; y < 32; y++) s += tmp[y * 8 + u] * cos_tbl[v][y];
                dct8[v * 8 + u] = s;
            }
        }
        for (i = 1; i < 64; i++) sorted[i - 1] = dct8[i];
        qsort(sorted, 63, sizeof(double), fi_cmp_double);
        med = sorted[31];
        for (i = 0; i < 64; i++) {
            if (dct8[i] > med) hash |= ((fi_u64)1 << i);
        }
    }

    g_freeimg_alloc.free_fn(lum);
    return hash;
}

int freeimg_phash_distance(fi_u64 hash_a, fi_u64 hash_b) {
    fi_u64 x = hash_a ^ hash_b;
    int cnt = 0;
    while (x != 0) {
        x &= (x - 1);
        cnt++;
    }
    return cnt;
}
