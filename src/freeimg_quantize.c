/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_quantize.c
 * @brief Thresholding, Floyd-Steinberg & ordered dithering, and color
 *        quantizers (Wu 3D variance box-splitting, NeuQuant neural network,
 *        and hash-accelerated LFP lossless quantizer).
 */

#include "freeimg_quantize.h"
#include "freeimg_bitmap.h"
#include "freeimg_convert.h"
#include "freeimg_alloc.h"
#include "core/fi_arena.h"
#include "core/fi_htab.h"
#include <math.h>
#include <string.h>

/* =========================================================================
 * Threshold & Dithering (1-bit Output)
 * ========================================================================= */
static freeimg_bitmap *fi_alloc_1bit_bw(unsigned int w, unsigned int h, const freeimg_bitmap *src)
{
    freeimg_bitmap *dst = freeimg_allocate((int)w, (int)h, 1, 0, 0, 0);
    freeimg_rgbquad *pal;
    if (dst == NULL) {
        return NULL;
    }
    pal = freeimg_get_palette(dst);
    pal[0].red = pal[0].green = pal[0].blue = 0U;   pal[0].reserved = 0U;
    pal[1].red = pal[1].green = pal[1].blue = 255U; pal[1].reserved = 0U;
    fi_bitmap_copy_header_meta(dst, src);
    return dst;
}

freeimg_bitmap EXPORT *freeimg_threshold(freeimg_bitmap *dib, fi_u8 threshold)
{
    freeimg_bitmap *grey;
    freeimg_bitmap *dst;
    unsigned int w, h, y, x;

    if (dib == NULL) return NULL;
    grey = (freeimg_get_image_type(dib) == FREEIMG_TYPE_BITMAP &&
            freeimg_get_bpp(dib) == 8U &&
            freeimg_get_color_type(dib) == FREEIMG_COLOR_MINISBLACK)
           ? dib : freeimg_convert_to_greyscale(dib);
    if (grey == NULL) return NULL;

    w = freeimg_get_width(grey);
    h = freeimg_get_height(grey);
    dst = fi_alloc_1bit_bw(w, h, dib);
    if (dst == NULL) {
        if (grey != dib) freeimg_unload(grey);
        return NULL;
    }

    for (y = 0; y < h; y++) {
        const fi_u8 *s = freeimg_get_scanline(grey, (int)y);
        fi_u8 *d = freeimg_get_scanline(dst, (int)y);
        for (x = 0; x < w; x++) {
            if (s[x] >= threshold) {
                d[x >> 3] |= (fi_u8)(0x80U >> (x & 7U));
            }
        }
    }
    if (grey != dib) freeimg_unload(grey);
    return dst;
}

static unsigned int fi_bayer_val(unsigned int x, unsigned int y, unsigned int n)
{
    unsigned int v = 0U;
    unsigned int mask = n >> 1;
    while (mask > 0U) {
        unsigned int bx = (x & mask) ? 1U : 0U;
        unsigned int by = (y & mask) ? 1U : 0U;
        unsigned int q = (by << 1) | (bx ^ by);
        v = (v << 2) | q;
        mask >>= 1;
    }
    return v;
}

static const fi_u8 g_cluster6[6][6] = {
    { 34, 25, 21, 17, 29, 33 },
    { 30, 13,  9,  5, 12, 24 },
    { 18,  6,  1,  0,  8, 20 },
    { 14, 10,  2,  3,  4, 16 },
    { 26, 15,  7, 11, 19, 28 },
    { 35, 31, 22, 23, 27, 32 }
};

static const fi_u8 g_cluster8[8][8] = {
    { 24, 10, 12, 26, 35, 47, 49, 37 },
    {  8,  0,  2, 14, 45, 59, 61, 51 },
    { 22,  6,  4, 16, 43, 57, 63, 53 },
    { 30, 20, 18, 28, 33, 41, 55, 39 },
    { 34, 46, 48, 36, 25, 11, 13, 27 },
    { 44, 58, 60, 50,  9,  1,  3, 15 },
    { 42, 56, 62, 52, 23,  7,  5, 17 },
    { 32, 40, 54, 38, 31, 21, 19, 29 }
};

