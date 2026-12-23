/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_tonemap.c
 * @brief Parallelized HDR tone mapping (Drago03, Reinhard05, Fattal02) and
 *        Red-Black Gauss-Seidel Multigrid Poisson solver.
 */

#include "freeimg_tonemap.h"
#include "freeimg_bitmap.h"
#include "freeimg_convert.h"
#include "freeimg_alloc.h"
#include "freeimg_thread.h"
#include <math.h>
#include <string.h>

static fi_u8 fi_tmo_u8(double v)
{
    if (v <= 0.0) return 0U;
    if (v >= 1.0) return 255U;
    return (fi_u8)(v * 255.0 + 0.5);
}

static double fi_srgb_gamma(double v, double inv_gamma)
{
    if (v <= 0.0) return 0.0;
    if (v >= 1.0) return 1.0;
    return pow(v, inv_gamma);
}

/* =========================================================================
 * Drago 2003 Adaptive Logarithmic Tone Mapping (Parallelized)
 * ========================================================================= */
typedef struct fi_drago_ctx {
    freeimg_bitmap *rgbf;
    freeimg_bitmap *dst;
    double          exp_scale;
    double          lmax;
    double          bias_p;
    double          divider;
    double          inv_gamma;
} fi_drago_ctx;

static void fi_drago_rows(size_t y0, size_t y1, void *uctx)
{
    fi_drago_ctx *c = (fi_drago_ctx *)uctx;
    unsigned int w = freeimg_get_width(c->rgbf);
    size_t y;
    unsigned int x;

    for (y = y0; y < y1; y++) {
        const freeimg_rgbf *s = (const freeimg_rgbf *)freeimg_get_scanline(c->rgbf, (int)y);
        fi_u8 *d = freeimg_get_scanline(c->dst, (int)y);
        for (x = 0; x < w; x++, d += 3) {
            double r = (double)s[x].red   * c->exp_scale;
            double g = (double)s[x].green * c->exp_scale;
            double b = (double)s[x].blue  * c->exp_scale;
            double lw = 0.2126 * r + 0.7152 * g + 0.0722 * b;
            double scale = 0.0;
            if (lw > 1e-8) {
                double ratio = lw / c->lmax;
                double ld = log(lw + 1.0) /
                            (c->divider * log(2.0 + 8.0 * pow(ratio, c->bias_p)));
                scale = ld / lw;
            }
            d[FREEIMG_RGBA_RED]   = fi_tmo_u8(fi_srgb_gamma(r * scale, c->inv_gamma));
            d[FREEIMG_RGBA_GREEN] = fi_tmo_u8(fi_srgb_gamma(g * scale, c->inv_gamma));
            d[FREEIMG_RGBA_BLUE]  = fi_tmo_u8(fi_srgb_gamma(b * scale, c->inv_gamma));
        }
    }
}

