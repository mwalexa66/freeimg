/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_toolkit.c
 * @brief Parallelized 2-pass separable rescaler (6 filters), rotation,
 *        flipping, color adjustments/histograms, channel ops, copy/paste,
 *        views, compositing, and canvas enlargement.
 */

#include "freeimg_toolkit.h"
#include "freeimg_bitmap.h"
#include "freeimg_convert.h"
#include "freeimg_alloc.h"
#include "freeimg_thread.h"
#include "core/fi_arena.h"
#include <math.h>
#include <string.h>

#ifndef FI_PI
#  define FI_PI 3.14159265358979323846
#endif

static fi_u8 fi_tk_clamp_u8(double v)
{
    if (v <= 0.0) return 0U;
    if (v >= 255.0) return 255U;
    return (fi_u8)(v + 0.5);
}

static fi_u16 fi_tk_clamp_u16(double v)
{
    if (v <= 0.0) return 0U;
    if (v >= 65535.0) return 65535U;
    return (fi_u16)(v + 0.5);
}

/* =========================================================================
 * Resampling Filter Kernels (Box, Bilinear, Bicubic, BSpline, CatmullRom, Lanczos3)
 * ========================================================================= */
static double fi_filter_radius(freeimg_filter f)
{
    switch (f) {
        case FREEIMG_FILTER_BOX:        return 0.5;
        case FREEIMG_FILTER_BILINEAR:   return 1.0;
        case FREEIMG_FILTER_BICUBIC:    return 2.0;
        case FREEIMG_FILTER_BSPLINE:    return 2.0;
        case FREEIMG_FILTER_CATMULLROM: return 2.0;
        case FREEIMG_FILTER_LANCZOS3:   return 3.0;
        default:                        return 2.0;
    }
}

static double fi_filter_eval(freeimg_filter f, double x)
{
    double ax = fabs(x);
    switch (f) {
        case FREEIMG_FILTER_BOX:
            return (ax <= 0.5) ? 1.0 : 0.0;
        case FREEIMG_FILTER_BILINEAR:
            return (ax < 1.0) ? (1.0 - ax) : 0.0;
        case FREEIMG_FILTER_BICUBIC: {
            /* Mitchell-Netravali B=1/3, C=1/3 */
            double x2 = ax * ax;
            double x3 = x2 * ax;
            if (ax < 1.0) return (7.0 * x3 - 12.0 * x2 + 16.0 / 3.0) / 6.0;
            if (ax < 2.0) return (-7.0 / 3.0 * x3 + 12.0 * x2 - 20.0 * ax + 32.0 / 3.0) / 6.0;
            return 0.0;
        }
        case FREEIMG_FILTER_BSPLINE: {
            double x2 = ax * ax;
            double x3 = x2 * ax;
            if (ax < 1.0) return (0.5 * x3 - x2 + 2.0 / 3.0);
            if (ax < 2.0) {
                double t = 2.0 - ax;
                return (t * t * t) / 6.0;
            }
            return 0.0;
        }
        case FREEIMG_FILTER_CATMULLROM: {
            double x2 = ax * ax;
            double x3 = x2 * ax;
            if (ax < 1.0) return 0.5 * (2.0 - 5.0 * x2 + 3.0 * x3);
            if (ax < 2.0) return 0.5 * (4.0 - 8.0 * ax + 5.0 * x2 - x3);
            return 0.0;
        }
        case FREEIMG_FILTER_LANCZOS3: {
            double px;
            if (ax < 1e-8) return 1.0;
            if (ax >= 3.0) return 0.0;
            px = FI_PI * ax;
            return (sin(px) / px) * (sin(px / 3.0) / (px / 3.0));
        }
        default:
            return (ax < 1.0) ? (1.0 - ax) : 0.0;
    }
}

typedef struct fi_wrow {
    int     left;
    int     count;
    double *weights;
} fi_wrow;

static fi_wrow *fi_build_weights(fi_arena *arena, int dst_len, int src_len, freeimg_filter filter)
{
    double scale = (double)dst_len / (double)src_len;
    double base_rad = fi_filter_radius(filter);
    double width = (scale < 1.0) ? (base_rad / scale) : base_rad;
    double fscale = (scale < 1.0) ? scale : 1.0;
    int max_k = (int)(ceil(width) * 2.0) + 2;
    fi_wrow *rows;
    int i, j;

    rows = (fi_wrow *)fi_arena_calloc(arena, (size_t)dst_len, sizeof(fi_wrow));
    if (rows == NULL) return NULL;

    for (i = 0; i < dst_len; i++) {
        double center = ((double)i + 0.5) / scale - 0.5;
        int left  = (int)floor(center - width);
        int right = (int)ceil(center + width);
        double sum = 0.0;
        int cnt;

        if (left < 0) left = 0;
        if (right >= src_len) right = src_len - 1;
        cnt = right - left + 1;
        if (cnt < 1) { left = 0; right = 0; cnt = 1; }
        if (cnt > max_k) cnt = max_k;

        rows[i].left    = left;
        rows[i].count   = cnt;
        rows[i].weights = (double *)fi_arena_alloc(arena, (size_t)cnt * sizeof(double));
        if (rows[i].weights == NULL) return NULL;

        for (j = 0; j < cnt; j++) {
            double w = fi_filter_eval(filter, ((double)(left + j) - center) * fscale);
            rows[i].weights[j] = w;
            sum += w;
        }
        if (fabs(sum) > 1e-12) {
            double inv = 1.0 / sum;
            for (j = 0; j < cnt; j++) {
                rows[i].weights[j] *= inv;
            }
        } else {
            rows[i].weights[0] = 1.0;
        }
    }
    return rows;
}

typedef struct fi_rescale_ctx {
    const freeimg_bitmap *src;
    freeimg_bitmap       *tmp;
    freeimg_bitmap       *dst;
    const fi_wrow        *wx;
    const fi_wrow        *wy;
    int                   src_w, src_h;
    int                   dst_w, dst_h;
    int                   channels;
    freeimg_type          type;
} fi_rescale_ctx;

static void fi_rescale_horiz_u8(size_t y0, size_t y1, void *uctx)
{
    fi_rescale_ctx *c = (fi_rescale_ctx *)uctx;
    int ch = c->channels;
    size_t y;
    int x, k, p;

    for (y = y0; y < y1; y++) {
        const fi_u8 *srow = freeimg_get_scanline((freeimg_bitmap *)c->src, (int)y);
        fi_u8 *trow = freeimg_get_scanline(c->tmp, (int)y);
        for (x = 0; x < c->dst_w; x++) {
            const fi_wrow *wr = &c->wx[x];
            double acc[4];
            acc[0] = acc[1] = acc[2] = acc[3] = 0.0;
            for (k = 0; k < wr->count; k++) {
                const fi_u8 *sp = srow + (size_t)(wr->left + k) * (size_t)ch;
                double w = wr->weights[k];
                for (p = 0; p < ch; p++) {
                    acc[p] += (double)sp[p] * w;
                }
            }
            for (p = 0; p < ch; p++) {
                trow[(size_t)x * (size_t)ch + (size_t)p] = fi_tk_clamp_u8(acc[p]);
            }
        }
    }
}

static void fi_rescale_vert_u8(size_t y0, size_t y1, void *uctx)
{
    fi_rescale_ctx *c = (fi_rescale_ctx *)uctx;
    int ch = c->channels;
    size_t y;
    int x, k, p;

    for (y = y0; y < y1; y++) {
        const fi_wrow *wr = &c->wy[y];
        fi_u8 *drow = freeimg_get_scanline(c->dst, (int)y);
        for (x = 0; x < c->dst_w; x++) {
            double acc[4];
            size_t xoff = (size_t)x * (size_t)ch;
            acc[0] = acc[1] = acc[2] = acc[3] = 0.0;
            for (k = 0; k < wr->count; k++) {
                const fi_u8 *tp = freeimg_get_scanline(c->tmp, wr->left + k) + xoff;
                double w = wr->weights[k];
                for (p = 0; p < ch; p++) {
                    acc[p] += (double)tp[p] * w;
                }
            }
            for (p = 0; p < ch; p++) {
                drow[xoff + (size_t)p] = fi_tk_clamp_u8(acc[p]);
            }
        }
    }
}