freeimg_bitmap EXPORT *freeimg_dither(freeimg_bitmap *dib, freeimg_dither_algo algorithm)
{
    freeimg_bitmap *grey;
    freeimg_bitmap *dst;
    unsigned int w, h, y, x;

    if (dib == NULL) return NULL;
    grey = (freeimg_get_image_type(dib) == FREEIMG_TYPE_BITMAP &&
            freeimg_get_bpp(dib) == 8U &&
            freeimg_get_color_type(dib) == FREEIMG_COLOR_MINISBLACK)
           ? dib : freeimg_convert_to_greyscale(dib);
    if (grey == NULL) return NULL;

    w = freeimg_get_width(grey);
    h = freeimg_get_height(grey);
    dst = fi_alloc_1bit_bw(w, h, dib);
    if (dst == NULL) {
        if (grey != dib) freeimg_unload(grey);
        return NULL;
    }

    if (algorithm == FREEIMG_DITHER_FS) {
        /* Floyd-Steinberg two-row error diffusion buffer */
        int *err_cur  = (int *)g_freeimg_alloc.calloc_fn((size_t)w + 2, sizeof(int));
        int *err_next = (int *)g_freeimg_alloc.calloc_fn((size_t)w + 2, sizeof(int));
        if (err_cur == NULL || err_next == NULL) {
            g_freeimg_alloc.free_fn(err_cur);
            g_freeimg_alloc.free_fn(err_next);
            freeimg_unload(dst);
            if (grey != dib) freeimg_unload(grey);
            return NULL;
        }
        for (y = 0; y < h; y++) {
            const fi_u8 *s = freeimg_get_scanline(grey, (int)y);
            fi_u8 *d = freeimg_get_scanline(dst, (int)y);
            int *tmp;
            memset(err_next, 0, ((size_t)w + 2) * sizeof(int));
            for (x = 0; x < w; x++) {
                int val = (int)s[x] + (err_cur[x + 1] >> 4);
                int out = (val >= 128) ? 255 : 0;
                int err = val - out;
                if (out) {
                    d[x >> 3] |= (fi_u8)(0x80U >> (x & 7U));
                }
                err_cur[x + 2]  += err * 7;
                err_next[x]     += err * 3;
                err_next[x + 1] += err * 5;
                err_next[x + 2] += err * 1;
            }
            tmp = err_cur; err_cur = err_next; err_next = tmp;
        }
        g_freeimg_alloc.free_fn(err_cur);
        g_freeimg_alloc.free_fn(err_next);
    } else {
        for (y = 0; y < h; y++) {
            const fi_u8 *s = freeimg_get_scanline(grey, (int)y);
            fi_u8 *d = freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++) {
                unsigned int thr = 128U;
                switch (algorithm) {
                    case FREEIMG_DITHER_BAYER4X4:
                        thr = (fi_bayer_val(x & 3U, y & 3U, 4U) * 255U) / 16U;
                        break;
                    case FREEIMG_DITHER_BAYER8X8:
                        thr = (fi_bayer_val(x & 7U, y & 7U, 8U) * 255U) / 64U;
                        break;
                    case FREEIMG_DITHER_BAYER16X16:
                        thr = (fi_bayer_val(x & 15U, y & 15U, 16U) * 255U) / 256U;
                        break;
                    case FREEIMG_DITHER_CLUSTER6X6:
                        thr = ((unsigned int)g_cluster6[y % 6U][x % 6U] * 255U) / 36U;
                        break;
                    case FREEIMG_DITHER_CLUSTER8X8:
                    case FREEIMG_DITHER_CLUSTER16X16:
                    default:
                        thr = ((unsigned int)g_cluster8[y & 7U][x & 7U] * 255U) / 64U;
                        break;
                }
                if ((unsigned int)s[x] > thr) {
                    d[x >> 3] |= (fi_u8)(0x80U >> (x & 7U));
                }
            }
        }
    }

    if (grey != dib) freeimg_unload(grey);
    return dst;
}

/* =========================================================================
 * LFP: O(1) Hash-Table Lossless Fast Pseudo-Quantizer (<= palette_size colors)
 * ========================================================================= */