freeimg_bitmap EXPORT *freeimg_tmo_drago03(freeimg_bitmap *src, double gamma, double exposure)
{
    freeimg_bitmap *rgbf;
    freeimg_bitmap *dst;
    unsigned int w, h, y, x;
    double exp_scale = pow(2.0, exposure);
    double log_sum = 0.0, max_l = 0.0, l_avg;
    fi_drago_ctx ctx;

    if (src == NULL) return NULL;
    if (gamma <= 0.0) gamma = 2.2;

    rgbf = (freeimg_get_image_type(src) == FREEIMG_TYPE_RGBF) ? src : freeimg_convert_to_rgbf(src);
    if (rgbf == NULL) return NULL;

    w = freeimg_get_width(rgbf);
    h = freeimg_get_height(rgbf);
    for (y = 0; y < h; y++) {
        const freeimg_rgbf *s = (const freeimg_rgbf *)freeimg_get_scanline(rgbf, (int)y);
        for (x = 0; x < w; x++) {
            double lw = (0.2126 * s[x].red + 0.7152 * s[x].green + 0.0722 * s[x].blue) * exp_scale;
            if (lw < 0.0) lw = 0.0;
            if (lw > max_l) max_l = lw;
            log_sum += log(lw + 1e-4);
        }
    }
    l_avg = (w > 0U && h > 0U) ? exp(log_sum / ((double)w * (double)h)) : 1.0;
    if (l_avg < 1e-6) l_avg = 1e-6;
    if (max_l < 1e-6) max_l = 1.0;

    dst = freeimg_allocate((int)w, (int)h, 24, 0, 0, 0);
    if (dst == NULL) {
        if (rgbf != src) freeimg_unload(rgbf);
        return NULL;
    }
    fi_bitmap_copy_header_meta(dst, src);

    ctx.rgbf      = rgbf;
    ctx.dst       = dst;
    ctx.exp_scale = exp_scale / l_avg;
    ctx.lmax      = max_l / l_avg;
    if (ctx.lmax < 1e-4) ctx.lmax = 1.0;
    ctx.bias_p    = log(0.85) / log(0.5);
    ctx.divider   = log10(ctx.lmax + 1.0);
    if (ctx.divider < 1e-6) ctx.divider = 1.0;
    ctx.inv_gamma = 1.0 / gamma;

    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)h, 64, fi_drago_rows, &ctx);

    if (rgbf != src) freeimg_unload(rgbf);
    return dst;
}

/* =========================================================================
 * Reinhard 2005 Photoreceptor Tone Mapping (Parallelized)
 * ========================================================================= */
typedef struct fi_reinhard_ctx {
    freeimg_bitmap *rgbf;
    freeimg_bitmap *dst;
    double          f;
    double          m;
    double          a;
    double          c;
    double          cav[3];
    double          lav;
} fi_reinhard_ctx;

static void fi_reinhard_rows(size_t y0, size_t y1, void *uctx)
{
    fi_reinhard_ctx *rc = (fi_reinhard_ctx *)uctx;
    unsigned int w = freeimg_get_width(rc->rgbf);
    size_t y;
    unsigned int x;

    for (y = y0; y < y1; y++) {
        const freeimg_rgbf *s = (const freeimg_rgbf *)freeimg_get_scanline(rc->rgbf, (int)y);
        fi_u8 *d = freeimg_get_scanline(rc->dst, (int)y);
        for (x = 0; x < w; x++, d += 3) {
            double rgb[3];
            double lum;
            int ch;
            rgb[0] = (s[x].red   > 0.0f) ? (double)s[x].red   : 0.0;
            rgb[1] = (s[x].green > 0.0f) ? (double)s[x].green : 0.0;
            rgb[2] = (s[x].blue  > 0.0f) ? (double)s[x].blue  : 0.0;
            lum = 0.2126 * rgb[0] + 0.7152 * rgb[1] + 0.0722 * rgb[2];

            for (ch = 0; ch < 3; ch++) {
                double il = rc->c * rgb[ch] + (1.0 - rc->c) * lum;
                double ig = rc->c * rc->cav[ch] + (1.0 - rc->c) * rc->lav;
                double ia = rc->a * il + (1.0 - rc->a) * ig;
                double denom = rgb[ch] + pow(rc->f * ia, rc->m);
                rgb[ch] = (denom > 1e-12) ? (rgb[ch] / denom) : 0.0;
            }
            d[FREEIMG_RGBA_RED]   = fi_tmo_u8(rgb[0]);
            d[FREEIMG_RGBA_GREEN] = fi_tmo_u8(rgb[1]);
            d[FREEIMG_RGBA_BLUE]  = fi_tmo_u8(rgb[2]);
        }
    }
}