static void fi_rescale_horiz_f32(size_t y0, size_t y1, void *uctx)
{
    fi_rescale_ctx *c = (fi_rescale_ctx *)uctx;
    int ch = c->channels;
    size_t y;
    int x, k, p;
    for (y = y0; y < y1; y++) {
        const float *srow = (const float *)freeimg_get_scanline((freeimg_bitmap *)c->src, (int)y);
        float *trow = (float *)freeimg_get_scanline(c->tmp, (int)y);
        for (x = 0; x < c->dst_w; x++) {
            const fi_wrow *wr = &c->wx[x];
            double acc[4];
            acc[0] = acc[1] = acc[2] = acc[3] = 0.0;
            for (k = 0; k < wr->count; k++) {
                const float *sp = srow + (size_t)(wr->left + k) * (size_t)ch;
                double w = wr->weights[k];
                for (p = 0; p < ch; p++) acc[p] += (double)sp[p] * w;
            }
            for (p = 0; p < ch; p++) trow[(size_t)x * (size_t)ch + (size_t)p] = (float)acc[p];
        }
    }
}

static void fi_rescale_vert_f32(size_t y0, size_t y1, void *uctx)
{
    fi_rescale_ctx *c = (fi_rescale_ctx *)uctx;
    int ch = c->channels;
    size_t y;
    int x, k, p;
    for (y = y0; y < y1; y++) {
        const fi_wrow *wr = &c->wy[y];
        float *drow = (float *)freeimg_get_scanline(c->dst, (int)y);
        for (x = 0; x < c->dst_w; x++) {
            double acc[4];
            size_t xoff = (size_t)x * (size_t)ch;
            acc[0] = acc[1] = acc[2] = acc[3] = 0.0;
            for (k = 0; k < wr->count; k++) {
                const float *tp = (const float *)freeimg_get_scanline(c->tmp, wr->left + k) + xoff;
                double w = wr->weights[k];
                for (p = 0; p < ch; p++) acc[p] += (double)tp[p] * w;
            }
            for (p = 0; p < ch; p++) drow[xoff + (size_t)p] = (float)acc[p];
        }
    }
}

static void fi_rescale_horiz_u16(size_t y0, size_t y1, void *uctx)
{
    fi_rescale_ctx *c = (fi_rescale_ctx *)uctx;
    int ch = c->channels;
    size_t y;
    int x, k, p;
    for (y = y0; y < y1; y++) {
        const fi_u16 *srow = (const fi_u16 *)freeimg_get_scanline((freeimg_bitmap *)c->src, (int)y);
        fi_u16 *trow = (fi_u16 *)freeimg_get_scanline(c->tmp, (int)y);
        for (x = 0; x < c->dst_w; x++) {
            const fi_wrow *wr = &c->wx[x];
            double acc[4];
            acc[0] = acc[1] = acc[2] = acc[3] = 0.0;
            for (k = 0; k < wr->count; k++) {
                const fi_u16 *sp = srow + (size_t)(wr->left + k) * (size_t)ch;
                double w = wr->weights[k];
                for (p = 0; p < ch; p++) acc[p] += (double)sp[p] * w;
            }
            for (p = 0; p < ch; p++) trow[(size_t)x * (size_t)ch + (size_t)p] = fi_tk_clamp_u16(acc[p]);
        }
    }
}

static void fi_rescale_vert_u16(size_t y0, size_t y1, void *uctx)
{
    fi_rescale_ctx *c = (fi_rescale_ctx *)uctx;
    int ch = c->channels;
    size_t y;
    int x, k, p;
    for (y = y0; y < y1; y++) {
        const fi_wrow *wr = &c->wy[y];
        fi_u16 *drow = (fi_u16 *)freeimg_get_scanline(c->dst, (int)y);
        for (x = 0; x < c->dst_w; x++) {
            double acc[4];
            size_t xoff = (size_t)x * (size_t)ch;
            acc[0] = acc[1] = acc[2] = acc[3] = 0.0;
            for (k = 0; k < wr->count; k++) {
                const fi_u16 *tp = (const fi_u16 *)freeimg_get_scanline(c->tmp, wr->left + k) + xoff;
                double w = wr->weights[k];
                for (p = 0; p < ch; p++) acc[p] += (double)tp[p] * w;
            }
            for (p = 0; p < ch; p++) drow[xoff + (size_t)p] = fi_tk_clamp_u16(acc[p]);
        }
    }
}

freeimg_bitmap EXPORT *freeimg_rescale(freeimg_bitmap *dib, int dst_width, int dst_height, freeimg_filter filter)
{
    freeimg_type t;
    freeimg_bitmap *work = dib;
    int free_work = 0;
    freeimg_bitmap *tmp = NULL;
    freeimg_bitmap *dst = NULL;
    fi_arena *arena;
    fi_rescale_ctx ctx;
    freeimg_threadpool *pool;
    int bpp, ch;

    if (dib == NULL || dst_width <= 0 || dst_height <= 0 || !freeimg_has_pixels(dib)) {
        return NULL;
    }

    t = freeimg_get_image_type(dib);
    if (t == FREEIMG_TYPE_BITMAP) {
        unsigned int sbpp = freeimg_get_bpp(dib);
        if (sbpp == 1U || sbpp == 4U || sbpp == 16U ||
            (sbpp == 8U && freeimg_get_color_type(dib) == FREEIMG_COLOR_PALETTE)) {
            work = freeimg_is_transparent(dib) ? freeimg_convert_to_32bits(dib) : freeimg_convert_to_24bits(dib);
            if (work == NULL) return NULL;
            free_work = 1;
        }
        bpp = (int)freeimg_get_bpp(work);
        ch  = bpp / 8;
    } else if (t == FREEIMG_TYPE_UINT16) {
        bpp = 16; ch = 1;
    } else if (t == FREEIMG_TYPE_RGB16) {
        bpp = 48; ch = 3;
    } else if (t == FREEIMG_TYPE_RGBA16) {
        bpp = 64; ch = 4;
    } else if (t == FREEIMG_TYPE_FLOAT) {
        bpp = 32; ch = 1;
    } else if (t == FREEIMG_TYPE_RGBF) {
        bpp = 96; ch = 3;
    } else if (t == FREEIMG_TYPE_RGBAF) {
        bpp = 128; ch = 4;
    } else {
        return NULL;
    }

    arena = fi_arena_init(65536, 1);
    if (arena == NULL) {
        if (free_work) freeimg_unload(work);
        return NULL;
    }

    ctx.src_w    = (int)freeimg_get_width(work);
    ctx.src_h    = (int)freeimg_get_height(work);
    ctx.dst_w    = dst_width;
    ctx.dst_h    = dst_height;
    ctx.channels = ch;
    ctx.type     = t;
    ctx.wx       = fi_build_weights(arena, dst_width,  ctx.src_w, filter);
    ctx.wy       = fi_build_weights(arena, dst_height, ctx.src_h, filter);

    tmp = freeimg_allocate_t(t, dst_width, ctx.src_h, bpp, 0, 0, 0);
    dst = freeimg_allocate_t(t, dst_width, dst_height, bpp, 0, 0, 0);
    if (ctx.wx == NULL || ctx.wy == NULL || tmp == NULL || dst == NULL) {
        freeimg_unload(tmp);
        freeimg_unload(dst);
        fi_arena_kill(arena);
        if (free_work) freeimg_unload(work);
        return NULL;
    }

    ctx.src = work;
    ctx.tmp = tmp;
    ctx.dst = dst;

    pool = freeimg_get_threadpool();
    if (t == FREEIMG_TYPE_BITMAP) {
        freeimg_threadpool_parallel_for(pool, (size_t)ctx.src_h, 32, fi_rescale_horiz_u8, &ctx);
        freeimg_threadpool_parallel_for(pool, (size_t)ctx.dst_h, 32, fi_rescale_vert_u8,  &ctx);
    } else if (t == FREEIMG_TYPE_UINT16 || t == FREEIMG_TYPE_RGB16 || t == FREEIMG_TYPE_RGBA16) {
        freeimg_threadpool_parallel_for(pool, (size_t)ctx.src_h, 32, fi_rescale_horiz_u16, &ctx);
        freeimg_threadpool_parallel_for(pool, (size_t)ctx.dst_h, 32, fi_rescale_vert_u16,  &ctx);
    } else {
        freeimg_threadpool_parallel_for(pool, (size_t)ctx.src_h, 32, fi_rescale_horiz_f32, &ctx);
        freeimg_threadpool_parallel_for(pool, (size_t)ctx.dst_h, 32, fi_rescale_vert_f32,  &ctx);
    }

    fi_bitmap_copy_header_meta(dst, work);
    freeimg_unload(tmp);
    fi_arena_kill(arena);
    if (free_work) freeimg_unload(work);
    return dst;
}