static freeimg_bitmap *fi_quant_lfp(freeimg_bitmap *src, int palette_size,
                                    int reserve_size, const freeimg_rgbquad *reserve_pal)
{
    fi_htab *ht;
    freeimg_bitmap *dst;
    freeimg_rgbquad *pal;
    unsigned int w = freeimg_get_width(src);
    unsigned int h = freeimg_get_height(src);
    unsigned int y, x;
    int next_idx = 0;
    int i;

    ht = fi_htab_init(521, fi_hash_u32_key, fi_cmp_ptr);
    if (ht == NULL) return NULL;

    dst = freeimg_allocate((int)w, (int)h, 8, 0, 0, 0);
    if (dst == NULL) {
        fi_htab_kill(ht, NULL, NULL);
        return NULL;
    }
    pal = freeimg_get_palette(dst);

    for (i = 0; i < reserve_size && i < palette_size; i++) {
        fi_u32 rgb = ((fi_u32)reserve_pal[i].red << 16) |
                     ((fi_u32)reserve_pal[i].green << 8) |
                     ((fi_u32)reserve_pal[i].blue);
        pal[next_idx] = reserve_pal[i];
        fi_htab_insert(ht, (void *)(size_t)(rgb + 1U), (void *)(size_t)(next_idx + 1), NULL);
        next_idx++;
    }

    for (y = 0; y < h; y++) {
        const fi_u8 *s = freeimg_get_scanline(src, (int)y);
        fi_u8 *d = freeimg_get_scanline(dst, (int)y);
        for (x = 0; x < w; x++, s += 3) {
            fi_u32 rgb = ((fi_u32)s[FREEIMG_RGBA_RED] << 16) |
                         ((fi_u32)s[FREEIMG_RGBA_GREEN] << 8) |
                         ((fi_u32)s[FREEIMG_RGBA_BLUE]);
            void *v = fi_htab_search(ht, (void *)(size_t)(rgb + 1U));
            if (v != NULL) {
                d[x] = (fi_u8)((size_t)v - 1);
            } else {
                if (next_idx >= palette_size) {
                    fi_htab_kill(ht, NULL, NULL);
                    freeimg_unload(dst);
                    return NULL; /* Too many unique colors for LFP */
                }
                pal[next_idx].red      = s[FREEIMG_RGBA_RED];
                pal[next_idx].green    = s[FREEIMG_RGBA_GREEN];
                pal[next_idx].blue     = s[FREEIMG_RGBA_BLUE];
                pal[next_idx].reserved = 0U;
                fi_htab_insert(ht, (void *)(size_t)(rgb + 1U), (void *)(size_t)(next_idx + 1), NULL);
                d[x] = (fi_u8)next_idx;
                next_idx++;
            }
        }
    }

    fi_htab_kill(ht, NULL, NULL);
    fi_bitmap_copy_header_meta(dst, src);
    return dst;
}

/* =========================================================================
 * Xiaolin Wu 3D Variance-Minimizing Color Quantizer (Arena-Backed)
 * ========================================================================= */
#define WU_IDX(r, g, b) (((r) << 10) + ((r) << 6) + (r) + ((g) << 5) + (g) + (b))
#define WU_SIZE         (33 * 33 * 33)

typedef struct fi_wu_box {
    int r0, r1;
    int g0, g1;
    int b0, b1;
    int vol;
} fi_wu_box;

typedef struct fi_wu_ctx {
    long  *wt;
    long  *mr;
    long  *mg;
    long  *mb;
    float *m2;
} fi_wu_ctx;

static long fi_wu_vol(const fi_wu_box *c, const long *m)
{
    return (m[WU_IDX(c->r1, c->g1, c->b1)]
          - m[WU_IDX(c->r1, c->g1, c->b0)]
          - m[WU_IDX(c->r1, c->g0, c->b1)]
          + m[WU_IDX(c->r1, c->g0, c->b0)]
          - m[WU_IDX(c->r0, c->g1, c->b1)]
          + m[WU_IDX(c->r0, c->g1, c->b0)]
          + m[WU_IDX(c->r0, c->g0, c->b1)]
          - m[WU_IDX(c->r0, c->g0, c->b0)]);
}

