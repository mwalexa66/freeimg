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
 * @file freeimg_filter.c
 * @brief Strict ANSI C89 parallel implementation of viewer essentials,
 *        spatial filters, edge detection, and color grading routines.
 */

#include "freeimg_filter.h"
#include "freeimg_bitmap.h"
#include "freeimg_convert.h"
#include "freeimg_toolkit.h"
#include "freeimg_metadata.h"
#include "freeimg_alloc.h"
#include "freeimg_thread.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * Internal Helpers
 * ========================================================================= */

static fi_u8 fi_f_clamp_u8(double v) {
    if (v <= 0.0) return 0U;
    if (v >= 255.0) return 255U;
    return (fi_u8)(v + 0.5);
}

static int fi_f_clamp_int(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void fi_f_copy_meta_and_palette(freeimg_bitmap *dst, const freeimg_bitmap *src) {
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

static void fi_f_init_grey_palette(freeimg_bitmap *dib) {
    freeimg_rgbquad *pal = freeimg_get_palette(dib);
    int i;
    if (!pal) return;
    for (i = 0; i < 256; i++) {
        pal[i].red = (fi_u8)i;
        pal[i].green = (fi_u8)i;
        pal[i].blue = (fi_u8)i;
        pal[i].reserved = 0U;
    }
}

/* Extract top-down 8-bit luminance buffer [w * h] via g_freeimg_alloc */
static fi_u8 *fi_f_extract_luma(const freeimg_bitmap *dib, int *out_w, int *out_h) {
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
 * Group 1: Viewer & Photo-App Essentials
 * ========================================================================= */

freeimg_bitmap *freeimg_apply_exif_orientation(freeimg_bitmap *dib) {
    freeimg_tag *tag = NULL;
    int orient = 1;
    freeimg_bitmap *out = NULL;
    freeimg_tag *new_tag;
    fi_u16 one = 1U;

    if (!dib) return NULL;
    if (freeimg_get_metadata(FREEIMG_MD_EXIF_MAIN, dib, "Orientation", &tag) && tag) {
        const void *val = freeimg_get_tag_value(tag);
        freeimg_md_type tp = freeimg_get_tag_type(tag);
        if (val) {
            if (tp == FREEIMG_MDT_SHORT) orient = (int)(*(const fi_u16 *)val);
            else if (tp == FREEIMG_MDT_LONG) orient = (int)(*(const fi_u32 *)val);
            else if (tp == FREEIMG_MDT_BYTE) orient = (int)(*(const fi_u8 *)val);
            else if (tp == FREEIMG_MDT_ASCII) orient = atoi((const char *)val);
        }
    }

    switch (orient) {
        case 2:
            out = freeimg_clone(dib);
            if (out) freeimg_flip_horizontal(out);
            break;
        case 3:
            out = freeimg_rotate(dib, 180.0, NULL);
            break;
        case 4:
            out = freeimg_clone(dib);
            if (out) freeimg_flip_vertical(out);
            break;
        case 5:
            out = freeimg_rotate(dib, 90.0, NULL);
            if (out) freeimg_flip_horizontal(out);
            break;
        case 6:
            out = freeimg_rotate(dib, 270.0, NULL);
            break;
        case 7:
            out = freeimg_rotate(dib, 270.0, NULL);
            if (out) freeimg_flip_horizontal(out);
            break;
        case 8:
            out = freeimg_rotate(dib, 90.0, NULL);
            break;
        default:
            out = freeimg_clone(dib);
            break;
    }

    if (!out) return NULL;
    if (orient != 1) {
        fi_f_copy_meta_and_palette(out, dib);
        new_tag = freeimg_create_tag();
        if (new_tag) {
            freeimg_set_tag_key(new_tag, "Orientation");
            freeimg_set_tag_id(new_tag, 0x0112U);
            freeimg_set_tag_type(new_tag, FREEIMG_MDT_SHORT);
            freeimg_set_tag_count(new_tag, 1U);
            freeimg_set_tag_length(new_tag, 2U);
            freeimg_set_tag_value(new_tag, &one);
            freeimg_set_metadata(FREEIMG_MD_EXIF_MAIN, out, "Orientation", new_tag);
            freeimg_delete_tag(new_tag);
        }
    }
    return out;
}

typedef struct fi_unpremul_ctx {
    freeimg_bitmap *dib;
    freeimg_type    type;
    int             w;
} fi_unpremul_ctx;

static void fi_unpremul_worker(size_t start, size_t end, void *uctx) {
    const fi_unpremul_ctx *ctx = (const fi_unpremul_ctx *)uctx;
    size_t y;
    int x;
    for (y = start; y < end; y++) {
        if (ctx->type == FREEIMG_TYPE_BITMAP) {
            fi_u8 *row = freeimg_get_scanline(ctx->dib, (unsigned)y);
            for (x = 0; x < ctx->w; x++) {
                fi_u8 *p = row + x * 4;
                unsigned int a = p[FREEIMG_RGBA_ALPHA];
                if (a > 0U && a < 255U) {
                    unsigned int r = ((unsigned int)p[FREEIMG_RGBA_RED] * 255U + (a >> 1)) / a;
                    unsigned int g = ((unsigned int)p[FREEIMG_RGBA_GREEN] * 255U + (a >> 1)) / a;
                    unsigned int b = ((unsigned int)p[FREEIMG_RGBA_BLUE] * 255U + (a >> 1)) / a;
                    p[FREEIMG_RGBA_RED]   = (fi_u8)(r > 255U ? 255U : r);
                    p[FREEIMG_RGBA_GREEN] = (fi_u8)(g > 255U ? 255U : g);
                    p[FREEIMG_RGBA_BLUE]  = (fi_u8)(b > 255U ? 255U : b);
                }
            }
        } else if (ctx->type == FREEIMG_TYPE_RGBA16) {
            freeimg_rgba16 *row = (freeimg_rgba16 *)freeimg_get_scanline(ctx->dib, (unsigned)y);
            for (x = 0; x < ctx->w; x++) {
                fi_u32 a = row[x].alpha;
                if (a > 0UL && a < 65535UL) {
                    fi_u32 r = ((fi_u32)row[x].red * 65535UL + (a >> 1)) / a;
                    fi_u32 g = ((fi_u32)row[x].green * 65535UL + (a >> 1)) / a;
                    fi_u32 b = ((fi_u32)row[x].blue * 65535UL + (a >> 1)) / a;
                    row[x].red   = (fi_u16)(r > 65535UL ? 65535UL : r);
                    row[x].green = (fi_u16)(g > 65535UL ? 65535UL : g);
                    row[x].blue  = (fi_u16)(b > 65535UL ? 65535UL : b);
                }
            }
        } else if (ctx->type == FREEIMG_TYPE_RGBAF) {
            freeimg_rgbaf *row = (freeimg_rgbaf *)freeimg_get_scanline(ctx->dib, (unsigned)y);
            for (x = 0; x < ctx->w; x++) {
                float a = row[x].alpha;
                if (a > 1e-6f && a < 1.0f) {
                    float inv = 1.0f / a;
                    row[x].red   *= inv;
                    row[x].green *= inv;
                    row[x].blue  *= inv;
                }
            }
        }
    }
}

int freeimg_unpremultiply_alpha(freeimg_bitmap *dib) {
    fi_unpremul_ctx ctx;
    if (!dib) return 0;
    ctx.type = freeimg_get_image_type(dib);
    if (ctx.type == FREEIMG_TYPE_BITMAP && freeimg_get_bpp(dib) != 32) return 0;
    if (ctx.type != FREEIMG_TYPE_BITMAP && ctx.type != FREEIMG_TYPE_RGBA16 &&
        ctx.type != FREEIMG_TYPE_RGBAF) {
        return 0;
    }
    ctx.dib = dib;
    ctx.w = (int)freeimg_get_width(dib);
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(),
                                    (size_t)freeimg_get_height(dib), 64,
                                    fi_unpremul_worker, &ctx);
    return 1;
}

freeimg_bitmap *freeimg_auto_crop(freeimg_bitmap *dib,
                                  const freeimg_rgbquad *bg_color,
                                  int tolerance) {
    int w, h, bpp, y, x;
    int min_x, min_y, max_x, max_y;
    fi_u8 bg_r = 0, bg_g = 0, bg_b = 0, bg_a = 255, bg_idx = 0;
    int alpha_only = 0;
    freeimg_bitmap *out;

    if (!dib || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return NULL;
    w = (int)freeimg_get_width(dib);
    h = (int)freeimg_get_height(dib);
    bpp = (int)freeimg_get_bpp(dib);
    if (w <= 0 || h <= 0 || (bpp != 8 && bpp != 24 && bpp != 32)) return NULL;
    if (tolerance < 0) tolerance = 0;

    if (bg_color) {
        bg_r = bg_color->red;
        bg_g = bg_color->green;
        bg_b = bg_color->blue;
        bg_a = bg_color->reserved;
        bg_idx = bg_color->red;
    } else {
        const fi_u8 *top_row = freeimg_get_scanline(dib, (unsigned)(h - 1));
        if (bpp == 8) {
            bg_idx = top_row[0];
        } else if (bpp == 24) {
            bg_r = top_row[FREEIMG_RGBA_RED];
            bg_g = top_row[FREEIMG_RGBA_GREEN];
            bg_b = top_row[FREEIMG_RGBA_BLUE];
        } else {
            bg_r = top_row[FREEIMG_RGBA_RED];
            bg_g = top_row[FREEIMG_RGBA_GREEN];
            bg_b = top_row[FREEIMG_RGBA_BLUE];
            bg_a = top_row[FREEIMG_RGBA_ALPHA];
            if (bg_a == 0) alpha_only = 1;
        }
    }

    min_x = w; min_y = h; max_x = -1; max_y = -1;
    for (y = 0; y < h; y++) {
        const fi_u8 *row = freeimg_get_scanline(dib, (unsigned)(h - 1 - y));
        for (x = 0; x < w; x++) {
            int is_bg = 0;
            if (bpp == 8) {
                is_bg = (abs((int)row[x] - (int)bg_idx) <= tolerance);
            } else if (bpp == 24) {
                const fi_u8 *p = row + x * 3;
                is_bg = (abs((int)p[FREEIMG_RGBA_RED] - (int)bg_r) <= tolerance &&
                         abs((int)p[FREEIMG_RGBA_GREEN] - (int)bg_g) <= tolerance &&
                         abs((int)p[FREEIMG_RGBA_BLUE] - (int)bg_b) <= tolerance);
            } else {
                const fi_u8 *p = row + x * 4;
                if (alpha_only) {
                    is_bg = ((int)p[FREEIMG_RGBA_ALPHA] <= tolerance);
                } else {
                    is_bg = (abs((int)p[FREEIMG_RGBA_RED] - (int)bg_r) <= tolerance &&
                             abs((int)p[FREEIMG_RGBA_GREEN] - (int)bg_g) <= tolerance &&
                             abs((int)p[FREEIMG_RGBA_BLUE] - (int)bg_b) <= tolerance &&
                             abs((int)p[FREEIMG_RGBA_ALPHA] - (int)bg_a) <= tolerance);
                }
            }
            if (!is_bg) {
                if (x < min_x) min_x = x;
                if (x > max_x) max_x = x;
                if (y < min_y) min_y = y;
                if (y > max_y) max_y = y;
            }
        }
    }

    if (max_x < min_x || max_y < min_y) {
        out = freeimg_copy(dib, 0, 0, 1, 1);
    } else {
        out = freeimg_copy(dib, min_x, min_y, max_x + 1, max_y + 1);
    }
    if (out) fi_f_copy_meta_and_palette(out, dib);
    return out;
}

static double fi_blend_chan(double cb, double cs, freeimg_blend_mode mode) {
    switch (mode) {
        case FREEIMG_BLEND_MULTIPLY:   return cb * cs;
        case FREEIMG_BLEND_SCREEN:     return cb + cs - cb * cs;
        case FREEIMG_BLEND_OVERLAY:    return (cb <= 0.5) ? (2.0 * cb * cs) : (1.0 - 2.0 * (1.0 - cb) * (1.0 - cs));
        case FREEIMG_BLEND_DARKEN:     return (cb < cs) ? cb : cs;
        case FREEIMG_BLEND_LIGHTEN:    return (cb > cs) ? cb : cs;
        case FREEIMG_BLEND_ADD:        return (cb + cs > 1.0) ? 1.0 : (cb + cs);
        case FREEIMG_BLEND_DIFFERENCE: return fabs(cb - cs);
        case FREEIMG_BLEND_SOFT_LIGHT:
            if (cs <= 0.5) {
                return cb - (1.0 - 2.0 * cs) * cb * (1.0 - cb);
            } else {
                double d = (cb <= 0.25) ? (((16.0 * cb - 12.0) * cb + 4.0) * cb) : sqrt(cb);
                return cb + (2.0 * cs - 1.0) * (d - cb);
            }
        default:
            return cs;
    }
}

typedef struct fi_blend_ctx {
    freeimg_bitmap       *dst;
    const freeimg_bitmap *src;
    int                   dst_x0, dst_y0;
    int                   src_x0, src_y0;
    int                   cw, ch;
    int                   dst_h, src_h;
    int                   dst_bpp, src_bpp;
    freeimg_blend_mode    mode;
    double                opacity;
} fi_blend_ctx;

static void fi_blend_worker(size_t start, size_t end, void *uctx) {
    const fi_blend_ctx *ctx = (const fi_blend_ctx *)uctx;
    size_t i;
    int x;
    int dstep = ctx->dst_bpp / 8;
    int sstep = ctx->src_bpp / 8;

    for (i = start; i < end; i++) {
        int dy = ctx->dst_y0 + (int)i;
        int sy = ctx->src_y0 + (int)i;
        fi_u8 *drow = freeimg_get_scanline(ctx->dst, (unsigned)(ctx->dst_h - 1 - dy));
        const fi_u8 *srow = freeimg_get_scanline((freeimg_bitmap *)ctx->src, (unsigned)(ctx->src_h - 1 - sy));
        for (x = 0; x < ctx->cw; x++) {
            fi_u8 *dp = drow + (ctx->dst_x0 + x) * dstep;
            const fi_u8 *sp = srow + (ctx->src_x0 + x) * sstep;
            double sa = ((sstep == 4) ? ((double)sp[FREEIMG_RGBA_ALPHA] / 255.0) : 1.0) * ctx->opacity;
            double da = (dstep == 4) ? ((double)dp[FREEIMG_RGBA_ALPHA] / 255.0) : 1.0;
            double oa = sa + da * (1.0 - sa);

            if (sa <= 0.0) continue;
            if (oa <= 1e-8) {
                if (dstep == 4) dp[FREEIMG_RGBA_ALPHA] = 0U;
                continue;
            }
            {
                double sr = (double)sp[FREEIMG_RGBA_RED] / 255.0;
                double sg = (double)sp[FREEIMG_RGBA_GREEN] / 255.0;
                double sb = (double)sp[FREEIMG_RGBA_BLUE] / 255.0;
                double dr = (double)dp[FREEIMG_RGBA_RED] / 255.0;
                double dg = (double)dp[FREEIMG_RGBA_GREEN] / 255.0;
                double db = (double)dp[FREEIMG_RGBA_BLUE] / 255.0;
                double br = fi_blend_chan(dr, sr, ctx->mode);
                double bg = fi_blend_chan(dg, sg, ctx->mode);
                double bb = fi_blend_chan(db, sb, ctx->mode);
                double inv_oa = 1.0 / oa;
                double w_s = sa * (1.0 - da);
                double w_d = da * (1.0 - sa);
                double w_b = sa * da;
                dp[FREEIMG_RGBA_RED]   = fi_f_clamp_u8((w_s * sr + w_d * dr + w_b * br) * inv_oa * 255.0);
                dp[FREEIMG_RGBA_GREEN] = fi_f_clamp_u8((w_s * sg + w_d * dg + w_b * bg) * inv_oa * 255.0);
                dp[FREEIMG_RGBA_BLUE]  = fi_f_clamp_u8((w_s * sb + w_d * db + w_b * bb) * inv_oa * 255.0);
                if (dstep == 4) dp[FREEIMG_RGBA_ALPHA] = fi_f_clamp_u8(oa * 255.0);
            }
        }
    }
}

int freeimg_blend(freeimg_bitmap *dst,
                  const freeimg_bitmap *src,
                  int left,
                  int top,
                  freeimg_blend_mode mode,
                  double opacity) {
    fi_blend_ctx ctx;
    int dw, dh, sw, sh;
    int x0, y0, x1, y1;

    if (!dst || !src) return 0;
    if (freeimg_get_image_type(dst) != FREEIMG_TYPE_BITMAP ||
        freeimg_get_image_type(src) != FREEIMG_TYPE_BITMAP) return 0;
    ctx.dst_bpp = (int)freeimg_get_bpp(dst);
    ctx.src_bpp = (int)freeimg_get_bpp(src);
    if ((ctx.dst_bpp != 24 && ctx.dst_bpp != 32) ||
        (ctx.src_bpp != 24 && ctx.src_bpp != 32)) return 0;

    if (opacity < 0.0) opacity = 0.0;
    if (opacity > 1.0) opacity = 1.0;

    dw = (int)freeimg_get_width(dst);
    dh = (int)freeimg_get_height(dst);
    sw = (int)freeimg_get_width(src);
    sh = (int)freeimg_get_height(src);

    x0 = (left > 0) ? left : 0;
    y0 = (top > 0) ? top : 0;
    x1 = (left + sw < dw) ? (left + sw) : dw;
    y1 = (top + sh < dh) ? (top + sh) : dh;
    if (x1 <= x0 || y1 <= y0) return 1;

    ctx.dst = dst;
    ctx.src = src;
    ctx.dst_x0 = x0; ctx.dst_y0 = y0;
    ctx.src_x0 = x0 - left; ctx.src_y0 = y0 - top;
    ctx.cw = x1 - x0; ctx.ch = y1 - y0;
    ctx.dst_h = dh; ctx.src_h = sh;
    ctx.mode = mode;
    ctx.opacity = opacity;

    freeimg_threadpool_parallel_for(freeimg_get_threadpool(),
                                    (size_t)ctx.ch, 32,
                                    fi_blend_worker, &ctx);
    return 1;
}

/* =========================================================================
 * Group 2: Spatial Filters & Convolution
 * ========================================================================= */

typedef struct fi_gauss_ctx {
    const float *in_f;
    float       *out_f;
    int          w, h, nch;
    const double *k;
    int          radius;
} fi_gauss_ctx;

static void fi_gauss_h_worker(size_t start, size_t end, void *uctx) {
    const fi_gauss_ctx *ctx = (const fi_gauss_ctx *)uctx;
    int w = ctx->w, nch = ctx->nch, rad = ctx->radius;
    const double *k = ctx->k;
    size_t y;
    int x, c, i;

    for (y = start; y < end; y++) {
        const float *srow = ctx->in_f + y * (size_t)w * (size_t)nch;
        float *drow = ctx->out_f + y * (size_t)w * (size_t)nch;
        for (x = 0; x < w; x++) {
            double acc[4];
            acc[0] = acc[1] = acc[2] = acc[3] = 0.0;
            for (i = -rad; i <= rad; i++) {
                int sx = fi_f_clamp_int(x + i, 0, w - 1);
                double wgt = k[i + rad];
                const float *sp = srow + sx * nch;
                for (c = 0; c < nch; c++) acc[c] += (double)sp[c] * wgt;
            }
            for (c = 0; c < nch; c++) drow[x * nch + c] = (float)acc[c];
        }
    }
}

static void fi_gauss_v_worker(size_t start, size_t end, void *uctx) {
    const fi_gauss_ctx *ctx = (const fi_gauss_ctx *)uctx;
    int w = ctx->w, h = ctx->h, nch = ctx->nch, rad = ctx->radius;
    const double *k = ctx->k;
    size_t row_elems = (size_t)w * (size_t)nch;
    size_t y;
    int x, c, i;

    for (y = start; y < end; y++) {
        float *drow = ctx->out_f + y * row_elems;
        for (x = 0; x < w; x++) {
            double acc[4];
            acc[0] = acc[1] = acc[2] = acc[3] = 0.0;
            for (i = -rad; i <= rad; i++) {
                int sy = fi_f_clamp_int((int)y + i, 0, h - 1);
                double wgt = k[i + rad];
                const float *sp = ctx->in_f + (size_t)sy * row_elems + (size_t)x * (size_t)nch;
                for (c = 0; c < nch; c++) acc[c] += (double)sp[c] * wgt;
            }
            for (c = 0; c < nch; c++) drow[x * nch + c] = (float)acc[c];
        }
    }
}

freeimg_bitmap *freeimg_blur_gaussian(freeimg_bitmap *dib, double sigma) {
    freeimg_type ft;
    int w, h, bpp, nch, rad, klen, i, y, x, c;
    double *k;
    double ksum = 0.0;
    float *buf_a, *buf_b;
    fi_gauss_ctx ctx;
    freeimg_bitmap *out;

    if (!dib) return NULL;
    if (sigma <= 1e-4) return freeimg_clone(dib);

    ft = freeimg_get_image_type(dib);
    w = (int)freeimg_get_width(dib);
    h = (int)freeimg_get_height(dib);
    bpp = (int)freeimg_get_bpp(dib);
    if (w <= 0 || h <= 0) return NULL;

    if (ft == FREEIMG_TYPE_BITMAP) {
        if (bpp != 8 && bpp != 24 && bpp != 32) return NULL;
        nch = bpp / 8;
    } else if (ft == FREEIMG_TYPE_FLOAT) {
        nch = 1;
    } else if (ft == FREEIMG_TYPE_RGBF) {
        nch = 3;
    } else if (ft == FREEIMG_TYPE_RGBAF) {
        nch = 4;
    } else {
        return NULL;
    }

    rad = (int)ceil(3.0 * sigma);
    if (rad < 1) rad = 1;
    if (rad > 128) rad = 128;
    klen = 2 * rad + 1;

    k = (double *)g_freeimg_alloc.malloc_fn((size_t)klen * sizeof(double));
    buf_a = (float *)g_freeimg_alloc.malloc_fn((size_t)w * (size_t)h * (size_t)nch * sizeof(float));
    buf_b = (float *)g_freeimg_alloc.malloc_fn((size_t)w * (size_t)h * (size_t)nch * sizeof(float));
    if (!k || !buf_a || !buf_b) {
        g_freeimg_alloc.free_fn(k);
        g_freeimg_alloc.free_fn(buf_a);
        g_freeimg_alloc.free_fn(buf_b);
        return NULL;
    }

    for (i = -rad; i <= rad; i++) {
        double v = exp(-(double)(i * i) / (2.0 * sigma * sigma));
        k[i + rad] = v;
        ksum += v;
    }
    for (i = 0; i < klen; i++) k[i] /= ksum;

    /* Unpack source into float buffer (scanline order preserved) */
    for (y = 0; y < h; y++) {
        float *dst = buf_a + (size_t)y * (size_t)w * (size_t)nch;
        if (ft == FREEIMG_TYPE_BITMAP) {
            const fi_u8 *srow = freeimg_get_scanline(dib, (unsigned)y);
            for (x = 0; x < w * nch; x++) dst[x] = (float)srow[x];
        } else {
            const float *srow = (const float *)freeimg_get_scanline(dib, (unsigned)y);
            memcpy(dst, srow, (size_t)w * (size_t)nch * sizeof(float));
        }
    }

    ctx.w = w; ctx.h = h; ctx.nch = nch; ctx.k = k; ctx.radius = rad;
    ctx.in_f = buf_a; ctx.out_f = buf_b;
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)h, 32, fi_gauss_h_worker, &ctx);

    ctx.in_f = buf_b; ctx.out_f = buf_a;
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)h, 32, fi_gauss_v_worker, &ctx);

    out = (ft == FREEIMG_TYPE_BITMAP)
          ? freeimg_allocate(w, h, bpp, 0, 0, 0)
          : freeimg_allocate_t(ft, w, h, bpp, 0, 0, 0);
    if (out) {
        for (y = 0; y < h; y++) {
            const float *src = buf_a + (size_t)y * (size_t)w * (size_t)nch;
            if (ft == FREEIMG_TYPE_BITMAP) {
                fi_u8 *drow = freeimg_get_scanline(out, (unsigned)y);
                for (x = 0; x < w * nch; x++) drow[x] = fi_f_clamp_u8((double)src[x]);
            } else {
                float *drow = (float *)freeimg_get_scanline(out, (unsigned)y);
                for (c = 0; c < w * nch; c++) drow[c] = src[c];
            }
        }
        fi_f_copy_meta_and_palette(out, dib);
    }

    g_freeimg_alloc.free_fn(k);
    g_freeimg_alloc.free_fn(buf_a);
    g_freeimg_alloc.free_fn(buf_b);
    return out;
}