freeimg_bitmap EXPORT *freeimg_rescale_rect(freeimg_bitmap *dib, int dst_width, int dst_height,
                                            int left, int top, int right, int bottom,
                                            freeimg_filter filter, unsigned int flags)
{
    freeimg_bitmap *sub;
    freeimg_bitmap *res;
    if (dib == NULL) return NULL;
    sub = freeimg_copy(dib, left, top, right, bottom);
    if (sub == NULL) return NULL;
    if ((flags & FREEIMG_RESCALE_TRUE_COLOR) && freeimg_get_image_type(sub) == FREEIMG_TYPE_BITMAP &&
        freeimg_get_bpp(sub) <= 8U) {
        freeimg_bitmap *c = freeimg_convert_to_24bits(sub);
        freeimg_unload(sub);
        sub = c;
        if (sub == NULL) return NULL;
    }
    res = freeimg_rescale(sub, dst_width, dst_height, filter);
    freeimg_unload(sub);
    if (res != NULL && (flags & FREEIMG_RESCALE_OMIT_METADATA)) {
        fi_bitmap_clear_all_metadata(res);
    }
    return res;
}

freeimg_bitmap EXPORT *freeimg_make_thumbnail(freeimg_bitmap *dib, int max_pixel_size, int convert)
{
    unsigned int w, h;
    int nw, nh;
    freeimg_bitmap *src = dib;
    freeimg_bitmap *res;
    int free_src = 0;

    if (dib == NULL || max_pixel_size <= 0) return NULL;
    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    if (w == 0U || h == 0U) return NULL;

    if (convert && freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) {
        src = freeimg_convert_to_standard_type(dib, 1);
        if (src == NULL) return NULL;
        free_src = 1;
    }

    if ((int)w <= max_pixel_size && (int)h <= max_pixel_size) {
        res = freeimg_clone(src);
    } else {
        if (w >= h) {
            nw = max_pixel_size;
            nh = (int)((double)h * (double)max_pixel_size / (double)w + 0.5);
        } else {
            nh = max_pixel_size;
            nw = (int)((double)w * (double)max_pixel_size / (double)h + 0.5);
        }
        if (nw < 1) nw = 1;
        if (nh < 1) nh = 1;
        res = freeimg_rescale(src, nw, nh, FREEIMG_FILTER_BOX);
    }
    if (free_src) freeimg_unload(src);
    return res;
}

/* =========================================================================
 * Flip & Rotation (Exact 90/180/270 + Arbitrary Angle Parallel Bilinear)
 * ========================================================================= */
int EXPORT freeimg_flip_vertical(freeimg_bitmap *dib)
{
    unsigned int h, y, line;
    fi_u8 *tmp;
    if (dib == NULL || !freeimg_has_pixels(dib)) return 0;
    h = freeimg_get_height(dib);
    line = freeimg_get_line(dib);
    if (h <= 1U || line == 0U) return 1;

    tmp = (fi_u8 *)g_freeimg_alloc.malloc_fn(line);
    if (tmp == NULL) return 0;
    for (y = 0; y < h / 2U; y++) {
        fi_u8 *a = freeimg_get_scanline(dib, (int)y);
        fi_u8 *b = freeimg_get_scanline(dib, (int)(h - 1U - y));
        memcpy(tmp, a, line);
        memcpy(a, b, line);
        memcpy(b, tmp, line);
    }
    g_freeimg_alloc.free_fn(tmp);
    return 1;
}

int EXPORT freeimg_flip_horizontal(freeimg_bitmap *dib)
{
    unsigned int w, h, bpp, bytes_pp, y, x;
    if (dib == NULL || !freeimg_has_pixels(dib)) return 0;
    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    bpp = freeimg_get_bpp(dib);
    if (w <= 1U) return 1;

    if (bpp < 8U) {
        for (y = 0; y < h; y++) {
            for (x = 0; x < w / 2U; x++) {
                fi_u8 a = 0, b = 0;
                freeimg_get_pixel_index(dib, x, y, &a);
                freeimg_get_pixel_index(dib, w - 1U - x, y, &b);
                freeimg_set_pixel_index(dib, x, y, &b);
                freeimg_set_pixel_index(dib, w - 1U - x, y, &a);
            }
        }
        return 1;
    }

    bytes_pp = bpp / 8U;
    for (y = 0; y < h; y++) {
        fi_u8 *row = freeimg_get_scanline(dib, (int)y);
        for (x = 0; x < w / 2U; x++) {
            fi_u8 *p1 = row + (size_t)x * bytes_pp;
            fi_u8 *p2 = row + (size_t)(w - 1U - x) * bytes_pp;
            unsigned int k;
            for (k = 0; k < bytes_pp; k++) {
                fi_u8 t = p1[k]; p1[k] = p2[k]; p2[k] = t;
            }
        }
    }
    return 1;
}

typedef struct fi_rot_ctx {
    freeimg_bitmap *src;
    freeimg_bitmap *dst;
    double          ca, sa;
    double          scx, scy;
    double          dcx, dcy;
    int             ch;
    fi_u8           bk[4];
} fi_rot_ctx;

static void fi_rot_rows_u8(size_t y0, size_t y1, void *uctx)
{
    fi_rot_ctx *c = (fi_rot_ctx *)uctx;
    int sw = (int)freeimg_get_width(c->src);
    int sh = (int)freeimg_get_height(c->src);
    int dw = (int)freeimg_get_width(c->dst);
    int ch = c->ch;
    size_t y;
    int x, p;

    for (y = y0; y < y1; y++) {
        fi_u8 *drow = freeimg_get_scanline(c->dst, (int)y);
        double dy = (double)y - c->dcy;
        for (x = 0; x < dw; x++) {
            double dx = (double)x - c->dcx;
            double sx =  dx * c->ca + dy * c->sa + c->scx;
            double sy = -dx * c->sa + dy * c->ca + c->scy;
            int ix = (int)floor(sx);
            int iy = (int)floor(sy);
            fi_u8 *dp = drow + (size_t)x * (size_t)ch;

            if (ix >= 0 && ix + 1 < sw && iy >= 0 && iy + 1 < sh) {
                double fx = sx - (double)ix;
                double fy = sy - (double)iy;
                const fi_u8 *r0 = freeimg_get_scanline(c->src, iy);
                const fi_u8 *r1 = freeimg_get_scanline(c->src, iy + 1);
                const fi_u8 *p00 = r0 + (size_t)ix * (size_t)ch;
                const fi_u8 *p10 = p00 + ch;
                const fi_u8 *p01 = r1 + (size_t)ix * (size_t)ch;
                const fi_u8 *p11 = p01 + ch;
                for (p = 0; p < ch; p++) {
                    double v0 = (double)p00[p] * (1.0 - fx) + (double)p10[p] * fx;
                    double v1 = (double)p01[p] * (1.0 - fx) + (double)p11[p] * fx;
                    dp[p] = fi_tk_clamp_u8(v0 * (1.0 - fy) + v1 * fy);
                }
            } else if (ix >= 0 && ix < sw && iy >= 0 && iy < sh) {
                const fi_u8 *sp = freeimg_get_scanline(c->src, iy) + (size_t)ix * (size_t)ch;
                for (p = 0; p < ch; p++) dp[p] = sp[p];
            } else {
                for (p = 0; p < ch; p++) dp[p] = c->bk[p];
            }
        }
    }
}