static long fi_wu_bottom(const fi_wu_box *c, int dir, const long *m)
{
    if (dir == 2) { /* R */
        return (-m[WU_IDX(c->r0, c->g1, c->b1)] + m[WU_IDX(c->r0, c->g1, c->b0)]
                + m[WU_IDX(c->r0, c->g0, c->b1)] - m[WU_IDX(c->r0, c->g0, c->b0)]);
    }
    if (dir == 1) { /* G */
        return (-m[WU_IDX(c->r1, c->g0, c->b1)] + m[WU_IDX(c->r1, c->g0, c->b0)]
                + m[WU_IDX(c->r0, c->g0, c->b1)] - m[WU_IDX(c->r0, c->g0, c->b0)]);
    }
    return (-m[WU_IDX(c->r1, c->g1, c->b0)] + m[WU_IDX(c->r1, c->g0, c->b0)]
            + m[WU_IDX(c->r0, c->g1, c->b0)] - m[WU_IDX(c->r0, c->g0, c->b0)]);
}

static long fi_wu_top(const fi_wu_box *c, int dir, int pos, const long *m)
{
    if (dir == 2) {
        return (m[WU_IDX(pos, c->g1, c->b1)] - m[WU_IDX(pos, c->g1, c->b0)]
              - m[WU_IDX(pos, c->g0, c->b1)] + m[WU_IDX(pos, c->g0, c->b0)]);
    }
    if (dir == 1) {
        return (m[WU_IDX(c->r1, pos, c->b1)] - m[WU_IDX(c->r1, pos, c->b0)]
              - m[WU_IDX(c->r0, pos, c->b1)] + m[WU_IDX(c->r0, pos, c->b0)]);
    }
    return (m[WU_IDX(c->r1, c->g1, pos)] - m[WU_IDX(c->r1, c->g0, pos)]
          - m[WU_IDX(c->r0, c->g1, pos)] + m[WU_IDX(c->r0, c->g0, pos)]);
}

static float fi_wu_var(const fi_wu_ctx *ctx, const fi_wu_box *c)
{
    float dr = (float)fi_wu_vol(c, ctx->mr);
    float dg = (float)fi_wu_vol(c, ctx->mg);
    float db = (float)fi_wu_vol(c, ctx->mb);
    float xx = ctx->m2[WU_IDX(c->r1, c->g1, c->b1)]
             - ctx->m2[WU_IDX(c->r1, c->g1, c->b0)]
             - ctx->m2[WU_IDX(c->r1, c->g0, c->b1)]
             + ctx->m2[WU_IDX(c->r1, c->g0, c->b0)]
             - ctx->m2[WU_IDX(c->r0, c->g1, c->b1)]
             + ctx->m2[WU_IDX(c->r0, c->g1, c->b0)]
             + ctx->m2[WU_IDX(c->r0, c->g0, c->b1)]
             - ctx->m2[WU_IDX(c->r0, c->g0, c->b0)];
    long w = fi_wu_vol(c, ctx->wt);
    if (w <= 0) return 0.0f;
    return xx - (dr * dr + dg * dg + db * db) / (float)w;
}

static float fi_wu_maximize(const fi_wu_ctx *ctx, const fi_wu_box *c, int dir,
                            int first, int last, int *cut,
                            long whole_r, long whole_g, long whole_b, long whole_w)
{
    long base_r = fi_wu_bottom(c, dir, ctx->mr);
    long base_g = fi_wu_bottom(c, dir, ctx->mg);
    long base_b = fi_wu_bottom(c, dir, ctx->mb);
    long base_w = fi_wu_bottom(c, dir, ctx->wt);
    float maxv = 0.0f;
    int i;

    *cut = -1;
    for (i = first; i < last; i++) {
        long half_r = base_r + fi_wu_top(c, dir, i, ctx->mr);
        long half_g = base_g + fi_wu_top(c, dir, i, ctx->mg);
        long half_b = base_b + fi_wu_top(c, dir, i, ctx->mb);
        long half_w = base_w + fi_wu_top(c, dir, i, ctx->wt);
        float temp;

        if (half_w == 0) continue;
        temp = ((float)half_r * half_r + (float)half_g * half_g + (float)half_b * half_b) / (float)half_w;

        half_r = whole_r - half_r;
        half_g = whole_g - half_g;
        half_b = whole_b - half_b;
        half_w = whole_w - half_w;
        if (half_w == 0) continue;
        temp += ((float)half_r * half_r + (float)half_g * half_g + (float)half_b * half_b) / (float)half_w;

        if (temp > maxv) {
            maxv = temp;
            *cut = i;
        }
    }
    return maxv;
}