typedef struct fi_box_ctx {
    const fi_u8 *src;
    fi_u8       *dst;
    int          w, h, nch, radius;
} fi_box_ctx;

static void fi_box_h_worker(size_t start, size_t end, void *uctx) {
    const fi_box_ctx *ctx = (const fi_box_ctx *)uctx;
    int w = ctx->w, nch = ctx->nch, rad = ctx->radius;
    int klen = 2 * rad + 1;
    size_t row_bytes = (size_t)w * (size_t)nch;
    size_t y;
    int x, c, i;

    for (y = start; y < end; y++) {
        const fi_u8 *srow = ctx->src + y * row_bytes;
        fi_u8 *drow = ctx->dst + y * row_bytes;
        int sum[4];
        sum[0] = sum[1] = sum[2] = sum[3] = 0;
        for (i = -rad; i <= rad; i++) {
            int sx = fi_f_clamp_int(i, 0, w - 1);
            for (c = 0; c < nch; c++) sum[c] += (int)srow[sx * nch + c];
        }
        for (x = 0; x < w; x++) {
            int out_x, in_x;
            for (c = 0; c < nch; c++) {
                drow[x * nch + c] = (fi_u8)((sum[c] + (klen >> 1)) / klen);
            }
            out_x = fi_f_clamp_int(x - rad, 0, w - 1);
            in_x  = fi_f_clamp_int(x + rad + 1, 0, w - 1);
            for (c = 0; c < nch; c++) {
                sum[c] += (int)srow[in_x * nch + c] - (int)srow[out_x * nch + c];
            }
        }
    }
}