freeimg_bitmap EXPORT *freeimg_rotate(freeimg_bitmap *dib, double angle, const void *bkcolor)
{
    double norm = fmod(angle, 360.0);
    unsigned int w, h, bpp, bytes_pp, y, x;
    freeimg_bitmap *dst;

    if (dib == NULL || !freeimg_has_pixels(dib)) return NULL;
    if (norm < 0.0) norm += 360.0;

    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    bpp = freeimg_get_bpp(dib);
    bytes_pp = bpp / 8U;

    if (fabs(norm) < 1e-6 || fabs(norm - 360.0) < 1e-6) {
        return freeimg_clone(dib);
    }
    if (fabs(norm - 180.0) < 1e-6) {
        dst = freeimg_clone(dib);
        if (dst != NULL) {
            freeimg_flip_horizontal(dst);
            freeimg_flip_vertical(dst);
        }
        return dst;
    }
    if ((fabs(norm - 90.0) < 1e-6 || fabs(norm - 270.0) < 1e-6) && bytes_pp >= 1U) {
        int ccw = (fabs(norm - 90.0) < 1e-6);
        dst = freeimg_allocate_t(freeimg_get_image_type(dib), (int)h, (int)w, (int)bpp,
                                 freeimg_get_red_mask(dib), freeimg_get_green_mask(dib), freeimg_get_blue_mask(dib));
        if (dst == NULL) return NULL;
        fi_bitmap_copy_header_meta(dst, dib);
        for (y = 0; y < h; y++) {
            const fi_u8 *srow = freeimg_get_scanline(dib, (int)y);
            for (x = 0; x < w; x++) {
                unsigned int dx = ccw ? (h - 1U - y) : y;
                unsigned int dy = ccw ? x : (w - 1U - x);
                memcpy(freeimg_get_scanline(dst, (int)dy) + (size_t)dx * bytes_pp,
                       srow + (size_t)x * bytes_pp, bytes_pp);
            }
        }
        return dst;
    }

    /* Arbitrary angle rotation (counter-clockwise, matching FreeImage convention) */
    {
        freeimg_bitmap *work = dib;
        int free_work = 0;
        double rad = norm * FI_PI / 180.0;
        double ca = cos(rad), sa = sin(rad);
        int dw = (int)ceil(fabs((double)w * ca) + fabs((double)h * sa));
        int dh = (int)ceil(fabs((double)w * sa) + fabs((double)h * ca));
        fi_rot_ctx ctx;

        if (freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP || (bpp != 8U && bpp != 24U && bpp != 32U)) {
            work = freeimg_convert_to_32bits(dib);
            if (work == NULL) return NULL;
            free_work = 1;
            bpp = 32U;
        }
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        dst = freeimg_allocate(dw, dh, (int)bpp, 0, 0, 0);
        if (dst == NULL) {
            if (free_work) freeimg_unload(work);
            return NULL;
        }
        fi_bitmap_copy_header_meta(dst, work);

        ctx.src = work;
        ctx.dst = dst;
        ctx.ca  = ca;
        ctx.sa  = sa;
        ctx.scx = (double)(w - 1U) * 0.5;
        ctx.scy = (double)(h - 1U) * 0.5;
        ctx.dcx = (double)(dw - 1) * 0.5;
        ctx.dcy = (double)(dh - 1) * 0.5;
        ctx.ch  = (int)(bpp / 8U);
        memset(ctx.bk, 0, sizeof(ctx.bk));
        if (bkcolor != NULL) {
            if (ctx.ch == 1) {
                ctx.bk[0] = *(const fi_u8 *)bkcolor;
            } else {
                const freeimg_rgbquad *q = (const freeimg_rgbquad *)bkcolor;
                ctx.bk[FREEIMG_RGBA_RED]   = q->red;
                ctx.bk[FREEIMG_RGBA_GREEN] = q->green;
                ctx.bk[FREEIMG_RGBA_BLUE]  = q->blue;
                ctx.bk[FREEIMG_RGBA_ALPHA] = q->reserved;
            }
        }
        freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)dh, 32, fi_rot_rows_u8, &ctx);
        if (free_work) freeimg_unload(work);
        return dst;
    }
}

freeimg_bitmap EXPORT *freeimg_rotate_ex(freeimg_bitmap *dib, double angle,
                                         double x_shift, double y_shift,
                                         double x_origin, double y_origin, int use_mask)
{
    freeimg_bitmap *work = dib;
    freeimg_bitmap *dst;
    int free_work = 0;
    unsigned int w, h, bpp;
    double rad = angle * FI_PI / 180.0;
    fi_rot_ctx ctx;
    (void)use_mask;

    if (dib == NULL || !freeimg_has_pixels(dib)) return NULL;
    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    bpp = freeimg_get_bpp(dib);
    if (freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP || (bpp != 8U && bpp != 24U && bpp != 32U)) {
        work = freeimg_convert_to_32bits(dib);
        if (work == NULL) return NULL;
        free_work = 1;
        bpp = 32U;
    }
    dst = freeimg_allocate((int)w, (int)h, (int)bpp, 0, 0, 0);
    if (dst == NULL) {
        if (free_work) freeimg_unload(work);
        return NULL;
    }
    fi_bitmap_copy_header_meta(dst, work);

    ctx.src = work;
    ctx.dst = dst;
    ctx.ca  = cos(rad);
    ctx.sa  = sin(rad);
    ctx.scx = x_origin;
    ctx.scy = y_origin;
    ctx.dcx = x_origin + x_shift;
    ctx.dcy = y_origin + y_shift;
    ctx.ch  = (int)(bpp / 8U);
    memset(ctx.bk, 0, sizeof(ctx.bk));
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)h, 32, fi_rot_rows_u8, &ctx);
    if (free_work) freeimg_unload(work);
    return dst;
}

/* =========================================================================
 * Color Adjustments, Curves, LUTs & Histograms
 * ========================================================================= */