static int fi_wu_cut(const fi_wu_ctx *ctx, fi_wu_box *set1, fi_wu_box *set2)
{
    int cutr, cutg, cutb;
    long wr = fi_wu_vol(set1, ctx->mr);
    long wg = fi_wu_vol(set1, ctx->mg);
    long wb = fi_wu_vol(set1, ctx->mb);
    long ww = fi_wu_vol(set1, ctx->wt);
    float maxr = fi_wu_maximize(ctx, set1, 2, set1->r0 + 1, set1->r1, &cutr, wr, wg, wb, ww);
    float maxg = fi_wu_maximize(ctx, set1, 1, set1->g0 + 1, set1->g1, &cutg, wr, wg, wb, ww);
    float maxb = fi_wu_maximize(ctx, set1, 0, set1->b0 + 1, set1->b1, &cutb, wr, wg, wb, ww);
    int dir;

    if (maxr >= maxg && maxr >= maxb) {
        dir = 2;
        if (cutr < 0) return 0;
    } else if (maxg >= maxr && maxg >= maxb) {
        dir = 1;
        if (cutg < 0) return 0;
    } else {
        dir = 0;
        if (cutb < 0) return 0;
    }

    set2->r1 = set1->r1;
    set2->g1 = set1->g1;
    set2->b1 = set1->b1;
    if (dir == 2) {
        set2->r0 = set1->r1 = cutr;
        set2->g0 = set1->g0;
        set2->b0 = set1->b0;
    } else if (dir == 1) {
        set2->g0 = set1->g1 = cutg;
        set2->r0 = set1->r0;
        set2->b0 = set1->b0;
    } else {
        set2->b0 = set1->b1 = cutb;
        set2->r0 = set1->r0;
        set2->g0 = set1->g0;
    }
    set1->vol = (set1->r1 - set1->r0) * (set1->g1 - set1->g0) * (set1->b1 - set1->b0);
    set2->vol = (set2->r1 - set2->r0) * (set2->g1 - set2->g0) * (set2->b1 - set2->b0);
    return 1;
}