static void fi_box_v_worker(size_t start, size_t end, void *uctx) {
    const fi_box_ctx *ctx = (const fi_box_ctx *)uctx;
    int w = ctx->w, h = ctx->h, nch = ctx->nch, rad = ctx->radius;
    int klen = 2 * rad + 1;
    size_t row_bytes = (size_t)w * (size_t)nch;
    size_t x;
    int y, c, i;

    for (x = start; x < end; x++) {
        int sum[4];
        sum[0] = sum[1] = sum[2] = sum[3] = 0;
        for (i = -rad; i <= rad; i++) {
            int sy = fi_f_clamp_int(i, 0, h - 1);
            const fi_u8 *sp = ctx->src + (size_t)sy * row_bytes + x * (size_t)nch;
            for (c = 0; c < nch; c++) sum[c] += (int)sp[c];
        }
        for (y = 0; y < h; y++) {
            int out_y, in_y;
            fi_u8 *dp = ctx->dst + (size_t)y * row_bytes + x * (size_t)nch;
            for (c = 0; c < nch; c++) {
                dp[c] = (fi_u8)((sum[c] + (klen >> 1)) / klen);
            }
            out_y = fi_f_clamp_int(y - rad, 0, h - 1);
            in_y  = fi_f_clamp_int(y + rad + 1, 0, h - 1);
            for (c = 0; c < nch; c++) {
                sum[c] += (int)ctx->src[(size_t)in_y * row_bytes + x * (size_t)nch + (size_t)c]
                        - (int)ctx->src[(size_t)out_y * row_bytes + x * (size_t)nch + (size_t)c];
            }
        }
    }
}

freeimg_bitmap *freeimg_blur_box(freeimg_bitmap *dib, int radius) {
    int w, h, bpp, nch, y;
    fi_u8 *buf_a, *buf_b;
    fi_box_ctx ctx;
    freeimg_bitmap *out;

    if (!dib || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return NULL;
    if (radius <= 0) return freeimg_clone(dib);
    w = (int)freeimg_get_width(dib);
    h = (int)freeimg_get_height(dib);
    bpp = (int)freeimg_get_bpp(dib);
    if (w <= 0 || h <= 0 || (bpp != 8 && bpp != 24 && bpp != 32)) return NULL;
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

    ctx.w = w; ctx.h = h; ctx.nch = nch; ctx.radius = radius;
    ctx.src = buf_a; ctx.dst = buf_b;
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)h, 32, fi_box_h_worker, &ctx);

    ctx.src = buf_b; ctx.dst = buf_a;
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)w, 32, fi_box_v_worker, &ctx);

    out = freeimg_allocate(w, h, bpp, 0, 0, 0);
    if (out) {
        for (y = 0; y < h; y++) {
            memcpy(freeimg_get_scanline(out, (unsigned)y),
                   buf_a + (size_t)y * (size_t)w * (size_t)nch, (size_t)w * (size_t)nch);
        }
        fi_f_copy_meta_and_palette(out, dib);
    }

    g_freeimg_alloc.free_fn(buf_a);
    g_freeimg_alloc.free_fn(buf_b);
    return out;
}

typedef struct fi_usm_ctx {
    const freeimg_bitmap *src;
    const freeimg_bitmap *blur;
    freeimg_bitmap       *dst;
    int                   w, nch;
    double                amount;
    int                   threshold;
} fi_usm_ctx;

static void fi_usm_worker(size_t start, size_t end, void *uctx) {
    const fi_usm_ctx *ctx = (const fi_usm_ctx *)uctx;
    size_t y;
    int x, c;
    int nch = ctx->nch;
    int col_ch = (nch == 4) ? 3 : nch;

    for (y = start; y < end; y++) {
        const fi_u8 *sr = freeimg_get_scanline((freeimg_bitmap *)ctx->src, (unsigned)y);
        const fi_u8 *br = freeimg_get_scanline((freeimg_bitmap *)ctx->blur, (unsigned)y);
        fi_u8 *dr = freeimg_get_scanline(ctx->dst, (unsigned)y);
        for (x = 0; x < ctx->w; x++) {
            const fi_u8 *sp = sr + x * nch;
            const fi_u8 *bp = br + x * nch;
            fi_u8 *dp = dr + x * nch;
            for (c = 0; c < col_ch; c++) {
                int diff = (int)sp[c] - (int)bp[c];
                if (abs(diff) >= ctx->threshold) {
                    dp[c] = fi_f_clamp_u8((double)sp[c] + ctx->amount * (double)diff);
                } else {
                    dp[c] = sp[c];
                }
            }
            if (nch == 4) dp[FREEIMG_RGBA_ALPHA] = sp[FREEIMG_RGBA_ALPHA];
        }
    }
}