freeimg_bitmap EXPORT *freeimg_tmo_reinhard05_ex(freeimg_bitmap *src,
                                                 double intensity,
                                                 double contrast,
                                                 double adaptation,
                                                 double color_correction)
{
    freeimg_bitmap *rgbf;
    freeimg_bitmap *dst;
    unsigned int w, h, y, x;
    double sum_r = 0.0, sum_g = 0.0, sum_b = 0.0, sum_l = 0.0, log_sum = 0.0;
    double min_l = 1e30, max_l = 0.0;
    double npix, k;
    fi_reinhard_ctx ctx;

    if (src == NULL) return NULL;
    rgbf = (freeimg_get_image_type(src) == FREEIMG_TYPE_RGBF) ? src : freeimg_convert_to_rgbf(src);
    if (rgbf == NULL) return NULL;

    w = freeimg_get_width(rgbf);
    h = freeimg_get_height(rgbf);
    npix = (double)w * (double)h;
    if (npix <= 0.0) {
        if (rgbf != src) freeimg_unload(rgbf);
        return NULL;
    }

    for (y = 0; y < h; y++) {
        const freeimg_rgbf *s = (const freeimg_rgbf *)freeimg_get_scanline(rgbf, (int)y);
        for (x = 0; x < w; x++) {
            double r = (s[x].red   > 0.0f) ? (double)s[x].red   : 0.0;
            double g = (s[x].green > 0.0f) ? (double)s[x].green : 0.0;
            double b = (s[x].blue  > 0.0f) ? (double)s[x].blue  : 0.0;
            double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
            sum_r += r; sum_g += g; sum_b += b; sum_l += lum;
            if (lum > 1e-6) {
                log_sum += log(lum);
                if (lum < min_l) min_l = lum;
                if (lum > max_l) max_l = lum;
            }
        }
    }

    if (min_l >= max_l) { min_l = 1e-4; max_l = 1.0; }
    k = (log(max_l) - (log_sum / npix)) / (log(max_l) - log(min_l));
    if (k < 0.0) k = 0.0;
    if (k > 1.0) k = 1.0;

    ctx.f = exp(-intensity);
    ctx.m = (contrast > 0.0) ? contrast : (0.3 + 0.7 * pow(k, 1.4));
    ctx.a = (adaptation < 0.0) ? 0.0 : ((adaptation > 1.0) ? 1.0 : adaptation);
    ctx.c = (color_correction < 0.0) ? 0.0 : ((color_correction > 1.0) ? 1.0 : color_correction);
    ctx.cav[0] = sum_r / npix;
    ctx.cav[1] = sum_g / npix;
    ctx.cav[2] = sum_b / npix;
    ctx.lav    = sum_l / npix;

    dst = freeimg_allocate((int)w, (int)h, 24, 0, 0, 0);
    if (dst == NULL) {
        if (rgbf != src) freeimg_unload(rgbf);
        return NULL;
    }
    fi_bitmap_copy_header_meta(dst, src);

    ctx.rgbf = rgbf;
    ctx.dst  = dst;
    freeimg_threadpool_parallel_for(freeimg_get_threadpool(), (size_t)h, 64, fi_reinhard_rows, &ctx);

    if (rgbf != src) freeimg_unload(rgbf);
    return dst;
}

freeimg_bitmap EXPORT *freeimg_tmo_reinhard05(freeimg_bitmap *src, double intensity, double contrast)
{
    return freeimg_tmo_reinhard05_ex(src, intensity, contrast, 1.0, 0.0);
}

/* =========================================================================
 * Multigrid Poisson Solver (V-Cycle Red-Black Gauss-Seidel)
 * ========================================================================= */
static void fi_mg_relax(float *u, const float *f, unsigned int w, unsigned int h, int iters)
{
    int it;
    unsigned int y, x;
    for (it = 0; it < iters; it++) {
        int pass;
        for (pass = 0; pass < 2; pass++) {
            for (y = 0; y < h; y++) {
                for (x = (unsigned int)((y + (unsigned int)pass) & 1U); x < w; x += 2) {
                    float sum = 0.0f;
                    int cnt = 0;
                    if (x > 0U)     { sum += u[y * w + (x - 1U)]; cnt++; }
                    if (x + 1U < w) { sum += u[y * w + (x + 1U)]; cnt++; }
                    if (y > 0U)     { sum += u[(y - 1U) * w + x]; cnt++; }
                    if (y + 1U < h) { sum += u[(y + 1U) * w + x]; cnt++; }
                    if (cnt > 0) {
                        u[y * w + x] = (sum - f[y * w + x]) / (float)cnt;
                    }
                }
            }
        }
    }
}