static freeimg_bitmap *fi_quant_wu(freeimg_bitmap *src, int palette_size,
                                   int reserve_size, const freeimg_rgbquad *reserve_pal)
{
    fi_arena *arena;
    fi_wu_ctx ctx;
    fi_u8 *tag_lut;
    fi_wu_box cube[256];
    float vv[256];
    unsigned int w = freeimg_get_width(src);
    unsigned int h = freeimg_get_height(src);
    unsigned int y, x;
    int r, g, b;
    int max_colors = palette_size - reserve_size;
    int next = 0, i, k;
    freeimg_bitmap *dst;
    freeimg_rgbquad *pal;

    if (max_colors < 2) max_colors = 2;
    if (max_colors > 256) max_colors = 256;

    arena = fi_arena_init(1024 * 1024, 1);
    if (arena == NULL) return NULL;

    ctx.wt  = (long *)fi_arena_calloc(arena, WU_SIZE, sizeof(long));
    ctx.mr  = (long *)fi_arena_calloc(arena, WU_SIZE, sizeof(long));
    ctx.mg  = (long *)fi_arena_calloc(arena, WU_SIZE, sizeof(long));
    ctx.mb  = (long *)fi_arena_calloc(arena, WU_SIZE, sizeof(long));
    ctx.m2  = (float *)fi_arena_calloc(arena, WU_SIZE, sizeof(float));
    tag_lut = (fi_u8 *)fi_arena_calloc(arena, WU_SIZE, sizeof(fi_u8));
    if (ctx.wt == NULL || ctx.mr == NULL || ctx.mg == NULL ||
        ctx.mb == NULL || ctx.m2 == NULL || tag_lut == NULL) {
        fi_arena_kill(arena);
        return NULL;
    }

    /* 1. Build 3D histogram */
    for (y = 0; y < h; y++) {
        const fi_u8 *s = freeimg_get_scanline(src, (int)y);
        for (x = 0; x < w; x++, s += 3) {
            int cr = s[FREEIMG_RGBA_RED];
            int cg = s[FREEIMG_RGBA_GREEN];
            int cb = s[FREEIMG_RGBA_BLUE];
            int idx = WU_IDX((cr >> 3) + 1, (cg >> 3) + 1, (cb >> 3) + 1);
            ctx.wt[idx]++;
            ctx.mr[idx] += cr;
            ctx.mg[idx] += cg;
            ctx.mb[idx] += cb;
            ctx.m2[idx] += (float)(cr * cr + cg * cg + cb * cb);
        }
    }

    /* 2. Compute 3D cumulative moments */
    for (r = 1; r <= 32; r++) {
        long area_w[33], area_r[33], area_g[33], area_b[33];
        float area_2[33];
        memset(area_w, 0, sizeof(area_w));
        memset(area_r, 0, sizeof(area_r));
        memset(area_g, 0, sizeof(area_g));
        memset(area_b, 0, sizeof(area_b));
        memset(area_2, 0, sizeof(area_2));
        for (g = 1; g <= 32; g++) {
            long lw = 0, lr = 0, lg = 0, lb = 0;
            float l2 = 0.0f;
            for (b = 1; b <= 32; b++) {
                int i1 = WU_IDX(r, g, b);
                int i0 = WU_IDX(r - 1, g, b);
                lw += ctx.wt[i1]; lr += ctx.mr[i1]; lg += ctx.mg[i1]; lb += ctx.mb[i1]; l2 += ctx.m2[i1];
                area_w[b] += lw; area_r[b] += lr; area_g[b] += lg; area_b[b] += lb; area_2[b] += l2;
                ctx.wt[i1] = ctx.wt[i0] + area_w[b];
                ctx.mr[i1] = ctx.mr[i0] + area_r[b];
                ctx.mg[i1] = ctx.mg[i0] + area_g[b];
                ctx.mb[i1] = ctx.mb[i0] + area_b[b];
                ctx.m2[i1] = ctx.m2[i0] + area_2[b];
            }
        }
    }

    /* 3. Recursive variance-minimizing box splitting */
    cube[0].r0 = cube[0].g0 = cube[0].b0 = 0;
    cube[0].r1 = cube[0].g1 = cube[0].b1 = 32;
    cube[0].vol = 32 * 32 * 32;
    vv[0] = 0.0f;

    for (i = 1; i < max_colors; i++) {
        float temp;
        if (fi_wu_cut(&ctx, &cube[next], &cube[i])) {
            vv[next] = (cube[next].vol > 1) ? fi_wu_var(&ctx, &cube[next]) : 0.0f;
            vv[i]    = (cube[i].vol > 1)    ? fi_wu_var(&ctx, &cube[i])    : 0.0f;
        } else {
            vv[next] = 0.0f;
            i--;
        }
        next = 0;
        temp = vv[0];
        for (k = 1; k <= i; k++) {
            if (vv[k] > temp) {
                temp = vv[k];
                next = k;
            }
        }
        if (temp <= 0.0f) {
            max_colors = i + 1;
            break;
        }
    }

    /* 4. Allocate output 8-bit bitmap & populate palette + 3D lookup LUT */
    dst = freeimg_allocate((int)w, (int)h, 8, 0, 0, 0);
    if (dst == NULL) {
        fi_arena_kill(arena);
        return NULL;
    }
    pal = freeimg_get_palette(dst);

    for (k = 0; k < max_colors; k++) {
        long weight = fi_wu_vol(&cube[k], ctx.wt);
        if (weight > 0) {
            pal[k].red      = (fi_u8)(fi_wu_vol(&cube[k], ctx.mr) / weight);
            pal[k].green    = (fi_u8)(fi_wu_vol(&cube[k], ctx.mg) / weight);
            pal[k].blue     = (fi_u8)(fi_wu_vol(&cube[k], ctx.mb) / weight);
            pal[k].reserved = 0U;
        }
        for (r = cube[k].r0 + 1; r <= cube[k].r1; r++) {
            for (g = cube[k].g0 + 1; g <= cube[k].g1; g++) {
                for (b = cube[k].b0 + 1; b <= cube[k].b1; b++) {
                    tag_lut[WU_IDX(r, g, b)] = (fi_u8)k;
                }
            }
        }
    }
    for (k = 0; k < reserve_size && (max_colors + k) < 256; k++) {
        pal[max_colors + k] = reserve_pal[k];
    }

    /* 5. Map pixels in O(1) via tag_lut */
    for (y = 0; y < h; y++) {
        const fi_u8 *s = freeimg_get_scanline(src, (int)y);
        fi_u8 *d = freeimg_get_scanline(dst, (int)y);
        for (x = 0; x < w; x++, s += 3) {
            int idx = WU_IDX((s[FREEIMG_RGBA_RED] >> 3) + 1,
                             (s[FREEIMG_RGBA_GREEN] >> 3) + 1,
                             (s[FREEIMG_RGBA_BLUE] >> 3) + 1);
            d[x] = tag_lut[idx];
        }
    }

    fi_arena_kill(arena);
    fi_bitmap_copy_header_meta(dst, src);
    return dst;
}