freeimg_bitmap *freeimg_unsharp_mask(freeimg_bitmap *dib, double sigma, double amount, int threshold) {
    freeimg_bitmap *blur, *out;
    fi_usm_ctx ctx;
    int w, h, bpp;

    if (!dib || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return NULL;
    bpp = (int)freeimg_get_bpp(dib);
    if (bpp != 8 && bpp != 24 && bpp != 32) return NULL;
    if (amount <= 0.0 || sigma <= 1e-4) return freeimg_clone(dib);
    if (threshold < 0) threshold = 0;

    blur = freeimg_blur_gaussian(dib, sigma);
    if (!blur) return NULL;
    w = (int)freeimg_get_width(dib);
    h = (int)freeimg_get_height(dib);
    out = freeimg_allocate(w, h, bpp, 0, 0, 0);
    if (!out) { freeimg_unload(blur); return NULL; }

    ctx.src = dib; ctx.blur = blur; ctx.dst = out;
    ctx.w = w; ctx.nch = bpp / 8;
    ctx.amount = amount; ctx.threshold = threshold;
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)h, 64, fi_usm_worker, &ctx);

    freeimg_unload(blur);
    fi_f_copy_meta_and_palette(out, dib);
    return out;
}

freeimg_bitmap *freeimg_sharpen(freeimg_bitmap *dib, double amount) {
    double k[9];
    if (!dib) return NULL;
    if (amount <= 0.0) return freeimg_clone(dib);
    k[0] = 0.0;      k[1] = -amount;           k[2] = 0.0;
    k[3] = -amount;  k[4] = 1.0 + 4.0 * amount; k[5] = -amount;
    k[6] = 0.0;      k[7] = -amount;           k[8] = 0.0;
    return freeimg_convolve(dib, k, 3, 3, 1.0, 0.0);
}

typedef struct fi_median_ctx {
    const freeimg_bitmap *src;
    freeimg_bitmap       *dst;
    int                   w, h, nch, radius;
} fi_median_ctx;

static fi_u8 fi_hist_median(const int hist[256], int half) {
    int acc = 0, i;
    for (i = 0; i < 256; i++) {
        acc += hist[i];
        if (acc > half) return (fi_u8)i;
    }
    return 255U;
}

static void fi_median_worker(size_t start, size_t end, void *uctx) {
    const fi_median_ctx *ctx = (const fi_median_ctx *)uctx;
    int w = ctx->w, h = ctx->h, nch = ctx->nch, rad = ctx->radius;
    int half = ((2 * rad + 1) * (2 * rad + 1)) / 2;
    size_t y;
    int x, dy, dx, c;

    for (y = start; y < end; y++) {
        int hist[4][256];
        fi_u8 *drow = freeimg_get_scanline(ctx->dst, (unsigned)y);
        memset(hist, 0, sizeof(hist));

        /* Initialize window at x = 0 */
        for (dy = -rad; dy <= rad; dy++) {
            int sy = fi_f_clamp_int((int)y + dy, 0, h - 1);
            const fi_u8 *srow = freeimg_get_scanline((freeimg_bitmap *)ctx->src, (unsigned)sy);
            for (dx = -rad; dx <= rad; dx++) {
                int sx = fi_f_clamp_int(dx, 0, w - 1);
                for (c = 0; c < nch; c++) hist[c][srow[sx * nch + c]]++;
            }
        }

        for (x = 0; x < w; x++) {
            int out_x, in_x;
            for (c = 0; c < nch; c++) {
                drow[x * nch + c] = fi_hist_median(hist[c], half);
            }
            if (x + 1 < w) {
                out_x = fi_f_clamp_int(x - rad, 0, w - 1);
                in_x  = fi_f_clamp_int(x + rad + 1, 0, w - 1);
                for (dy = -rad; dy <= rad; dy++) {
                    int sy = fi_f_clamp_int((int)y + dy, 0, h - 1);
                    const fi_u8 *srow = freeimg_get_scanline((freeimg_bitmap *)ctx->src, (unsigned)sy);
                    for (c = 0; c < nch; c++) {
                        hist[c][srow[out_x * nch + c]]--;
                        hist[c][srow[in_x * nch + c]]++;
                    }
                }
            }
        }
    }
}

freeimg_bitmap *freeimg_median_filter(freeimg_bitmap *dib, int radius) {
    fi_median_ctx ctx;
    freeimg_bitmap *out;
    int w, h, bpp;

    if (!dib || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return NULL;
    if (radius <= 0) return freeimg_clone(dib);
    if (radius > 32) radius = 32;
    w = (int)freeimg_get_width(dib);
    h = (int)freeimg_get_height(dib);
    bpp = (int)freeimg_get_bpp(dib);
    if (w <= 0 || h <= 0 || (bpp != 8 && bpp != 24 && bpp != 32)) return NULL;

    out = freeimg_allocate(w, h, bpp, 0, 0, 0);
    if (!out) return NULL;

    ctx.src = dib; ctx.dst = out;
    ctx.w = w; ctx.h = h; ctx.nch = bpp / 8; ctx.radius = radius;
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)h, 16, fi_median_worker, &ctx);
    fi_f_copy_meta_and_palette(out, dib);
    return out;
}

typedef struct fi_bilat_ctx {
    const freeimg_bitmap *src;
    freeimg_bitmap       *dst;
    int                   w, h, nch, radius;
    const double         *spatial;
    double                range_lut[766]; /* L1 sum of |dr|+|dg|+|db| up to 765 */
} fi_bilat_ctx;

static void fi_bilat_worker(size_t start, size_t end, void *uctx) {
    const fi_bilat_ctx *ctx = (const fi_bilat_ctx *)uctx;
    int w = ctx->w, h = ctx->h, nch = ctx->nch, rad = ctx->radius;
    int kside = 2 * rad + 1;
    int col_ch = (nch == 4) ? 3 : nch;
    size_t y;
    int x, dy, dx, c;

    for (y = start; y < end; y++) {
        const fi_u8 *crow = freeimg_get_scanline((freeimg_bitmap *)ctx->src, (unsigned)y);
        fi_u8 *drow = freeimg_get_scanline(ctx->dst, (unsigned)y);
        for (x = 0; x < w; x++) {
            const fi_u8 *cp = crow + x * nch;
            double acc[3];
            double wsum = 0.0;
            acc[0] = acc[1] = acc[2] = 0.0;

            for (dy = -rad; dy <= rad; dy++) {
                int sy = fi_f_clamp_int((int)y + dy, 0, h - 1);
                const fi_u8 *srow = freeimg_get_scanline((freeimg_bitmap *)ctx->src, (unsigned)sy);
                const double *sp_row = ctx->spatial + (dy + rad) * kside;
                for (dx = -rad; dx <= rad; dx++) {
                    int sx = fi_f_clamp_int(x + dx, 0, w - 1);
                    const fi_u8 *sp = srow + sx * nch;
                    int diff = 0;
                    double wgt;
                    for (c = 0; c < col_ch; c++) diff += abs((int)sp[c] - (int)cp[c]);
                    if (col_ch == 1) diff *= 3;
                    wgt = sp_row[dx + rad] * ctx->range_lut[diff];
                    for (c = 0; c < col_ch; c++) acc[c] += (double)sp[c] * wgt;
                    wsum += wgt;
                }
            }
            if (wsum > 1e-12) {
                for (c = 0; c < col_ch; c++) drow[x * nch + c] = fi_f_clamp_u8(acc[c] / wsum);
            } else {
                for (c = 0; c < col_ch; c++) drow[x * nch + c] = cp[c];
            }
            if (nch == 4) drow[x * 4 + FREEIMG_RGBA_ALPHA] = cp[FREEIMG_RGBA_ALPHA];
        }
    }
}

freeimg_bitmap *freeimg_bilateral_filter(freeimg_bitmap *dib, double sigma_spatial, double sigma_range) {
    fi_bilat_ctx ctx;
    freeimg_bitmap *out;
    double *spatial;
    int w, h, bpp, rad, kside, dy, dx, i;
    double denom_s, denom_r;

    if (!dib || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return NULL;
    if (sigma_spatial <= 1e-4 || sigma_range <= 1e-4) return freeimg_clone(dib);
    w = (int)freeimg_get_width(dib);
    h = (int)freeimg_get_height(dib);
    bpp = (int)freeimg_get_bpp(dib);
    if (w <= 0 || h <= 0 || (bpp != 8 && bpp != 24 && bpp != 32)) return NULL;

    rad = (int)ceil(2.0 * sigma_spatial);
    if (rad < 1) rad = 1;
    if (rad > 16) rad = 16;
    kside = 2 * rad + 1;

    spatial = (double *)g_freeimg_alloc.malloc_fn((size_t)kside * (size_t)kside * sizeof(double));
    if (!spatial) return NULL;

    denom_s = 2.0 * sigma_spatial * sigma_spatial;
    for (dy = -rad; dy <= rad; dy++) {
        for (dx = -rad; dx <= rad; dx++) {
            spatial[(dy + rad) * kside + (dx + rad)] = exp(-(double)(dx * dx + dy * dy) / denom_s);
        }
    }
    denom_r = 2.0 * (sigma_range * 3.0) * (sigma_range * 3.0);
    for (i = 0; i <= 765; i++) {
        ctx.range_lut[i] = exp(-(double)(i * i) / denom_r);
    }

    out = freeimg_allocate(w, h, bpp, 0, 0, 0);
    if (!out) { g_freeimg_alloc.free_fn(spatial); return NULL; }

    ctx.src = dib; ctx.dst = out;
    ctx.w = w; ctx.h = h; ctx.nch = bpp / 8; ctx.radius = rad;
    ctx.spatial = spatial;
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)h, 16, fi_bilat_worker, &ctx);

    g_freeimg_alloc.free_fn(spatial);
    fi_f_copy_meta_and_palette(out, dib);
    return out;
}

typedef struct fi_conv_ctx {
    const freeimg_bitmap *src;
    freeimg_bitmap       *dst;
    const double         *kernel;
    int                   w, h, nch, kw, kh;
    double                inv_div, bias;
} fi_conv_ctx;