int EXPORT freeimg_adjust_curve(freeimg_bitmap *dib, const fi_u8 *lut, freeimg_channel channel)
{
    unsigned int w, h, bpp, y, x;
    if (dib == NULL || lut == NULL || !freeimg_has_pixels(dib) ||
        freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) {
        return 0;
    }
    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    bpp = freeimg_get_bpp(dib);

    if (bpp == 8U) {
        if (freeimg_get_color_type(dib) == FREEIMG_COLOR_PALETTE) {
            freeimg_rgbquad *pal = freeimg_get_palette(dib);
            unsigned int i;
            for (i = 0; i < 256U; i++) {
                if (channel == FREEIMG_CHAN_RGB || channel == FREEIMG_CHAN_RED)   pal[i].red   = lut[pal[i].red];
                if (channel == FREEIMG_CHAN_RGB || channel == FREEIMG_CHAN_GREEN) pal[i].green = lut[pal[i].green];
                if (channel == FREEIMG_CHAN_RGB || channel == FREEIMG_CHAN_BLUE)  pal[i].blue  = lut[pal[i].blue];
            }
            return 1;
        }
        for (y = 0; y < h; y++) {
            fi_u8 *row = freeimg_get_scanline(dib, (int)y);
            for (x = 0; x < w; x++) row[x] = lut[row[x]];
        }
        return 1;
    }

    if (bpp == 24U || bpp == 32U) {
        unsigned int step = bpp / 8U;
        for (y = 0; y < h; y++) {
            fi_u8 *p = freeimg_get_scanline(dib, (int)y);
            for (x = 0; x < w; x++, p += step) {
                if (channel == FREEIMG_CHAN_RGB || channel == FREEIMG_CHAN_RED)   p[FREEIMG_RGBA_RED]   = lut[p[FREEIMG_RGBA_RED]];
                if (channel == FREEIMG_CHAN_RGB || channel == FREEIMG_CHAN_GREEN) p[FREEIMG_RGBA_GREEN] = lut[p[FREEIMG_RGBA_GREEN]];
                if (channel == FREEIMG_CHAN_RGB || channel == FREEIMG_CHAN_BLUE)  p[FREEIMG_RGBA_BLUE]  = lut[p[FREEIMG_RGBA_BLUE]];
                if (bpp == 32U && channel == FREEIMG_CHAN_ALPHA)                  p[FREEIMG_RGBA_ALPHA] = lut[p[FREEIMG_RGBA_ALPHA]];
            }
        }
        return 1;
    }
    return 0;
}

int EXPORT freeimg_get_adjust_colors_lut(fi_u8 *lut, double brightness, double contrast, double gamma, int invert)
{
    int i;
    int modified = 0;
    double c_factor;
    double inv_gamma;

    if (lut == NULL) return 0;
    c_factor  = (100.0 + contrast) / 100.0;
    c_factor  = c_factor * c_factor;
    inv_gamma = (gamma > 0.0) ? (1.0 / gamma) : 1.0;

    for (i = 0; i < 256; i++) {
        double v = (double)i;
        fi_u8 out;
        if (brightness != 0.0) v = v * (100.0 + brightness) / 100.0;
        if (contrast != 0.0)   v = ((v / 255.0 - 0.5) * c_factor + 0.5) * 255.0;
        if (v < 0.0) v = 0.0;
        if (v > 255.0) v = 255.0;
        if (gamma > 0.0 && fabs(gamma - 1.0) > 1e-6) {
            v = pow(v / 255.0, inv_gamma) * 255.0;
        }
        out = fi_tk_clamp_u8(v);
        if (invert) out = (fi_u8)(255U - out);
        lut[i] = out;
        if ((int)out != i) modified++;
    }
    return modified;
}

int EXPORT freeimg_adjust_colors(freeimg_bitmap *dib, double brightness, double contrast, double gamma, int invert)
{
    fi_u8 lut[256];
    freeimg_get_adjust_colors_lut(lut, brightness, contrast, gamma, invert);
    return freeimg_adjust_curve(dib, lut, FREEIMG_CHAN_RGB);
}

int EXPORT freeimg_adjust_gamma(freeimg_bitmap *dib, double gamma)
{
    if (gamma <= 0.0) return 0;
    return freeimg_adjust_colors(dib, 0.0, 0.0, gamma, 0);
}

int EXPORT freeimg_adjust_brightness(freeimg_bitmap *dib, double percentage)
{
    return freeimg_adjust_colors(dib, percentage, 0.0, 1.0, 0);
}

int EXPORT freeimg_adjust_contrast(freeimg_bitmap *dib, double percentage)
{
    return freeimg_adjust_colors(dib, 0.0, percentage, 1.0, 0);
}

int EXPORT freeimg_invert(freeimg_bitmap *dib)
{
    unsigned int bpp, h, y, x;
    if (dib == NULL || !freeimg_has_pixels(dib) || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) {
        return 0;
    }
    bpp = freeimg_get_bpp(dib);
    h   = freeimg_get_height(dib);
    if (bpp == 1U || bpp == 4U) {
        unsigned int line = freeimg_get_line(dib);
        for (y = 0; y < h; y++) {
            fi_u8 *row = freeimg_get_scanline(dib, (int)y);
            for (x = 0; x < line; x++) row[x] = (fi_u8)(~row[x]);
        }
        return 1;
    }
    return freeimg_adjust_colors(dib, 0.0, 0.0, 1.0, 1);
}

int EXPORT freeimg_get_histogram(const freeimg_bitmap *dib, fi_u32 *histo, freeimg_channel channel)
{
    unsigned int w, h, bpp, y, x;
    if (dib == NULL || histo == NULL || !freeimg_has_pixels(dib) ||
        freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) {
        return 0;
    }
    memset(histo, 0, 256 * sizeof(fi_u32));
    w   = freeimg_get_width(dib);
    h   = freeimg_get_height(dib);
    bpp = freeimg_get_bpp(dib);

    if (bpp == 8U) {
        for (y = 0; y < h; y++) {
            const fi_u8 *row = freeimg_get_scanline((freeimg_bitmap *)dib, (int)y);
            for (x = 0; x < w; x++) histo[row[x]]++;
        }
        return 1;
    }
    if (bpp == 24U || bpp == 32U) {
        unsigned int step = bpp / 8U;
        for (y = 0; y < h; y++) {
            const fi_u8 *p = freeimg_get_scanline((freeimg_bitmap *)dib, (int)y);
            for (x = 0; x < w; x++, p += step) {
                fi_u8 v;
                switch (channel) {
                    case FREEIMG_CHAN_RED:   v = p[FREEIMG_RGBA_RED];   break;
                    case FREEIMG_CHAN_GREEN: v = p[FREEIMG_RGBA_GREEN]; break;
                    case FREEIMG_CHAN_BLUE:  v = p[FREEIMG_RGBA_BLUE];  break;
                    case FREEIMG_CHAN_ALPHA: v = (bpp == 32U) ? p[FREEIMG_RGBA_ALPHA] : 255U; break;
                    case FREEIMG_CHAN_RGB:
                    case FREEIMG_CHAN_BLACK:
                    default:
                        v = (fi_u8)((77U * p[FREEIMG_RGBA_RED] + 150U * p[FREEIMG_RGBA_GREEN] + 29U * p[FREEIMG_RGBA_BLUE] + 128U) >> 8);
                        break;
                }
                histo[v]++;
            }
        }
        return 1;
    }
    return 0;
}