/* =========================================================================
 * NeuQuant Self-Organizing Neural-Net Quantizer
 * ========================================================================= */
static freeimg_bitmap *fi_quant_nn(freeimg_bitmap *src, int palette_size,
                                   int reserve_size, const freeimg_rgbquad *reserve_pal)
{
    double net[256][3];
    double bias[256];
    double freq[256];
    unsigned int w = freeimg_get_width(src);
    unsigned int h = freeimg_get_height(src);
    size_t npix = (size_t)w * (size_t)h;
    int netsize = palette_size - reserve_size;
    int i, step, nsamples, s_idx;
    size_t pos;
    unsigned int y, x;
    freeimg_bitmap *dst;
    freeimg_rgbquad *pal;

    if (netsize < 2) netsize = 2;
    if (netsize > 256) netsize = 256;

    for (i = 0; i < netsize; i++) {
        double v = ((double)i * 255.0) / (double)(netsize - 1);
        net[i][0] = v; net[i][1] = v; net[i][2] = v;
        freq[i] = 1.0 / (double)netsize;
        bias[i] = 0.0;
    }

    /* Kohonen 1D learning over sampled pixels */
    nsamples = (npix > 20000) ? 20000 : (int)npix;
    step = (npix > 499) ? 499 : 1;
    pos = 0;

    for (s_idx = 0; s_idx < nsamples; s_idx++) {
        unsigned int py = (unsigned int)(pos / w);
        unsigned int px = (unsigned int)(pos % w);
        const fi_u8 *p = freeimg_get_scanline(src, (int)py) + (size_t)px * 3;
        double pr = (double)p[FREEIMG_RGBA_RED];
        double pg = (double)p[FREEIMG_RGBA_GREEN];
        double pb = (double)p[FREEIMG_RGBA_BLUE];
        double best_dist = 1e30, best_bias_dist = 1e30;
        int best_i = 0, best_bias_i = 0;
        double alpha = 0.25 * (1.0 - (double)s_idx / (double)nsamples);
        int rad = (int)((double)(netsize / 8) * (1.0 - (double)s_idx / (double)nsamples));
        int j;

        for (i = 0; i < netsize; i++) {
            double dist = fabs(net[i][0] - pr) + fabs(net[i][1] - pg) + fabs(net[i][2] - pb);
            double bdist = dist - bias[i];
            if (dist < best_dist) { best_dist = dist; best_i = i; }
            if (bdist < best_bias_dist) { best_bias_dist = bdist; best_bias_i = i; }
            freq[i] -= freq[i] / 1024.0;
            bias[i] += freq[i] * 64.0;
        }
        freq[best_i] += 1.0 / 1024.0;
        bias[best_i] -= 64.0 / 1024.0;

        for (j = -rad; j <= rad; j++) {
            int k = best_bias_i + j;
            if (k >= 0 && k < netsize) {
                double a = alpha * (1.0 - (double)(j * j) / (double)((rad + 1) * (rad + 1)));
                net[k][0] += a * (pr - net[k][0]);
                net[k][1] += a * (pg - net[k][1]);
                net[k][2] += a * (pb - net[k][2]);
            }
        }
        pos = (pos + (size_t)step) % npix;
    }

    dst = freeimg_allocate((int)w, (int)h, 8, 0, 0, 0);
    if (dst == NULL) return NULL;
    pal = freeimg_get_palette(dst);

    for (i = 0; i < netsize; i++) {
        pal[i].red      = (fi_u8)(net[i][0] < 0 ? 0 : (net[i][0] > 255 ? 255 : net[i][0] + 0.5));
        pal[i].green    = (fi_u8)(net[i][1] < 0 ? 0 : (net[i][1] > 255 ? 255 : net[i][1] + 0.5));
        pal[i].blue     = (fi_u8)(net[i][2] < 0 ? 0 : (net[i][2] > 255 ? 255 : net[i][2] + 0.5));
        pal[i].reserved = 0U;
    }
    for (i = 0; i < reserve_size && (netsize + i) < 256; i++) {
        pal[netsize + i] = reserve_pal[i];
    }

    /* Map pixels to nearest neuron using 5-bit RGB cache for speed */
    {
        fi_u8 *cache = (fi_u8 *)g_freeimg_alloc.malloc_fn(32768);
        int total_pal = netsize + reserve_size;
        if (total_pal > 256) total_pal = 256;
        if (cache != NULL) {
            int r5, g5, b5;
            for (r5 = 0; r5 < 32; r5++) {
                int r = (r5 << 3) | 4;
                for (g5 = 0; g5 < 32; g5++) {
                    int g = (g5 << 3) | 4;
                    for (b5 = 0; b5 < 32; b5++) {
                        int b = (b5 << 3) | 4;
                        int best = 0;
                        int best_d = 100000000;
                        for (i = 0; i < total_pal; i++) {
                            int dr = (int)pal[i].red - r;
                            int dg = (int)pal[i].green - g;
                            int db = (int)pal[i].blue - b;
                            int d = dr * dr + dg * dg + db * db;
                            if (d < best_d) { best_d = d; best = i; }
                        }
                        cache[(r5 << 10) | (g5 << 5) | b5] = (fi_u8)best;
                    }
                }
            }
            for (y = 0; y < h; y++) {
                const fi_u8 *s = freeimg_get_scanline(src, (int)y);
                fi_u8 *d = freeimg_get_scanline(dst, (int)y);
                for (x = 0; x < w; x++, s += 3) {
                    int k = ((s[FREEIMG_RGBA_RED] >> 3) << 10) |
                            ((s[FREEIMG_RGBA_GREEN] >> 3) << 5) |
                            (s[FREEIMG_RGBA_BLUE] >> 3);
                    d[x] = cache[k];
                }
            }
            g_freeimg_alloc.free_fn(cache);
        }
    }

    fi_bitmap_copy_header_meta(dst, src);
    return dst;
}