static void fi_conv_worker(size_t start, size_t end, void *uctx) {
    const fi_conv_ctx *ctx = (const fi_conv_ctx *)uctx;
    int w = ctx->w, h = ctx->h, nch = ctx->nch;
    int col_ch = (nch == 4) ? 3 : nch;
    int hx = ctx->kw / 2, hy = ctx->kh / 2;
    size_t y;
    int x, ky, kx, c;

    for (y = start; y < end; y++) {
        /* Top-down y corresponds to scanline (h - 1 - y) */
        const fi_u8 *crow = freeimg_get_scanline((freeimg_bitmap *)ctx->src, (unsigned)(h - 1 - (int)y));
        fi_u8 *drow = freeimg_get_scanline(ctx->dst, (unsigned)(h - 1 - (int)y));
        for (x = 0; x < w; x++) {
            double acc[3];
            acc[0] = acc[1] = acc[2] = 0.0;
            for (ky = 0; ky < ctx->kh; ky++) {
                int sy = fi_f_clamp_int((int)y + ky - hy, 0, h - 1);
                const fi_u8 *srow = freeimg_get_scanline((freeimg_bitmap *)ctx->src, (unsigned)(h - 1 - sy));
                const double *kr = ctx->kernel + ky * ctx->kw;
                for (kx = 0; kx < ctx->kw; kx++) {
                    int sx = fi_f_clamp_int(x + kx - hx, 0, w - 1);
                    double kv = kr[kx];
                    const fi_u8 *sp = srow + sx * nch;
                    for (c = 0; c < col_ch; c++) acc[c] += (double)sp[c] * kv;
                }
            }
            for (c = 0; c < col_ch; c++) {
                drow[x * nch + c] = fi_f_clamp_u8(acc[c] * ctx->inv_div + ctx->bias);
            }
            if (nch == 4) drow[x * 4 + FREEIMG_RGBA_ALPHA] = crow[x * 4 + FREEIMG_RGBA_ALPHA];
        }
    }
}

freeimg_bitmap *freeimg_convolve(freeimg_bitmap *dib,
                                 const double *kernel,
                                 int kw, int kh,
                                 double divisor,
                                 double bias) {
    fi_conv_ctx ctx;
    freeimg_bitmap *out;
    int w, h, bpp, i;

    if (!dib || !kernel || kw <= 0 || kh <= 0) return NULL;
    if (freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return NULL;
    w = (int)freeimg_get_width(dib);
    h = (int)freeimg_get_height(dib);
    bpp = (int)freeimg_get_bpp(dib);
    if (w <= 0 || h <= 0 || (bpp != 8 && bpp != 24 && bpp != 32)) return NULL;

    if (fabs(divisor) < 1e-12) {
        double sum = 0.0;
        for (i = 0; i < kw * kh; i++) sum += kernel[i];
        divisor = (fabs(sum) > 1e-12) ? sum : 1.0;
    }

    out = freeimg_allocate(w, h, bpp, 0, 0, 0);
    if (!out) return NULL;

    ctx.src = dib; ctx.dst = out; ctx.kernel = kernel;
    ctx.w = w; ctx.h = h; ctx.nch = bpp / 8;
    ctx.kw = kw; ctx.kh = kh;
    ctx.inv_div = 1.0 / divisor;
    ctx.bias = bias;
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)h, 32, fi_conv_worker, &ctx);
    fi_f_copy_meta_and_palette(out, dib);
    return out;
}

typedef struct fi_edge_ctx {
    const fi_u8 *lum;
    fi_u8       *out;
    float       *mag;
    fi_u8       *dir;
    int          w, h;
    freeimg_edge_method method;
} fi_edge_ctx;

static void fi_edge_worker(size_t start, size_t end, void *uctx) {
    const fi_edge_ctx *ctx = (const fi_edge_ctx *)uctx;
    int w = ctx->w, h = ctx->h;
    size_t y;
    int x;

    for (y = start; y < end; y++) {
        int ym1 = fi_f_clamp_int((int)y - 1, 0, h - 1);
        int yp1 = fi_f_clamp_int((int)y + 1, 0, h - 1);
        const fi_u8 *r0 = ctx->lum + (size_t)ym1 * (size_t)w;
        const fi_u8 *r1 = ctx->lum + y * (size_t)w;
        const fi_u8 *r2 = ctx->lum + (size_t)yp1 * (size_t)w;
        for (x = 0; x < w; x++) {
            int xm1 = fi_f_clamp_int(x - 1, 0, w - 1);
            int xp1 = fi_f_clamp_int(x + 1, 0, w - 1);
            double gx = 0.0, gy = 0.0, g;

            if (ctx->method == FREEIMG_EDGE_LAPLACIAN) {
                g = fabs((double)r0[x] + (double)r2[x] + (double)r1[xm1] + (double)r1[xp1] - 4.0 * (double)r1[x]);
                ctx->out[y * (size_t)w + (size_t)x] = fi_f_clamp_u8(g);
            } else if (ctx->method == FREEIMG_EDGE_SCHARR) {
                gx = -3.0 * r0[xm1] + 3.0 * r0[xp1] - 10.0 * r1[xm1] + 10.0 * r1[xp1] - 3.0 * r2[xm1] + 3.0 * r2[xp1];
                gy = -3.0 * r0[xm1] - 10.0 * r0[x] - 3.0 * r0[xp1] + 3.0 * r2[xm1] + 10.0 * r2[x] + 3.0 * r2[xp1];
                g = sqrt(gx * gx + gy * gy) * (1.0 / 16.0);
                ctx->out[y * (size_t)w + (size_t)x] = fi_f_clamp_u8(g);
            } else {
                /* Sobel (also gradient pass for Canny) */
                gx = -(double)r0[xm1] + (double)r0[xp1] - 2.0 * r1[xm1] + 2.0 * r1[xp1] - (double)r2[xm1] + (double)r2[xp1];
                gy = -(double)r0[xm1] - 2.0 * r0[x] - (double)r0[xp1] + (double)r2[xm1] + 2.0 * r2[x] + (double)r2[xp1];
                g = sqrt(gx * gx + gy * gy);
                if (ctx->method == FREEIMG_EDGE_CANNY) {
                    double ang = atan2(gy, gx) * (180.0 / 3.14159265358979323846);
                    fi_u8 sector;
                    if (ang < 0.0) ang += 180.0;
                    if (ang < 22.5 || ang >= 157.5) sector = 0U;
                    else if (ang < 67.5) sector = 1U;
                    else if (ang < 112.5) sector = 2U;
                    else sector = 3U;
                    ctx->mag[y * (size_t)w + (size_t)x] = (float)g;
                    ctx->dir[y * (size_t)w + (size_t)x] = sector;
                } else {
                    ctx->out[y * (size_t)w + (size_t)x] = fi_f_clamp_u8(g * 0.5);
                }
            }
        }
    }
}

freeimg_bitmap *freeimg_edge_detect(freeimg_bitmap *dib, freeimg_edge_method method) {
    int w = 0, h = 0, y, x;
    fi_u8 *lum = NULL, *edge_buf = NULL;
    freeimg_bitmap *out = NULL;
    fi_edge_ctx ctx;

    if (!dib) return NULL;

    if (method == FREEIMG_EDGE_CANNY) {
        freeimg_bitmap *sm = freeimg_blur_gaussian(dib, 1.2);
        if (!sm) return NULL;
        lum = fi_f_extract_luma(sm, &w, &h);
        freeimg_unload(sm);
    } else {
        lum = fi_f_extract_luma(dib, &w, &h);
    }
    if (!lum) return NULL;

    edge_buf = (fi_u8 *)g_freeimg_alloc.calloc_fn((size_t)w * (size_t)h, 1);
    if (!edge_buf) { g_freeimg_alloc.free_fn(lum); return NULL; }

    memset(&ctx, 0, sizeof(ctx));
    ctx.lum = lum; ctx.out = edge_buf;
    ctx.w = w; ctx.h = h; ctx.method = method;

    if (method == FREEIMG_EDGE_CANNY) {
        float *mag = (float *)g_freeimg_alloc.malloc_fn((size_t)w * (size_t)h * sizeof(float));
        float *nms = (float *)g_freeimg_alloc.calloc_fn((size_t)w * (size_t)h, sizeof(float));
        fi_u8 *dir = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)w * (size_t)h);
        int *stack = (int *)g_freeimg_alloc.malloc_fn((size_t)w * (size_t)h * sizeof(int));
        if (mag && nms && dir && stack) {
            float max_m = 0.0f;
            float hi_th, lo_th;
            size_t top = 0, total = (size_t)w * (size_t)h;
            ctx.mag = mag; ctx.dir = dir;
            freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)h, 32, fi_edge_worker, &ctx);

            /* Non-maximum suppression */
            for (y = 1; y < h - 1; y++) {
                for (x = 1; x < w - 1; x++) {
                    size_t idx = (size_t)y * (size_t)w + (size_t)x;
                    float m = mag[idx];
                    float m1 = 0.0f, m2 = 0.0f;
                    switch (dir[idx]) {
                        case 0U: m1 = mag[idx - 1]; m2 = mag[idx + 1]; break;
                        case 1U: m1 = mag[idx - (size_t)w + 1]; m2 = mag[idx + (size_t)w - 1]; break;
                        case 2U: m1 = mag[idx - (size_t)w]; m2 = mag[idx + (size_t)w]; break;
                        default: m1 = mag[idx - (size_t)w - 1]; m2 = mag[idx + (size_t)w + 1]; break;
                    }
                    if (m >= m1 && m >= m2) {
                        nms[idx] = m;
                        if (m > max_m) max_m = m;
                    }
                }
            }
            hi_th = (max_m > 1.0f) ? (max_m * 0.20f) : 1.0f;
            lo_th = hi_th * 0.40f;

            for (y = 1; y < h - 1; y++) {
                for (x = 1; x < w - 1; x++) {
                    size_t idx = (size_t)y * (size_t)w + (size_t)x;
                    if (nms[idx] >= hi_th) {
                        edge_buf[idx] = 255U;
                        stack[top++] = (int)idx;
                    }
                }
            }
            while (top > 0) {
                int cur = stack[--top];
                int cy = cur / w;
                int cx = cur % w;
                int dy, dx;
                for (dy = -1; dy <= 1; dy++) {
                    for (dx = -1; dx <= 1; dx++) {
                        int ny = cy + dy, nx = cx + dx;
                        if (ny > 0 && ny < h - 1 && nx > 0 && nx < w - 1) {
                            size_t nidx = (size_t)ny * (size_t)w + (size_t)nx;
                            if (edge_buf[nidx] == 0U && nms[nidx] >= lo_th && top < total) {
                                edge_buf[nidx] = 255U;
                                stack[top++] = (int)nidx;
                            }
                        }
                    }
                }
            }
        }
        g_freeimg_alloc.free_fn(mag);
        g_freeimg_alloc.free_fn(nms);
        g_freeimg_alloc.free_fn(dir);
        g_freeimg_alloc.free_fn(stack);
    } else {
        freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)h, 32, fi_edge_worker, &ctx);
    }

    out = freeimg_allocate(w, h, 8, 0, 0, 0);
    if (out) {
        fi_f_init_grey_palette(out);
        for (y = 0; y < h; y++) {
            memcpy(freeimg_get_scanline(out, (unsigned)(h - 1 - y)),
                   edge_buf + (size_t)y * (size_t)w, (size_t)w);
        }
    }

    g_freeimg_alloc.free_fn(lum);
    g_freeimg_alloc.free_fn(edge_buf);
    return out;
}