static void fi_mg_vcycle(float *u, const float *f, unsigned int w, unsigned int h)
{
    unsigned int cw, ch, y, x;
    float *res, *cf, *cu;

    if (w <= 4U || h <= 4U) {
        fi_mg_relax(u, f, w, h, 20);
        return;
    }

    fi_mg_relax(u, f, w, h, 2);

    cw = (w + 1U) / 2U;
    ch = (h + 1U) / 2U;
    res = (float *)g_freeimg_alloc.calloc_fn((size_t)w * (size_t)h, sizeof(float));
    cf  = (float *)g_freeimg_alloc.calloc_fn((size_t)cw * (size_t)ch, sizeof(float));
    cu  = (float *)g_freeimg_alloc.calloc_fn((size_t)cw * (size_t)ch, sizeof(float));
    if (res == NULL || cf == NULL || cu == NULL) {
        g_freeimg_alloc.free_fn(res);
        g_freeimg_alloc.free_fn(cf);
        g_freeimg_alloc.free_fn(cu);
        fi_mg_relax(u, f, w, h, 10);
        return;
    }

    /* Compute residual r = f - L*u */
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            float center = u[y * w + x];
            float lap = 0.0f;
            if (x > 0U)     lap += u[y * w + (x - 1U)] - center;
            if (x + 1U < w) lap += u[y * w + (x + 1U)] - center;
            if (y > 0U)     lap += u[(y - 1U) * w + x] - center;
            if (y + 1U < h) lap += u[(y + 1U) * w + x] - center;
            res[y * w + x] = f[y * w + x] - lap;
        }
    }

    /* Restrict residual (2x2 box average * 4 for coarse grid spacing h'=2h) */
    for (y = 0; y < ch; y++) {
        unsigned int y0 = y * 2U;
        unsigned int y1 = (y0 + 1U < h) ? (y0 + 1U) : y0;
        for (x = 0; x < cw; x++) {
            unsigned int x0 = x * 2U;
            unsigned int x1 = (x0 + 1U < w) ? (x0 + 1U) : x0;
            cf[y * cw + x] = (res[y0 * w + x0] + res[y0 * w + x1] +
                              res[y1 * w + x0] + res[y1 * w + x1]);
        }
    }

    fi_mg_vcycle(cu, cf, cw, ch);

    /* Prolongate coarse correction back to fine grid */
    for (y = 0; y < h; y++) {
        unsigned int cy = y / 2U;
        for (x = 0; x < w; x++) {
            u[y * w + x] += cu[cy * cw + (x / 2U)];
        }
    }

    g_freeimg_alloc.free_fn(res);
    g_freeimg_alloc.free_fn(cf);
    g_freeimg_alloc.free_fn(cu);

    fi_mg_relax(u, f, w, h, 2);
}

freeimg_bitmap EXPORT *freeimg_multigrid_poisson_solver(freeimg_bitmap *laplacian, int ncycle)
{
    unsigned int w, h, y;
    freeimg_bitmap *dst;
    float *u, *f;
    int c;

    if (laplacian == NULL || freeimg_get_image_type(laplacian) != FREEIMG_TYPE_FLOAT) {
        return NULL;
    }
    if (ncycle < 1) ncycle = 3;

    w = freeimg_get_width(laplacian);
    h = freeimg_get_height(laplacian);
    if (w == 0U || h == 0U) return NULL;

    u = (float *)g_freeimg_alloc.calloc_fn((size_t)w * (size_t)h, sizeof(float));
    f = (float *)g_freeimg_alloc.malloc_fn((size_t)w * (size_t)h * sizeof(float));
    if (u == NULL || f == NULL) {
        g_freeimg_alloc.free_fn(u);
        g_freeimg_alloc.free_fn(f);
        return NULL;
    }

    for (y = 0; y < h; y++) {
        memcpy(f + (size_t)y * w, freeimg_get_scanline(laplacian, (int)y), (size_t)w * sizeof(float));
    }
    for (c = 0; c < ncycle; c++) {
        fi_mg_vcycle(u, f, w, h);
    }

    dst = freeimg_allocate_t(FREEIMG_TYPE_FLOAT, (int)w, (int)h, 32, 0, 0, 0);
    if (dst != NULL) {
        for (y = 0; y < h; y++) {
            memcpy(freeimg_get_scanline(dst, (int)y), u + (size_t)y * w, (size_t)w * sizeof(float));
        }
    }

    g_freeimg_alloc.free_fn(u);
    g_freeimg_alloc.free_fn(f);
    return dst;
}