freeimg_bitmap EXPORT *freeimg_color_quantize_ex(freeimg_bitmap *dib,
                                                 freeimg_quantize quantize,
                                                 int palette_size,
                                                 int reserve_size,
                                                 const freeimg_rgbquad *reserve_palette)
{
    freeimg_bitmap *rgb24;
    freeimg_bitmap *res = NULL;

    if (dib == NULL || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) {
        return NULL;
    }
    if (palette_size < 2) palette_size = 2;
    if (palette_size > 256) palette_size = 256;
    if (reserve_palette == NULL || reserve_size < 0) reserve_size = 0;
    if (reserve_size >= palette_size) reserve_size = palette_size - 1;

    rgb24 = (freeimg_get_bpp(dib) == 24U) ? dib : freeimg_convert_to_24bits(dib);
    if (rgb24 == NULL) {
        return NULL;
    }

    switch (quantize) {
        case FREEIMG_QUANT_LFP:
            res = fi_quant_lfp(rgb24, palette_size, reserve_size, reserve_palette);
            if (res == NULL) {
                /* Fallback to Wu if image has > palette_size unique colors */
                res = fi_quant_wu(rgb24, palette_size, reserve_size, reserve_palette);
            }
            break;
        case FREEIMG_QUANT_NN:
            res = fi_quant_nn(rgb24, palette_size, reserve_size, reserve_palette);
            break;
        case FREEIMG_QUANT_WU:
        default:
            res = fi_quant_wu(rgb24, palette_size, reserve_size, reserve_palette);
            break;
    }

    if (rgb24 != dib) {
        freeimg_unload(rgb24);
    }
    return res;
}

freeimg_bitmap EXPORT *freeimg_color_quantize(freeimg_bitmap *dib, freeimg_quantize quantize)
{
    return freeimg_color_quantize_ex(dib, quantize, 256, 0, NULL);
}