/* =========================================================================
 * Group 3: Color Grading & Auto-Enhancement
 * ========================================================================= */

static double fi_hue_to_rgb(double p, double q, double t) {
    if (t < 0.0) t += 1.0;
    if (t > 1.0) t -= 1.0;
    if (t < 1.0 / 6.0) return p + (q - p) * 6.0 * t;
    if (t < 0.5) return q;
    if (t < 2.0 / 3.0) return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
    return p;
}

typedef struct fi_hsl_ctx {
    freeimg_bitmap *dib;
    int             w, nch;
    double          dh, ds, dl;
} fi_hsl_ctx;

static void fi_hsl_worker(size_t start, size_t end, void *uctx) {
    const fi_hsl_ctx *ctx = (const fi_hsl_ctx *)uctx;
    int w = ctx->w, nch = ctx->nch;
    size_t y;
    int x;

    for (y = start; y < end; y++) {
        fi_u8 *row = freeimg_get_scanline(ctx->dib, (unsigned)y);
        for (x = 0; x < w; x++) {
            fi_u8 *p = row + x * nch;
            double r = (double)p[FREEIMG_RGBA_RED] / 255.0;
            double g = (double)p[FREEIMG_RGBA_GREEN] / 255.0;
            double b = (double)p[FREEIMG_RGBA_BLUE] / 255.0;
            double mx = (r > g) ? ((r > b) ? r : b) : ((g > b) ? g : b);
            double mn = (r < g) ? ((r < b) ? r : b) : ((g < b) ? g : b);
            double h = 0.0, s = 0.0, l = 0.5 * (mx + mn);
            double d = mx - mn;

            if (d > 1e-8) {
                s = (l > 0.5) ? (d / (2.0 - mx - mn)) : (d / (mx + mn));
                if (mx == r) h = (g - b) / d + ((g < b) ? 6.0 : 0.0);
                else if (mx == g) h = (b - r) / d + 2.0;
                else h = (r - g) / d + 4.0;
                h /= 6.0;
            }

            h = fmod(h + ctx->dh, 1.0);
            if (h < 0.0) h += 1.0;
            if (ctx->ds >= 0.0) s = s + (1.0 - s) * ctx->ds;
            else s = s * (1.0 + ctx->ds);
            if (s < 0.0) s = 0.0; else if (s > 1.0) s = 1.0;

            l += ctx->dl;
            if (l < 0.0) l = 0.0; else if (l > 1.0) l = 1.0;

            if (s <= 1e-8) {
                r = g = b = l;
            } else {
                double q = (l < 0.5) ? (l * (1.0 + s)) : (l + s - l * s);
                double pp = 2.0 * l - q;
                r = fi_hue_to_rgb(pp, q, h + 1.0 / 3.0);
                g = fi_hue_to_rgb(pp, q, h);
                b = fi_hue_to_rgb(pp, q, h - 1.0 / 3.0);
            }
            p[FREEIMG_RGBA_RED]   = fi_f_clamp_u8(r * 255.0);
            p[FREEIMG_RGBA_GREEN] = fi_f_clamp_u8(g * 255.0);
            p[FREEIMG_RGBA_BLUE]  = fi_f_clamp_u8(b * 255.0);
        }
    }
}

int freeimg_adjust_hsl(freeimg_bitmap *dib, double hue_deg, double sat_pct, double light_pct) {
    fi_hsl_ctx ctx;
    int bpp;
    if (!dib || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    bpp = (int)freeimg_get_bpp(dib);
    if (bpp != 24 && bpp != 32) return 0;

    ctx.dib = dib;
    ctx.w = (int)freeimg_get_width(dib);
    ctx.nch = bpp / 8;
    ctx.dh = hue_deg / 360.0;
    ctx.ds = sat_pct / 100.0;
    if (ctx.ds < -1.0) ctx.ds = -1.0; else if (ctx.ds > 1.0) ctx.ds = 1.0;
    ctx.dl = light_pct / 100.0;
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(),
                                    (size_t)freeimg_get_height(dib), 64,
                                    fi_hsl_worker, &ctx);
    return 1;
}

typedef struct fi_vib_ctx {
    freeimg_bitmap *dib;
    int             w, nch;
    double          amt;
} fi_vib_ctx;

static void fi_vib_worker(size_t start, size_t end, void *uctx) {
    const fi_vib_ctx *ctx = (const fi_vib_ctx *)uctx;
    int w = ctx->w, nch = ctx->nch;
    size_t y;
    int x;
    for (y = start; y < end; y++) {
        fi_u8 *row = freeimg_get_scanline(ctx->dib, (unsigned)y);
        for (x = 0; x < w; x++) {
            fi_u8 *p = row + x * nch;
            double r = (double)p[FREEIMG_RGBA_RED];
            double g = (double)p[FREEIMG_RGBA_GREEN];
            double b = (double)p[FREEIMG_RGBA_BLUE];
            double mx = (r > g) ? ((r > b) ? r : b) : ((g > b) ? g : b);
            double avg = (r + g + b) / 3.0;
            double sat = (mx > 0.0) ? ((mx - ((r < g) ? ((r < b) ? r : b) : ((g < b) ? g : b))) / 255.0) : 0.0;
            /* Dampen warm skin-tone range slightly on positive boost */
            double skin_damp = (ctx->amt > 0.0 && r > g && g > b) ? 0.65 : 1.0;
            double boost = ctx->amt * (1.0 - sat) * skin_damp;
            p[FREEIMG_RGBA_RED]   = fi_f_clamp_u8(r + (r - avg) * boost);
            p[FREEIMG_RGBA_GREEN] = fi_f_clamp_u8(g + (g - avg) * boost);
            p[FREEIMG_RGBA_BLUE]  = fi_f_clamp_u8(b + (b - avg) * boost);
        }
    }
}

int freeimg_adjust_vibrance(freeimg_bitmap *dib, double amount) {
    fi_vib_ctx ctx;
    int bpp;
    if (!dib || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    bpp = (int)freeimg_get_bpp(dib);
    if (bpp != 24 && bpp != 32) return 0;
    if (amount < -100.0) amount = -100.0;
    if (amount > 100.0) amount = 100.0;
    ctx.dib = dib;
    ctx.w = (int)freeimg_get_width(dib);
    ctx.nch = bpp / 8;
    ctx.amt = amount / 100.0;
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(),
                                    (size_t)freeimg_get_height(dib), 64,
                                    fi_vib_worker, &ctx);
    return 1;
}

typedef struct fi_wb_ctx {
    freeimg_bitmap *dib;
    int             w, nch;
    double          gr, gg, gb;
} fi_wb_ctx;

static void fi_wb_worker(size_t start, size_t end, void *uctx) {
    const fi_wb_ctx *ctx = (const fi_wb_ctx *)uctx;
    int w = ctx->w, nch = ctx->nch;
    size_t y;
    int x;
    for (y = start; y < end; y++) {
        fi_u8 *row = freeimg_get_scanline(ctx->dib, (unsigned)y);
        for (x = 0; x < w; x++) {
            fi_u8 *p = row + x * nch;
            p[FREEIMG_RGBA_RED]   = fi_f_clamp_u8((double)p[FREEIMG_RGBA_RED] * ctx->gr);
            p[FREEIMG_RGBA_GREEN] = fi_f_clamp_u8((double)p[FREEIMG_RGBA_GREEN] * ctx->gg);
            p[FREEIMG_RGBA_BLUE]  = fi_f_clamp_u8((double)p[FREEIMG_RGBA_BLUE] * ctx->gb);
        }
    }
}

int freeimg_adjust_white_balance(freeimg_bitmap *dib, double temp, double tint) {
    fi_wb_ctx ctx;
    int bpp;
    double t, tn, lum_norm;
    if (!dib || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    bpp = (int)freeimg_get_bpp(dib);
    if (bpp != 24 && bpp != 32) return 0;

    t  = (temp < -100.0 ? -100.0 : (temp > 100.0 ? 100.0 : temp)) / 100.0;
    tn = (tint < -100.0 ? -100.0 : (tint > 100.0 ? 100.0 : tint)) / 100.0;

    ctx.gr = 1.0 + 0.35 * t + 0.15 * tn;
    ctx.gg = 1.0 - 0.25 * tn;
    ctx.gb = 1.0 - 0.35 * t + 0.15 * tn;
    if (ctx.gr < 0.1) ctx.gr = 0.1;
    if (ctx.gg < 0.1) ctx.gg = 0.1;
    if (ctx.gb < 0.1) ctx.gb = 0.1;

    lum_norm = 0.299 * ctx.gr + 0.587 * ctx.gg + 0.114 * ctx.gb;
    if (lum_norm > 1e-6) {
        ctx.gr /= lum_norm;
        ctx.gg /= lum_norm;
        ctx.gb /= lum_norm;
    }

    ctx.dib = dib;
    ctx.w = (int)freeimg_get_width(dib);
    ctx.nch = bpp / 8;
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(),
                                    (size_t)freeimg_get_height(dib), 64,
                                    fi_wb_worker, &ctx);
    return 1;
}

int freeimg_auto_white_balance(freeimg_bitmap *dib) {
    fi_wb_ctx ctx;
    int w, h, bpp, nch, y, x;
    double sr = 0.0, sg = 0.0, sb = 0.0, avg;
    size_t cnt = 0;

    if (!dib || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    bpp = (int)freeimg_get_bpp(dib);
    if (bpp != 24 && bpp != 32) return 0;
    w = (int)freeimg_get_width(dib);
    h = (int)freeimg_get_height(dib);
    nch = bpp / 8;

    for (y = 0; y < h; y++) {
        const fi_u8 *row = freeimg_get_scanline(dib, (unsigned)y);
        for (x = 0; x < w; x++) {
            const fi_u8 *p = row + x * nch;
            /* Ignore clipped pure black/white pixels for robust Gray-World */
            if (p[FREEIMG_RGBA_RED] < 252U && p[FREEIMG_RGBA_GREEN] < 252U &&
                p[FREEIMG_RGBA_BLUE] < 252U &&
                (p[FREEIMG_RGBA_RED] > 3U || p[FREEIMG_RGBA_GREEN] > 3U || p[FREEIMG_RGBA_BLUE] > 3U)) {
                sr += (double)p[FREEIMG_RGBA_RED];
                sg += (double)p[FREEIMG_RGBA_GREEN];
                sb += (double)p[FREEIMG_RGBA_BLUE];
                cnt++;
            }
        }
    }
    if (cnt == 0) return 1;
    sr /= (double)cnt; sg /= (double)cnt; sb /= (double)cnt;
    avg = (sr + sg + sb) / 3.0;
    if (sr < 1.0) sr = 1.0;
    if (sg < 1.0) sg = 1.0;
    if (sb < 1.0) sb = 1.0;

    ctx.dib = dib; ctx.w = w; ctx.nch = nch;
    ctx.gr = avg / sr; ctx.gg = avg / sg; ctx.gb = avg / sb;
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)h, 64, fi_wb_worker, &ctx);
    return 1;
}