unsigned int EXPORT freeimg_apply_color_mapping(freeimg_bitmap *dib,
                                                const freeimg_rgbquad *src_colors,
                                                const freeimg_rgbquad *dst_colors,
                                                unsigned int count,
                                                int ignore_alpha,
                                                int swap)
{
    unsigned int changed = 0U;
    unsigned int bpp, w, h, y, x, k;

    if (dib == NULL || src_colors == NULL || dst_colors == NULL || count == 0U ||
        freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) {
        return 0U;
    }
    bpp = freeimg_get_bpp(dib);
    if (bpp <= 8U) {
        freeimg_rgbquad *pal = freeimg_get_palette(dib);
        unsigned int n = freeimg_get_colors_used(dib);
        for (x = 0; x < n; x++) {
            for (k = 0; k < count; k++) {
                if (pal[x].red == src_colors[k].red && pal[x].green == src_colors[k].green && pal[x].blue == src_colors[k].blue) {
                    pal[x].red = dst_colors[k].red; pal[x].green = dst_colors[k].green; pal[x].blue = dst_colors[k].blue;
                    changed++; break;
                } else if (swap && pal[x].red == dst_colors[k].red && pal[x].green == dst_colors[k].green && pal[x].blue == dst_colors[k].blue) {
                    pal[x].red = src_colors[k].red; pal[x].green = src_colors[k].green; pal[x].blue = src_colors[k].blue;
                    changed++; break;
                }
            }
        }
        return changed;
    }
    if (bpp == 24U || bpp == 32U) {
        unsigned int step = bpp / 8U;
        w = freeimg_get_width(dib);
        h = freeimg_get_height(dib);
        for (y = 0; y < h; y++) {
            fi_u8 *p = freeimg_get_scanline(dib, (int)y);
            for (x = 0; x < w; x++, p += step) {
                for (k = 0; k < count; k++) {
                    int m1 = (p[FREEIMG_RGBA_RED] == src_colors[k].red &&
                              p[FREEIMG_RGBA_GREEN] == src_colors[k].green &&
                              p[FREEIMG_RGBA_BLUE] == src_colors[k].blue &&
                              (ignore_alpha || bpp == 24U || p[FREEIMG_RGBA_ALPHA] == src_colors[k].reserved));
                    int m2 = swap && (p[FREEIMG_RGBA_RED] == dst_colors[k].red &&
                              p[FREEIMG_RGBA_GREEN] == dst_colors[k].green &&
                              p[FREEIMG_RGBA_BLUE] == dst_colors[k].blue &&
                              (ignore_alpha || bpp == 24U || p[FREEIMG_RGBA_ALPHA] == dst_colors[k].reserved));
                    if (m1) {
                        p[FREEIMG_RGBA_RED] = dst_colors[k].red;
                        p[FREEIMG_RGBA_GREEN] = dst_colors[k].green;
                        p[FREEIMG_RGBA_BLUE] = dst_colors[k].blue;
                        if (bpp == 32U && !ignore_alpha) p[FREEIMG_RGBA_ALPHA] = dst_colors[k].reserved;
                        changed++; break;
                    } else if (m2) {
                        p[FREEIMG_RGBA_RED] = src_colors[k].red;
                        p[FREEIMG_RGBA_GREEN] = src_colors[k].green;
                        p[FREEIMG_RGBA_BLUE] = src_colors[k].blue;
                        if (bpp == 32U && !ignore_alpha) p[FREEIMG_RGBA_ALPHA] = src_colors[k].reserved;
                        changed++; break;
                    }
                }
            }
        }
    }
    return changed;
}

unsigned int EXPORT freeimg_swap_colors(freeimg_bitmap *dib, const freeimg_rgbquad *a, const freeimg_rgbquad *b, int ignore_alpha)
{
    return freeimg_apply_color_mapping(dib, a, b, 1U, ignore_alpha, 1);
}

unsigned int EXPORT freeimg_apply_palette_index_mapping(freeimg_bitmap *dib,
                                                        const fi_u8 *src_indices,
                                                        const fi_u8 *dst_indices,
                                                        unsigned int count,
                                                        int swap)
{
    fi_u8 lut[256];
    unsigned int i, w, h, y, x, changed = 0U;
    if (dib == NULL || src_indices == NULL || dst_indices == NULL || count == 0U ||
        freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP || freeimg_get_bpp(dib) > 8U) {
        return 0U;
    }
    for (i = 0; i < 256U; i++) lut[i] = (fi_u8)i;
    for (i = 0; i < count; i++) {
        lut[src_indices[i]] = dst_indices[i];
        if (swap) lut[dst_indices[i]] = src_indices[i];
    }
    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            fi_u8 v = 0, nv;
            freeimg_get_pixel_index(dib, x, y, &v);
            nv = lut[v];
            if (nv != v) {
                freeimg_set_pixel_index(dib, x, y, &nv);
                changed++;
            }
        }
    }
    return changed;
}

unsigned int EXPORT freeimg_swap_palette_indices(freeimg_bitmap *dib, const fi_u8 *a, const fi_u8 *b)
{
    return freeimg_apply_palette_index_mapping(dib, a, b, 1U, 1);
}

/* =========================================================================
 * Channel Extraction & Insertion
 * ========================================================================= */
freeimg_bitmap EXPORT *freeimg_get_channel(freeimg_bitmap *dib, freeimg_channel channel)
{
    unsigned int w, h, bpp, y, x;
    int offset;
    freeimg_bitmap *dst;
    freeimg_rgbquad *pal;

    if (dib == NULL || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return NULL;
    bpp = freeimg_get_bpp(dib);
    if (bpp != 24U && bpp != 32U) return NULL;
    if (channel == FREEIMG_CHAN_ALPHA && bpp != 32U) return NULL;

    switch (channel) {
        case FREEIMG_CHAN_RED:   offset = FREEIMG_RGBA_RED;   break;
        case FREEIMG_CHAN_GREEN: offset = FREEIMG_RGBA_GREEN; break;
        case FREEIMG_CHAN_BLUE:  offset = FREEIMG_RGBA_BLUE;  break;
        case FREEIMG_CHAN_ALPHA: offset = FREEIMG_RGBA_ALPHA; break;
        default: return NULL;
    }

    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    dst = freeimg_allocate((int)w, (int)h, 8, 0, 0, 0);
    if (dst == NULL) return NULL;
    pal = freeimg_get_palette(dst);
    for (x = 0; x < 256U; x++) {
        pal[x].red = pal[x].green = pal[x].blue = (fi_u8)x; pal[x].reserved = 0U;
    }
    for (y = 0; y < h; y++) {
        const fi_u8 *s = freeimg_get_scanline(dib, (int)y) + offset;
        fi_u8 *d = freeimg_get_scanline(dst, (int)y);
        unsigned int step = bpp / 8U;
        for (x = 0; x < w; x++, s += step) d[x] = *s;
    }
    return dst;
}

int EXPORT freeimg_set_channel(freeimg_bitmap *dst, freeimg_bitmap *src, freeimg_channel channel)
{
    unsigned int w, h, bpp, y, x;
    int offset;

    if (dst == NULL || freeimg_get_image_type(dst) != FREEIMG_TYPE_BITMAP) return 0;
    bpp = freeimg_get_bpp(dst);
    if (bpp != 24U && bpp != 32U) return 0;
    if (channel == FREEIMG_CHAN_ALPHA && bpp != 32U) return 0;
    if (src != NULL && (freeimg_get_image_type(src) != FREEIMG_TYPE_BITMAP ||
                        freeimg_get_bpp(src) != 8U ||
                        freeimg_get_width(src) != freeimg_get_width(dst) ||
                        freeimg_get_height(src) != freeimg_get_height(dst))) {
        return 0;
    }

    switch (channel) {
        case FREEIMG_CHAN_RED:   offset = FREEIMG_RGBA_RED;   break;
        case FREEIMG_CHAN_GREEN: offset = FREEIMG_RGBA_GREEN; break;
        case FREEIMG_CHAN_BLUE:  offset = FREEIMG_RGBA_BLUE;  break;
        case FREEIMG_CHAN_ALPHA: offset = FREEIMG_RGBA_ALPHA; break;
        default: return 0;
    }

    w = freeimg_get_width(dst);
    h = freeimg_get_height(dst);
    for (y = 0; y < h; y++) {
        fi_u8 *d = freeimg_get_scanline(dst, (int)y) + offset;
        const fi_u8 *s = (src != NULL) ? freeimg_get_scanline(src, (int)y) : NULL;
        unsigned int step = bpp / 8U;
        for (x = 0; x < w; x++, d += step) {
            *d = (s != NULL) ? s[x] : 0U;
        }
    }
    return 1;
}

freeimg_bitmap EXPORT *freeimg_get_complex_channel(freeimg_bitmap *src, freeimg_channel channel)
{
    unsigned int w, h, y, x;
    freeimg_bitmap *dst;
    if (src == NULL || freeimg_get_image_type(src) != FREEIMG_TYPE_COMPLEX) return NULL;
    w = freeimg_get_width(src);
    h = freeimg_get_height(src);
    dst = freeimg_allocate_t(FREEIMG_TYPE_DOUBLE, (int)w, (int)h, 64, 0, 0, 0);
    if (dst == NULL) return NULL;

    for (y = 0; y < h; y++) {
        const freeimg_complex *s = (const freeimg_complex *)freeimg_get_scanline(src, (int)y);
        double *d = (double *)freeimg_get_scanline(dst, (int)y);
        for (x = 0; x < w; x++) {
            switch (channel) {
                case FREEIMG_CHAN_REAL:  d[x] = s[x].r; break;
                case FREEIMG_CHAN_IMAG:  d[x] = s[x].i; break;
                case FREEIMG_CHAN_MAG:   d[x] = sqrt(s[x].r * s[x].r + s[x].i * s[x].i); break;
                case FREEIMG_CHAN_PHASE: d[x] = atan2(s[x].i, s[x].r); break;
                default: d[x] = 0.0; break;
            }
        }
    }
    return dst;
}

int EXPORT freeimg_set_complex_channel(freeimg_bitmap *dst, freeimg_bitmap *src, freeimg_channel channel)
{
    unsigned int w, h, y, x;
    if (dst == NULL || src == NULL ||
        freeimg_get_image_type(dst) != FREEIMG_TYPE_COMPLEX ||
        freeimg_get_image_type(src) != FREEIMG_TYPE_DOUBLE ||
        freeimg_get_width(dst) != freeimg_get_width(src) ||
        freeimg_get_height(dst) != freeimg_get_height(src)) {
        return 0;
    }
    w = freeimg_get_width(dst);
    h = freeimg_get_height(dst);
    for (y = 0; y < h; y++) {
        freeimg_complex *d = (freeimg_complex *)freeimg_get_scanline(dst, (int)y);
        const double *s = (const double *)freeimg_get_scanline(src, (int)y);
        for (x = 0; x < w; x++) {
            if (channel == FREEIMG_CHAN_REAL) d[x].r = s[x];
            else if (channel == FREEIMG_CHAN_IMAG) d[x].i = s[x];
        }
    }
    return 1;
}

/* =========================================================================
 * Copy, Paste, View, Composite, Background & Canvas Operations
 * ========================================================================= */
freeimg_bitmap EXPORT *freeimg_copy(freeimg_bitmap *dib, int left, int top, int right, int bottom)
{
    int w, h, cw, ch, y;
    unsigned int bpp, bytes_pp;
    freeimg_bitmap *dst;

    if (dib == NULL || !freeimg_has_pixels(dib)) return NULL;
    w = (int)freeimg_get_width(dib);
    h = (int)freeimg_get_height(dib);
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > w) right = w;
    if (bottom > h) bottom = h;
    if (left >= right || top >= bottom) return NULL;

    cw = right - left;
    ch = bottom - top;
    bpp = freeimg_get_bpp(dib);
    dst = freeimg_allocate_t(freeimg_get_image_type(dib), cw, ch, (int)bpp,
                             freeimg_get_red_mask(dib), freeimg_get_green_mask(dib), freeimg_get_blue_mask(dib));
    if (dst == NULL) return NULL;
    fi_bitmap_copy_header_meta(dst, dib);

    bytes_pp = bpp / 8U;
    for (y = 0; y < ch; y++) {
        /* FreeImage top=0 refers to top scanline (height - 1) */
        int src_y = h - 1 - (top + y);
        int dst_y = ch - 1 - y;
        if (bytes_pp >= 1U) {
            memcpy(freeimg_get_scanline(dst, dst_y),
                   freeimg_get_scanline(dib, src_y) + (size_t)left * bytes_pp,
                   (size_t)cw * bytes_pp);
        } else {
            int x;
            for (x = 0; x < cw; x++) {
                fi_u8 v = 0;
                freeimg_get_pixel_index(dib, (unsigned int)(left + x), (unsigned int)src_y, &v);
                freeimg_set_pixel_index(dst, (unsigned int)x, (unsigned int)dst_y, &v);
            }
        }
    }
    return dst;
}

