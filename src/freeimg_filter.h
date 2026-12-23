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
 * @file freeimg_filter.h
 * @brief Parallelized viewer essentials (EXIF auto-orientation, unpremultiply
 *        alpha, auto-crop, Porter-Duff blend modes), spatial filters (Gaussian
 *        blur, box blur, unsharp mask, sharpen, median, bilateral, 2D
 *        convolution, Sobel/Scharr/Laplacian/Canny edge detection), and color
 *        grading (HSL, vibrance, white balance, auto-levels, histogram
 *        equalization, CLAHE, 4x5 color matrix, sepia, posterize, vignette).
 */

#ifndef FREEIMG_FILTER_H
#define FREEIMG_FILTER_H

#include "freeimg_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Viewer & Photo-App Essentials
 * ========================================================================= */

/**
 * @brief Apply the bitmap's EXIF Orientation tag (1..8) and return an upright
 *        copy with Orientation normalized to 1.
 */
freeimg_bitmap EXPORT *freeimg_apply_exif_orientation(freeimg_bitmap *dib);

/**
 * @brief Inverse of ::freeimg_premultiply_alpha (supports 32-bit, RGBA16, RGBAF).
 */
int EXPORT freeimg_unpremultiply_alpha(freeimg_bitmap *dib);

/**
 * @brief Trim solid or transparent margins matching @p bg_color (or top-left
 *        corner pixel when @p bg_color is NULL) within @p tolerance.
 */
freeimg_bitmap EXPORT *freeimg_auto_crop(freeimg_bitmap *dib,
                                         const freeimg_rgbquad *bg_color,
                                         int tolerance);

/**
 * @brief Composite @p src onto @p dst at (@p left, @p top) in top-left image
 *        coordinates using Porter-Duff source-over alpha and blend @p mode.
 */
int EXPORT freeimg_blend(freeimg_bitmap *dst,
                         const freeimg_bitmap *src,
                         int left,
                         int top,
                         freeimg_blend_mode mode,
                         double opacity);

/* =========================================================================
 * Spatial Filters & Convolution
 * ========================================================================= */

/** @brief Fast separable 2-pass parallel Gaussian blur (sigma > 0). */
freeimg_bitmap EXPORT *freeimg_blur_gaussian(freeimg_bitmap *dib, double sigma);

/** @brief O(1)-per-pixel sliding-window separable parallel box blur (radius >= 1). */
freeimg_bitmap EXPORT *freeimg_blur_box(freeimg_bitmap *dib, int radius);

/** @brief Parallel unsharp mask (sigma > 0, amount >= 0, threshold in [0..255]). */
freeimg_bitmap EXPORT *freeimg_unsharp_mask(freeimg_bitmap *dib,
                                            double sigma,
                                            double amount,
                                            int threshold);

/** @brief Fast 3x3 Laplacian-boost parallel sharpening (amount >= 0, e.g. 1.0). */
freeimg_bitmap EXPORT *freeimg_sharpen(freeimg_bitmap *dib, double amount);

/** @brief Parallel histogram-based median denoise filter (radius >= 1). */
freeimg_bitmap EXPORT *freeimg_median_filter(freeimg_bitmap *dib, int radius);

/** @brief Parallel edge-preserving bilateral filter (sigma_spatial > 0, sigma_range > 0). */
freeimg_bitmap EXPORT *freeimg_bilateral_filter(freeimg_bitmap *dib,
                                                double sigma_spatial,
                                                double sigma_range);

/**
 * @brief Parallel arbitrary 2D convolution (@p kw x @p kh kernel; pass
 *        @p divisor == 0.0 to auto-normalize by the kernel sum).
 */
freeimg_bitmap EXPORT *freeimg_convolve(freeimg_bitmap *dib,
                                        const double *kernel,
                                        int kw,
                                        int kh,
                                        double divisor,
                                        double bias);

/** @brief Parallel edge detection (Sobel, Scharr, Laplacian, or Canny) returning 8-bit greyscale. */
freeimg_bitmap EXPORT *freeimg_edge_detect(freeimg_bitmap *dib,
                                           freeimg_edge_method method);

/* =========================================================================
 * Color Grading & Auto-Enhancement
 * ========================================================================= */

/** @brief Parallel in-place HSL adjustment (hue_deg in [-180..180], sat/light in [-100..100]). */
int EXPORT freeimg_adjust_hsl(freeimg_bitmap *dib,
                              double hue_deg,
                              double sat_pct,
                              double light_pct);

/** @brief Parallel skin-tone-aware vibrance adjustment (amount in [-100..100]). */
int EXPORT freeimg_adjust_vibrance(freeimg_bitmap *dib, double amount);

/** @brief Parallel white balance adjustment (temp & tint in [-100..100]). */
int EXPORT freeimg_adjust_white_balance(freeimg_bitmap *dib,
                                        double temp,
                                        double tint);

/** @brief Automatic Gray-World white balance with robust highlight clipping. */
int EXPORT freeimg_auto_white_balance(freeimg_bitmap *dib);

/** @brief Per-channel automatic contrast stretch clipping @p clip_pct% at each end. */
int EXPORT freeimg_auto_levels(freeimg_bitmap *dib, double clip_pct);

/** @brief Global histogram equalization (luminance-preserving on RGB/RGBA). */
int EXPORT freeimg_equalize_histogram(freeimg_bitmap *dib);

/**
 * @brief Contrast Limited Adaptive Histogram Equalization (CLAHE).
 * @param dib        Target 8-bit, 24-bit, or 32-bit bitmap (modified in place).
 * @param clip_limit Relative clip threshold (> 0, typical 2.0..4.0).
 * @param tile_size  Square tile dimension in pixels (<= 0 defaults to 64).
 */
int EXPORT freeimg_clahe(freeimg_bitmap *dib, double clip_limit, int tile_size);

/**
 * @brief Parallel 4x5 RGBA color matrix transform (row-major 20 doubles).
 *        Each row computes: out = m[0]*R + m[1]*G + m[2]*B + m[3]*A + m[4]*255.
 */
int EXPORT freeimg_color_matrix(freeimg_bitmap *dib, const double matrix[20]);

/** @brief Classic warm sepia tone effect (strength in [0.0..1.0]). */
int EXPORT freeimg_sepia(freeimg_bitmap *dib, double strength);

/** @brief Quantize each color channel to @p levels discrete steps (levels in [2..255]). */
int EXPORT freeimg_posterize(freeimg_bitmap *dib, int levels);

/** @brief Smooth radial vignette darkening (strength in [0.0..1.0], radius > 0, e.g. 0.8). */
int EXPORT freeimg_vignette(freeimg_bitmap *dib, double strength, double radius);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_FILTER_H */