static void fi_build_stretch_lut(const fi_u32 hist[256], size_t total, double clip_pct, fi_u8 lut[256]) {
    size_t clip = (size_t)((double)total * clip_pct / 100.0);
    size_t acc = 0;
    int lo = 0, hi = 255, i;

    for (i = 0; i < 256; i++) {
        acc += (size_t)hist[i];
        if (acc > clip) { lo = i; break; }
    }
    acc = 0;
    for (i = 255; i >= 0; i--) {
        acc += (size_t)hist[i];
        if (acc > clip) { hi = i; break; }
    }
    if (hi <= lo) {
        for (i = 0; i < 256; i++) lut[i] = (fi_u8)i;
        return;
    }
    for (i = 0; i < 256; i++) {
        if (i <= lo) lut[i] = 0U;
        else if (i >= hi) lut[i] = 255U;
        else lut[i] = fi_f_clamp_u8((double)(i - lo) * 255.0 / (double)(hi - lo));
    }
}

int freeimg_auto_levels(freeimg_bitmap *dib, double clip_pct) {
    int w, h, bpp, nch, y, x;
    size_t total;
    fi_u32 hr[256], hg[256], hb[256];
    fi_u8 lr[256], lg[256], lb[256];

    if (!dib || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    bpp = (int)freeimg_get_bpp(dib);
    if (bpp != 8 && bpp != 24 && bpp != 32) return 0;
    w = (int)freeimg_get_width(dib);
    h = (int)freeimg_get_height(dib);
    total = (size_t)w * (size_t)h;
    if (total == 0) return 0;
    if (clip_pct < 0.0) clip_pct = 0.0;
    if (clip_pct > 25.0) clip_pct = 25.0;

    memset(hr, 0, sizeof(hr));
    memset(hg, 0, sizeof(hg));
    memset(hb, 0, sizeof(hb));

    if (bpp == 8) {
        for (y = 0; y < h; y++) {
            const fi_u8 *row = freeimg_get_scanline(dib, (unsigned)y);
            for (x = 0; x < w; x++) hr[row[x]]++;
        }
        fi_build_stretch_lut(hr, total, clip_pct, lr);
        for (y = 0; y < h; y++) {
            fi_u8 *row = freeimg_get_scanline(dib, (unsigned)y);
            for (x = 0; x < w; x++) row[x] = lr[row[x]];
        }
        return 1;
    }

    nch = bpp / 8;
    for (y = 0; y < h; y++) {
        const fi_u8 *row = freeimg_get_scanline(dib, (unsigned)y);
        for (x = 0; x < w; x++) {
            const fi_u8 *p = row + x * nch;
            hr[p[FREEIMG_RGBA_RED]]++;
            hg[p[FREEIMG_RGBA_GREEN]]++;
            hb[p[FREEIMG_RGBA_BLUE]]++;
        }
    }
    fi_build_stretch_lut(hr, total, clip_pct, lr);
    fi_build_stretch_lut(hg, total, clip_pct, lg);
    fi_build_stretch_lut(hb, total, clip_pct, lb);

    for (y = 0; y < h; y++) {
        fi_u8 *row = freeimg_get_scanline(dib, (unsigned)y);
        for (x = 0; x < w; x++) {
            fi_u8 *p = row + x * nch;
            p[FREEIMG_RGBA_RED]   = lr[p[FREEIMG_RGBA_RED]];
            p[FREEIMG_RGBA_GREEN] = lg[p[FREEIMG_RGBA_GREEN]];
            p[FREEIMG_RGBA_BLUE]  = lb[p[FREEIMG_RGBA_BLUE]];
        }
    }
    return 1;
}

int freeimg_equalize_histogram(freeimg_bitmap *dib) {
    int w, h, bpp, nch, y, x, i;
    fi_u32 hist[256];
    fi_u8 lut[256];
    fi_u32 cdf = 0, cdf_min = 0, total;

    if (!dib || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    bpp = (int)freeimg_get_bpp(dib);
    if (bpp != 8 && bpp != 24 && bpp != 32) return 0;
    w = (int)freeimg_get_width(dib);
    h = (int)freeimg_get_height(dib);
    total = (fi_u32)((size_t)w * (size_t)h);
    if (total == 0U) return 0;

    memset(hist, 0, sizeof(hist));
    if (bpp == 8) {
        for (y = 0; y < h; y++) {
            const fi_u8 *row = freeimg_get_scanline(dib, (unsigned)y);
            for (x = 0; x < w; x++) hist[row[x]]++;
        }
    } else {
        nch = bpp / 8;
        for (y = 0; y < h; y++) {
            const fi_u8 *row = freeimg_get_scanline(dib, (unsigned)y);
            for (x = 0; x < w; x++) {
                const fi_u8 *p = row + x * nch;
                fi_u8 lum = (fi_u8)((77U * (unsigned)p[FREEIMG_RGBA_RED] +
                                     150U * (unsigned)p[FREEIMG_RGBA_GREEN] +
                                     29U * (unsigned)p[FREEIMG_RGBA_BLUE] + 128U) >> 8);
                hist[lum]++;
            }
        }
    }

    for (i = 0; i < 256; i++) {
        if (hist[i] > 0U) { cdf_min = hist[i]; break; }
    }
    for (i = 0; i < 256; i++) {
        cdf += hist[i];
        if (total > cdf_min && cdf >= cdf_min) {
            lut[i] = fi_f_clamp_u8((double)(cdf - cdf_min) * 255.0 / (double)(total - cdf_min));
        } else {
            lut[i] = (fi_u8)i;
        }
    }

    if (bpp == 8) {
        for (y = 0; y < h; y++) {
            fi_u8 *row = freeimg_get_scanline(dib, (unsigned)y);
            for (x = 0; x < w; x++) row[x] = lut[row[x]];
        }
    } else {
        nch = bpp / 8;
        for (y = 0; y < h; y++) {
            fi_u8 *row = freeimg_get_scanline(dib, (unsigned)y);
            for (x = 0; x < w; x++) {
                fi_u8 *p = row + x * nch;
                double r = (double)p[FREEIMG_RGBA_RED];
                double g = (double)p[FREEIMG_RGBA_GREEN];
                double b = (double)p[FREEIMG_RGBA_BLUE];
                double old_y = 0.299 * r + 0.587 * g + 0.114 * b;
                double cb = -0.168736 * r - 0.331264 * g + 0.500000 * b;
                double cr =  0.500000 * r - 0.418688 * g - 0.081312 * b;
                double new_y = (double)lut[fi_f_clamp_u8(old_y)];
                p[FREEIMG_RGBA_RED]   = fi_f_clamp_u8(new_y + 1.402000 * cr);
                p[FREEIMG_RGBA_GREEN] = fi_f_clamp_u8(new_y - 0.344136 * cb - 0.714136 * cr);
                p[FREEIMG_RGBA_BLUE]  = fi_f_clamp_u8(new_y + 1.772000 * cb);
            }
        }
    }
    return 1;
}

int freeimg_clahe(freeimg_bitmap *dib, double clip_limit, int tile_size) {
    int w, h, bpp, nch, tx_cnt, ty_cnt, tx, ty, y, x, i;
    fi_u8 *lum = NULL;
    fi_u8 *tile_luts = NULL;

    if (!dib || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    bpp = (int)freeimg_get_bpp(dib);
    if (bpp != 8 && bpp != 24 && bpp != 32) return 0;
    w = (int)freeimg_get_width(dib);
    h = (int)freeimg_get_height(dib);
    if (w <= 0 || h <= 0) return 0;
    if (tile_size <= 0) tile_size = 64;
    if (tile_size < 8) tile_size = 8;
    if (clip_limit <= 0.0) clip_limit = 2.5;

    tx_cnt = (w + tile_size - 1) / tile_size;
    ty_cnt = (h + tile_size - 1) / tile_size;
    if (tx_cnt < 1) tx_cnt = 1;
    if (ty_cnt < 1) ty_cnt = 1;

    lum = fi_f_extract_luma(dib, &w, &h);
    tile_luts = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)tx_cnt * (size_t)ty_cnt * 256U);
    if (!lum || !tile_luts) {
        g_freeimg_alloc.free_fn(lum);
        g_freeimg_alloc.free_fn(tile_luts);
        return 0;
    }

    /* Build clipped & redistributed CDF LUT for each tile */
    for (ty = 0; ty < ty_cnt; ty++) {
        int y0 = (ty * h) / ty_cnt;
        int y1 = ((ty + 1) * h) / ty_cnt;
        for (tx = 0; tx < tx_cnt; tx++) {
            int x0 = (tx * w) / tx_cnt;
            int x1 = ((tx + 1) * w) / tx_cnt;
            fi_u32 hist[256];
            fi_u32 n_pix = (fi_u32)((y1 - y0) * (x1 - x0));
            fi_u32 cap, excess = 0, add, rem, cdf = 0;
            fi_u8 *lut = tile_luts + ((size_t)ty * (size_t)tx_cnt + (size_t)tx) * 256U;

            memset(hist, 0, sizeof(hist));
            for (y = y0; y < y1; y++) {
                const fi_u8 *lr = lum + (size_t)y * (size_t)w;
                for (x = x0; x < x1; x++) hist[lr[x]]++;
            }
            cap = (fi_u32)(clip_limit * (double)n_pix / 256.0);
            if (cap < 1U) cap = 1U;
            for (i = 0; i < 256; i++) {
                if (hist[i] > cap) {
                    excess += hist[i] - cap;
                    hist[i] = cap;
                }
            }
            add = excess / 256U;
            rem = excess % 256U;
            for (i = 0; i < 256; i++) {
                hist[i] += add + (((fi_u32)i < rem) ? 1U : 0U);
            }
            for (i = 0; i < 256; i++) {
                cdf += hist[i];
                lut[i] = (n_pix > 0U) ? fi_f_clamp_u8((double)cdf * 255.0 / (double)n_pix) : (fi_u8)i;
            }
        }
    }

    /* Bilinearly interpolate tile LUTs per pixel */
    nch = bpp / 8;
    for (y = 0; y < h; y++) {
        double fy = ((double)y + 0.5) * (double)ty_cnt / (double)h - 0.5;
        int ty0 = (int)floor(fy);
        int ty1 = ty0 + 1;
        double wy = fy - (double)ty0;
        fi_u8 *row = freeimg_get_scanline(dib, (unsigned)(h - 1 - y));
        const fi_u8 *lr = lum + (size_t)y * (size_t)w;

        if (ty0 < 0) { ty0 = 0; ty1 = 0; wy = 0.0; }
        else if (ty1 >= ty_cnt) { ty0 = ty_cnt - 1; ty1 = ty_cnt - 1; wy = 0.0; }

        for (x = 0; x < w; x++) {
            double fx = ((double)x + 0.5) * (double)tx_cnt / (double)w - 0.5;
            int tx0 = (int)floor(fx);
            int tx1 = tx0 + 1;
            double wx = fx - (double)tx0;
            fi_u8 lv = lr[x];
            double v00, v10, v01, v11, new_y;

            if (tx0 < 0) { tx0 = 0; tx1 = 0; wx = 0.0; }
            else if (tx1 >= tx_cnt) { tx0 = tx_cnt - 1; tx1 = tx_cnt - 1; wx = 0.0; }

            v00 = (double)tile_luts[((size_t)ty0 * (size_t)tx_cnt + (size_t)tx0) * 256U + lv];
            v10 = (double)tile_luts[((size_t)ty0 * (size_t)tx_cnt + (size_t)tx1) * 256U + lv];
            v01 = (double)tile_luts[((size_t)ty1 * (size_t)tx_cnt + (size_t)tx0) * 256U + lv];
            v11 = (double)tile_luts[((size_t)ty1 * (size_t)tx_cnt + (size_t)tx1) * 256U + lv];
            new_y = (1.0 - wy) * ((1.0 - wx) * v00 + wx * v10) +
                    wy * ((1.0 - wx) * v01 + wx * v11);

            if (bpp == 8) {
                row[x] = fi_f_clamp_u8(new_y);
            } else {
                fi_u8 *p = row + x * nch;
                double r = (double)p[FREEIMG_RGBA_RED];
                double g = (double)p[FREEIMG_RGBA_GREEN];
                double b = (double)p[FREEIMG_RGBA_BLUE];
                double cb = -0.168736 * r - 0.331264 * g + 0.500000 * b;
                double cr =  0.500000 * r - 0.418688 * g - 0.081312 * b;
                p[FREEIMG_RGBA_RED]   = fi_f_clamp_u8(new_y + 1.402000 * cr);
                p[FREEIMG_RGBA_GREEN] = fi_f_clamp_u8(new_y - 0.344136 * cb - 0.714136 * cr);
                p[FREEIMG_RGBA_BLUE]  = fi_f_clamp_u8(new_y + 1.772000 * cb);
            }
        }
    }

    g_freeimg_alloc.free_fn(lum);
    g_freeimg_alloc.free_fn(tile_luts);
    return 1;
}

typedef struct fi_cmat_ctx {
    freeimg_bitmap *dib;
    int             w, nch;
    double          m[20];
} fi_cmat_ctx;

static void fi_cmat_worker(size_t start, size_t end, void *uctx) {
    const fi_cmat_ctx *ctx = (const fi_cmat_ctx *)uctx;
    const double *m = ctx->m;
    int w = ctx->w, nch = ctx->nch;
    size_t y;
    int x;

    for (y = start; y < end; y++) {
        fi_u8 *row = freeimg_get_scanline(ctx->dib, (unsigned)y);
        for (x = 0; x < w; x++) {
            fi_u8 *p = row + x * nch;
            double r = (double)p[FREEIMG_RGBA_RED];
            double g = (double)p[FREEIMG_RGBA_GREEN];
            double b = (double)p[FREEIMG_RGBA_BLUE];
            double a = (nch == 4) ? (double)p[FREEIMG_RGBA_ALPHA] : 255.0;
            double nr = m[0] * r + m[1] * g + m[2] * b + m[3] * a + m[4] * 255.0;
            double ng = m[5] * r + m[6] * g + m[7] * b + m[8] * a + m[9] * 255.0;
            double nb = m[10] * r + m[11] * g + m[12] * b + m[13] * a + m[14] * 255.0;
            p[FREEIMG_RGBA_RED]   = fi_f_clamp_u8(nr);
            p[FREEIMG_RGBA_GREEN] = fi_f_clamp_u8(ng);
            p[FREEIMG_RGBA_BLUE]  = fi_f_clamp_u8(nb);
            if (nch == 4) {
                double na = m[15] * r + m[16] * g + m[17] * b + m[18] * a + m[19] * 255.0;
                p[FREEIMG_RGBA_ALPHA] = fi_f_clamp_u8(na);
            }
        }
    }
}

int freeimg_color_matrix(freeimg_bitmap *dib, const double matrix[20]) {
    fi_cmat_ctx ctx;
    int bpp;
    if (!dib || !matrix || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    bpp = (int)freeimg_get_bpp(dib);
    if (bpp != 24 && bpp != 32) return 0;

    ctx.dib = dib;
    ctx.w = (int)freeimg_get_width(dib);
    ctx.nch = bpp / 8;
    memcpy(ctx.m, matrix, sizeof(ctx.m));
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(),
                                    (size_t)freeimg_get_height(dib), 64,
                                    fi_cmat_worker, &ctx);
    return 1;
}

int freeimg_sepia(freeimg_bitmap *dib, double strength) {
    double s, t;
    double m[20];
    if (!dib) return 0;
    if (strength < 0.0) strength = 0.0;
    if (strength > 1.0) strength = 1.0;
    s = strength;
    t = 1.0 - s;
    m[0]  = t + 0.393 * s; m[1]  = 0.769 * s;     m[2]  = 0.189 * s;     m[3]  = 0.0; m[4]  = 0.0;
    m[5]  = 0.349 * s;     m[6]  = t + 0.686 * s; m[7]  = 0.168 * s;     m[8]  = 0.0; m[9]  = 0.0;
    m[10] = 0.272 * s;     m[11] = 0.534 * s;     m[12] = t + 0.131 * s; m[13] = 0.0; m[14] = 0.0;
    m[15] = 0.0;           m[16] = 0.0;           m[17] = 0.0;           m[18] = 1.0; m[19] = 0.0;
    return freeimg_color_matrix(dib, m);
}

int freeimg_posterize(freeimg_bitmap *dib, int levels) {
    fi_u8 lut[256];
    int i, w, h, bpp, nch, y, x;
    if (!dib || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    bpp = (int)freeimg_get_bpp(dib);
    if (bpp != 8 && bpp != 24 && bpp != 32) return 0;
    if (levels < 2) levels = 2;
    if (levels > 255) levels = 255;

    for (i = 0; i < 256; i++) {
        int q = (i * (levels - 1) + 127) / 255;
        lut[i] = (fi_u8)((q * 255 + ((levels - 1) >> 1)) / (levels - 1));
    }

    w = (int)freeimg_get_width(dib);
    h = (int)freeimg_get_height(dib);
    nch = bpp / 8;
    for (y = 0; y < h; y++) {
        fi_u8 *row = freeimg_get_scanline(dib, (unsigned)y);
        if (bpp == 8) {
            for (x = 0; x < w; x++) row[x] = lut[row[x]];
        } else {
            for (x = 0; x < w; x++) {
                fi_u8 *p = row + x * nch;
                p[FREEIMG_RGBA_RED]   = lut[p[FREEIMG_RGBA_RED]];
                p[FREEIMG_RGBA_GREEN] = lut[p[FREEIMG_RGBA_GREEN]];
                p[FREEIMG_RGBA_BLUE]  = lut[p[FREEIMG_RGBA_BLUE]];
            }
        }
    }
    return 1;
}

typedef struct fi_vig_ctx {
    freeimg_bitmap *dib;
    int             w, h, nch;
    double          strength, radius;
} fi_vig_ctx;

static void fi_vig_worker(size_t start, size_t end, void *uctx) {
    const fi_vig_ctx *ctx = (const fi_vig_ctx *)uctx;
    int w = ctx->w, h = ctx->h, nch = ctx->nch;
    double cx = 0.5 * (double)(w - 1);
    double cy = 0.5 * (double)(h - 1);
    double max_r = sqrt(cx * cx + cy * cy);
    size_t y;
    int x;

    if (max_r < 1.0) max_r = 1.0;
    for (y = start; y < end; y++) {
        double dy = ((double)y - cy) / max_r;
        fi_u8 *row = freeimg_get_scanline(ctx->dib, (unsigned)y);
        for (x = 0; x < w; x++) {
            double dx = ((double)x - cx) / max_r;
            double dist = sqrt(dx * dx + dy * dy);
            double t = dist / ctx->radius;
            double f;
            if (t <= 0.0) f = 1.0;
            else {
                double fall = (t >= 1.0) ? 1.0 : (t * t * (3.0 - 2.0 * t));
                f = 1.0 - ctx->strength * fall;
                if (f < 0.0) f = 0.0;
            }
            if (nch == 1) {
                row[x] = fi_f_clamp_u8((double)row[x] * f);
            } else {
                fi_u8 *p = row + x * nch;
                p[FREEIMG_RGBA_RED]   = fi_f_clamp_u8((double)p[FREEIMG_RGBA_RED] * f);
                p[FREEIMG_RGBA_GREEN] = fi_f_clamp_u8((double)p[FREEIMG_RGBA_GREEN] * f);
                p[FREEIMG_RGBA_BLUE]  = fi_f_clamp_u8((double)p[FREEIMG_RGBA_BLUE] * f);
            }
        }
    }
}

int freeimg_vignette(freeimg_bitmap *dib, double strength, double radius) {
    fi_vig_ctx ctx;
    int bpp;
    if (!dib || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    bpp = (int)freeimg_get_bpp(dib);
    if (bpp != 8 && bpp != 24 && bpp != 32) return 0;
    if (strength < 0.0) strength = 0.0;
    if (strength > 1.0) strength = 1.0;
    if (radius <= 0.05) radius = 0.05;

    ctx.dib = dib;
    ctx.w = (int)freeimg_get_width(dib);
    ctx.h = (int)freeimg_get_height(dib);
    ctx.nch = bpp / 8;
    ctx.strength = strength;
    ctx.radius = radius;
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)ctx.h, 64, fi_vig_worker, &ctx);
    return 1;
}