/* =========================================================================
 * Fattal 2002 Gradient-Domain HDR Tone Mapping
 * ========================================================================= */
freeimg_bitmap EXPORT *freeimg_tmo_fattal02(freeimg_bitmap *src,
                                            double color_saturation,
                                            double attenuation)
{
    freeimg_bitmap *rgbf;
    freeimg_bitmap *div_bmp;
    freeimg_bitmap *sol_bmp;
    freeimg_bitmap *dst;
    unsigned int w, h, y, x;
    float *log_y, *gx, *gy;
    double avg_grad = 0.0, alpha, beta;
    double min_i = 1e30, max_i = -1e30, range;

    if (src == NULL) return NULL;
    if (color_saturation <= 0.0) color_saturation = 0.5;
    if (attenuation <= 0.0)      attenuation = 0.85;
    beta = attenuation;

    rgbf = (freeimg_get_image_type(src) == FREEIMG_TYPE_RGBF) ? src : freeimg_convert_to_rgbf(src);
    if (rgbf == NULL) return NULL;

    w = freeimg_get_width(rgbf);
    h = freeimg_get_height(rgbf);
    log_y = (float *)g_freeimg_alloc.calloc_fn((size_t)w * (size_t)h, sizeof(float));
    gx    = (float *)g_freeimg_alloc.calloc_fn((size_t)w * (size_t)h, sizeof(float));
    gy    = (float *)g_freeimg_alloc.calloc_fn((size_t)w * (size_t)h, sizeof(float));
    if (log_y == NULL || gx == NULL || gy == NULL) {
        g_freeimg_alloc.free_fn(log_y);
        g_freeimg_alloc.free_fn(gx);
        g_freeimg_alloc.free_fn(gy);
        if (rgbf != src) freeimg_unload(rgbf);
        return NULL;
    }

    for (y = 0; y < h; y++) {
        const freeimg_rgbf *s = (const freeimg_rgbf *)freeimg_get_scanline(rgbf, (int)y);
        for (x = 0; x < w; x++) {
            double lum = 0.2126 * s[x].red + 0.7152 * s[x].green + 0.0722 * s[x].blue;
            log_y[y * w + x] = (float)log((lum > 1e-6) ? lum : 1e-6);
        }
    }

    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            float dx = (x + 1U < w) ? (log_y[y * w + (x + 1U)] - log_y[y * w + x]) : 0.0f;
            float dy = (y + 1U < h) ? (log_y[(y + 1U) * w + x] - log_y[y * w + x]) : 0.0f;
            gx[y * w + x] = dx;
            gy[y * w + x] = dy;
            avg_grad += sqrt((double)dx * dx + (double)dy * dy);
        }
    }
    avg_grad /= ((double)w * (double)h);
    alpha = 0.1 * avg_grad;
    if (alpha < 1e-5) alpha = 1e-5;

    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            double mag = sqrt((double)gx[y * w + x] * gx[y * w + x] +
                              (double)gy[y * w + x] * gy[y * w + x]);
            if (mag > 1e-6) {
                double phi = pow(mag / alpha, beta - 1.0);
                gx[y * w + x] = (float)((double)gx[y * w + x] * phi);
                gy[y * w + x] = (float)((double)gy[y * w + x] * phi);
            }
        }
    }

    div_bmp = freeimg_allocate_t(FREEIMG_TYPE_FLOAT, (int)w, (int)h, 32, 0, 0, 0);
    if (div_bmp == NULL) {
        g_freeimg_alloc.free_fn(log_y); g_freeimg_alloc.free_fn(gx); g_freeimg_alloc.free_fn(gy);
        if (rgbf != src) freeimg_unload(rgbf);
        return NULL;
    }
    for (y = 0; y < h; y++) {
        float *row = (float *)freeimg_get_scanline(div_bmp, (int)y);
        for (x = 0; x < w; x++) {
            float dx = gx[y * w + x] - ((x > 0U) ? gx[y * w + (x - 1U)] : 0.0f);
            float dy = gy[y * w + x] - ((y > 0U) ? gy[(y - 1U) * w + x] : 0.0f);
            row[x] = dx + dy;
        }
    }

    g_freeimg_alloc.free_fn(log_y);
    g_freeimg_alloc.free_fn(gx);
    g_freeimg_alloc.free_fn(gy);

    sol_bmp = freeimg_multigrid_poisson_solver(div_bmp, 4);
    freeimg_unload(div_bmp);
    if (sol_bmp == NULL) {
        if (rgbf != src) freeimg_unload(rgbf);
        return NULL;
    }

    for (y = 0; y < h; y++) {
        const float *row = (const float *)freeimg_get_scanline(sol_bmp, (int)y);
        for (x = 0; x < w; x++) {
            double v = exp((double)row[x]);
            if (v < min_i) min_i = v;
            if (v > max_i) max_i = v;
        }
    }
    range = (max_i > min_i) ? (max_i - min_i) : 1.0;

    dst = freeimg_allocate((int)w, (int)h, 24, 0, 0, 0);
    if (dst != NULL) {
        fi_bitmap_copy_header_meta(dst, src);
        for (y = 0; y < h; y++) {
            const freeimg_rgbf *s = (const freeimg_rgbf *)freeimg_get_scanline(rgbf, (int)y);
            const float *sol = (const float *)freeimg_get_scanline(sol_bmp, (int)y);
            fi_u8 *d = freeimg_get_scanline(dst, (int)y);
            for (x = 0; x < w; x++, d += 3) {
                double lum = 0.2126 * s[x].red + 0.7152 * s[x].green + 0.0722 * s[x].blue;
                double ld = (exp((double)sol[x]) - min_i) / range;
                double r = 0.0, g = 0.0, b = 0.0;
                if (lum > 1e-6 && ld > 0.0) {
                    r = pow((s[x].red   > 0.0f ? (double)s[x].red   : 0.0) / lum, color_saturation) * ld;
                    g = pow((s[x].green > 0.0f ? (double)s[x].green : 0.0) / lum, color_saturation) * ld;
                    b = pow((s[x].blue  > 0.0f ? (double)s[x].blue  : 0.0) / lum, color_saturation) * ld;
                }
                d[FREEIMG_RGBA_RED]   = fi_tmo_u8(r);
                d[FREEIMG_RGBA_GREEN] = fi_tmo_u8(g);
                d[FREEIMG_RGBA_BLUE]  = fi_tmo_u8(b);
            }
        }
    }

    freeimg_unload(sol_bmp);
    if (rgbf != src) freeimg_unload(rgbf);
    return dst;
}

freeimg_bitmap EXPORT *freeimg_tonemapping(freeimg_bitmap *dib, freeimg_tmo tmo,
                                           double first_param, double second_param)
{
    switch (tmo) {
        case FREEIMG_TMO_DRAGO03:
            return freeimg_tmo_drago03(dib, first_param, second_param);
        case FREEIMG_TMO_REINHARD05:
            return freeimg_tmo_reinhard05(dib, first_param, second_param);
        case FREEIMG_TMO_FATTAL02:
            return freeimg_tmo_fattal02(dib, first_param, second_param);
        default:
            return NULL;
    }
}