freeimg_bitmap EXPORT *freeimg_create_view(freeimg_bitmap *dib, unsigned int left, unsigned int top,
                                           unsigned int right, unsigned int bottom)
{
    unsigned int w, h, bpp, bytes_pp;
    fi_u8 *base;
    if (dib == NULL || !freeimg_has_pixels(dib)) return NULL;
    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    bpp = freeimg_get_bpp(dib);
    if (bpp < 8U || left >= right || top >= bottom || right > w || bottom > h) {
        return NULL;
    }
    bytes_pp = bpp / 8U;
    base = freeimg_get_scanline(dib, (int)(h - bottom)) + (size_t)left * bytes_pp;
    return freeimg_allocate_header_for_bits(base, freeimg_get_pitch(dib),
                                            freeimg_get_image_type(dib),
                                            (int)(right - left), (int)(bottom - top), (int)bpp,
                                            freeimg_get_red_mask(dib),
                                            freeimg_get_green_mask(dib),
                                            freeimg_get_blue_mask(dib));
}

int EXPORT freeimg_paste(freeimg_bitmap *dst, freeimg_bitmap *src, int left, int top, int alpha)
{
    int dw, dh, sw, sh, y, x;
    unsigned int dbpp, sbpp;

    if (dst == NULL || src == NULL || !freeimg_has_pixels(dst) || !freeimg_has_pixels(src)) return 0;
    if (freeimg_get_image_type(dst) != freeimg_get_image_type(src)) return 0;

    dw = (int)freeimg_get_width(dst);
    dh = (int)freeimg_get_height(dst);
    sw = (int)freeimg_get_width(src);
    sh = (int)freeimg_get_height(src);
    dbpp = freeimg_get_bpp(dst);
    sbpp = freeimg_get_bpp(src);

    if (dbpp != sbpp) return 0;

    for (y = 0; y < sh; y++) {
        int dy_top = top + y;
        int sy_bot = sh - 1 - y;
        int dy_bot = dh - 1 - dy_top;
        if (dy_top < 0 || dy_top >= dh) continue;

        if (alpha > 255 && dbpp >= 8U) {
            unsigned int bpp_bytes = dbpp / 8U;
            int sx0 = (left < 0) ? -left : 0;
            int dx0 = (left < 0) ? 0 : left;
            int copy_w = sw - sx0;
            if (dx0 + copy_w > dw) copy_w = dw - dx0;
            if (copy_w > 0) {
                memcpy(freeimg_get_scanline(dst, dy_bot) + (size_t)dx0 * bpp_bytes,
                       freeimg_get_scanline(src, sy_bot) + (size_t)sx0 * bpp_bytes,
                       (size_t)copy_w * bpp_bytes);
            }
        } else if (dbpp == 24U || dbpp == 32U) {
            unsigned int step = dbpp / 8U;
            const fi_u8 *srow = freeimg_get_scanline(src, sy_bot);
            fi_u8 *drow = freeimg_get_scanline(dst, dy_bot);
            int a = (alpha < 0) ? 0 : ((alpha > 255) ? 255 : alpha);
            for (x = 0; x < sw; x++) {
                int dx = left + x;
                const fi_u8 *sp;
                fi_u8 *dp;
                if (dx < 0 || dx >= dw) continue;
                sp = srow + (size_t)x * step;
                dp = drow + (size_t)dx * step;
                dp[0] = (fi_u8)((sp[0] * a + dp[0] * (255 - a) + 127) / 255);
                dp[1] = (fi_u8)((sp[1] * a + dp[1] * (255 - a) + 127) / 255);
                dp[2] = (fi_u8)((sp[2] * a + dp[2] * (255 - a) + 127) / 255);
                if (step == 4U) dp[3] = 255U;
            }
        }
    }
    return 1;
}

int EXPORT freeimg_premultiply_alpha(freeimg_bitmap *dib)
{
    unsigned int w, h, y, x;
    if (dib == NULL || !freeimg_has_pixels(dib) ||
        freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP ||
        freeimg_get_bpp(dib) != 32U) {
        return 0;
    }
    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    for (y = 0; y < h; y++) {
        fi_u8 *p = freeimg_get_scanline(dib, (int)y);
        for (x = 0; x < w; x++, p += 4) {
            unsigned int a = p[FREEIMG_RGBA_ALPHA];
            if (a != 255U) {
                p[FREEIMG_RGBA_RED]   = (fi_u8)((p[FREEIMG_RGBA_RED]   * a + 127U) / 255U);
                p[FREEIMG_RGBA_GREEN] = (fi_u8)((p[FREEIMG_RGBA_GREEN] * a + 127U) / 255U);
                p[FREEIMG_RGBA_BLUE]  = (fi_u8)((p[FREEIMG_RGBA_BLUE]  * a + 127U) / 255U);
            }
        }
    }
    return 1;
}

freeimg_bitmap EXPORT *freeimg_composite(freeimg_bitmap *fg, int use_file_bkg,
                                         const freeimg_rgbquad *app_bk_color,
                                         freeimg_bitmap *bg)
{
    freeimg_bitmap *fg32;
    freeimg_bitmap *dst;
    freeimg_rgbquad bk;
    unsigned int w, h, y, x;

    if (fg == NULL) return NULL;
    fg32 = (freeimg_get_image_type(fg) == FREEIMG_TYPE_BITMAP && freeimg_get_bpp(fg) == 32U)
           ? fg : freeimg_convert_to_32bits(fg);
    if (fg32 == NULL) return NULL;

    w = freeimg_get_width(fg32);
    h = freeimg_get_height(fg32);
    dst = freeimg_allocate((int)w, (int)h, 24, 0, 0, 0);
    if (dst == NULL) {
        if (fg32 != fg) freeimg_unload(fg32);
        return NULL;
    }
    fi_bitmap_copy_header_meta(dst, fg);

    bk.red = bk.green = bk.blue = 255U; bk.reserved = 255U;
    if (use_file_bkg && freeimg_has_background_color(fg)) {
        freeimg_get_background_color(fg, &bk);
    } else if (app_bk_color != NULL) {
        bk = *app_bk_color;
    }

    for (y = 0; y < h; y++) {
        const fi_u8 *s = freeimg_get_scanline(fg32, (int)y);
        fi_u8 *d = freeimg_get_scanline(dst, (int)y);
        for (x = 0; x < w; x++, s += 4, d += 3) {
            unsigned int a = s[FREEIMG_RGBA_ALPHA];
            fi_u8 br = bk.red, bg_c = bk.green, bb = bk.blue;
            if (bg != NULL && freeimg_get_bpp(bg) >= 24U &&
                x < freeimg_get_width(bg) && y < freeimg_get_height(bg)) {
                freeimg_rgbquad bq;
                if (freeimg_get_pixel_color(bg, x, y, &bq)) {
                    br = bq.red; bg_c = bq.green; bb = bq.blue;
                }
            }
            d[FREEIMG_RGBA_RED]   = (fi_u8)((s[FREEIMG_RGBA_RED]   * a + br   * (255U - a) + 127U) / 255U);
            d[FREEIMG_RGBA_GREEN] = (fi_u8)((s[FREEIMG_RGBA_GREEN] * a + bg_c * (255U - a) + 127U) / 255U);
            d[FREEIMG_RGBA_BLUE]  = (fi_u8)((s[FREEIMG_RGBA_BLUE]  * a + bb   * (255U - a) + 127U) / 255U);
        }
    }
    if (fg32 != fg) freeimg_unload(fg32);
    return dst;
}

int EXPORT freeimg_fill_background(freeimg_bitmap *dib, const void *color, int options)
{
    unsigned int w, h, bpp, y, x;
    freeimg_type t;
    (void)options;

    if (dib == NULL || color == NULL || !freeimg_has_pixels(dib)) return 0;
    t   = freeimg_get_image_type(dib);
    w   = freeimg_get_width(dib);
    h   = freeimg_get_height(dib);
    bpp = freeimg_get_bpp(dib);

    if (t == FREEIMG_TYPE_BITMAP) {
        const freeimg_rgbquad *q = (const freeimg_rgbquad *)color;
        if (bpp == 24U || bpp == 32U) {
            unsigned int step = bpp / 8U;
            for (y = 0; y < h; y++) {
                fi_u8 *p = freeimg_get_scanline(dib, (int)y);
                for (x = 0; x < w; x++, p += step) {
                    p[FREEIMG_RGBA_RED]   = q->red;
                    p[FREEIMG_RGBA_GREEN] = q->green;
                    p[FREEIMG_RGBA_BLUE]  = q->blue;
                    if (bpp == 32U) p[FREEIMG_RGBA_ALPHA] = (options & FREEIMG_COLOR_IS_RGBA_COLOR) ? q->reserved : 255U;
                }
            }
            return 1;
        }
        if (bpp == 8U) {
            fi_u8 idx = (options & FREEIMG_COLOR_ALPHA_IS_INDEX) ? q->reserved : q->red;
            for (y = 0; y < h; y++) {
                memset(freeimg_get_scanline(dib, (int)y), idx, w);
            }
            return 1;
        }
    } else {
        unsigned int bytes_pp = bpp / 8U;
        for (y = 0; y < h; y++) {
            fi_u8 *p = freeimg_get_scanline(dib, (int)y);
            for (x = 0; x < w; x++, p += bytes_pp) {
                memcpy(p, color, bytes_pp);
            }
        }
        return 1;
    }
    return 0;
}

freeimg_bitmap EXPORT *freeimg_enlarge_canvas(freeimg_bitmap *src,
                                              int left, int top, int right, int bottom,
                                              const void *color, int options)
{
    int nw, nh;
    freeimg_bitmap *dst;
    if (src == NULL || !freeimg_has_pixels(src)) return NULL;
    nw = (int)freeimg_get_width(src) + left + right;
    nh = (int)freeimg_get_height(src) + top + bottom;
    if (nw <= 0 || nh <= 0) return NULL;

    dst = freeimg_allocate_t(freeimg_get_image_type(src), nw, nh, (int)freeimg_get_bpp(src),
                             freeimg_get_red_mask(src), freeimg_get_green_mask(src), freeimg_get_blue_mask(src));
    if (dst == NULL) return NULL;
    fi_bitmap_copy_header_meta(dst, src);
    if (color != NULL) {
        freeimg_fill_background(dst, color, options);
    }
    freeimg_paste(dst, src, left, top, 256);
    return dst;
}

freeimg_bitmap EXPORT *freeimg_allocate_ex_t(freeimg_type type, int width, int height, int bpp,
                                             const void *color, int options,
                                             const freeimg_rgbquad *palette,
                                             unsigned int red_mask,
                                             unsigned int green_mask,
                                             unsigned int blue_mask)
{
    freeimg_bitmap *dib = freeimg_allocate_t(type, width, height, bpp, red_mask, green_mask, blue_mask);
    if (dib == NULL) return NULL;
    if (palette != NULL && freeimg_get_palette(dib) != NULL) {
        memcpy(freeimg_get_palette(dib), palette,
               freeimg_get_colors_used(dib) * sizeof(freeimg_rgbquad));
    }
    if (color != NULL) {
        freeimg_fill_background(dib, color, options);
    }
    return dib;
}

freeimg_bitmap EXPORT *freeimg_allocate_ex(int width, int height, int bpp,
                                           const freeimg_rgbquad *color, int options,
                                           const freeimg_rgbquad *palette,
                                           unsigned int red_mask,
                                           unsigned int green_mask,
                                           unsigned int blue_mask)
{
    return freeimg_allocate_ex_t(FREEIMG_TYPE_BITMAP, width, height, bpp, color, options,
                                 palette, red_mask, green_mask, blue_mask);
}
