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
 * @file freeimg_transform.h
 * @brief Parallelized 2D affine & perspective (homography) warps, O(1)-per-pixel
 *        morphological operators, Otsu & integral-image adaptive thresholding,
 *        objective quality metrics (PSNR, SSIM), and 64-bit perceptual hashing
 *        (aHash, dHash, pHash).
 */

#ifndef FREEIMG_TRANSFORM_H
#define FREEIMG_TRANSFORM_H

#include "freeimg_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Affine & Perspective Geometry Warps
 * ========================================================================= */

/**
 * @brief Apply a 2x3 forward affine transform @p m mapping source (x, y) in
 *        top-left image coordinates to destination:
 *        xd = m[0]*x + m[1]*y + m[2],  yd = m[3]*x + m[4]*y + m[5].
 */
freeimg_bitmap EXPORT *freeimg_affine_transform(freeimg_bitmap *dib,
                                                const double m[6],
                                                int dst_w,
                                                int dst_h,
                                                freeimg_filter filter,
                                                const void *bkcolor);

/**
 * @brief Apply a 3x3 forward projective homography @p h mapping source (x, y, 1)
 *        in top-left coordinates to destination (x'/w', y'/w').
 */
freeimg_bitmap EXPORT *freeimg_perspective_transform(freeimg_bitmap *dib,
                                                     const double h[9],
                                                     int dst_w,
                                                     int dst_h,
                                                     freeimg_filter filter,
                                                     const void *bkcolor);

/* =========================================================================
 * Morphology & Adaptive / Otsu Thresholding
 * ========================================================================= */

/**
 * @brief Parallel separable O(1)-per-pixel morphological operation
 *        (ERODE, DILATE, OPEN, CLOSE, GRADIENT) with square radius >= 1.
 */
freeimg_bitmap EXPORT *freeimg_morph(freeimg_bitmap *dib,
                                     freeimg_morph_op op,
                                     int radius);

/**
 * @brief Automatic global Otsu thresholding returning a 1-bit monochrome bitmap.
 * @param dib           Source bitmap (8/24/32-bit).
 * @param out_threshold Optional pointer receiving the computed [0..255] threshold.
 */
freeimg_bitmap EXPORT *freeimg_threshold_otsu(freeimg_bitmap *dib,
                                              fi_u8 *out_threshold);

/**
 * @brief Parallel integral-image local adaptive thresholding returning a 1-bit
 *        monochrome bitmap (pixel is foreground if lum > local_mean - c_offset).
 */
freeimg_bitmap EXPORT *freeimg_threshold_adaptive(freeimg_bitmap *dib,
                                                  int block_size,
                                                  double c_offset);

/* =========================================================================
 * Quality Metrics (PSNR, SSIM) & Perceptual Hashing
 * ========================================================================= */

/**
 * @brief Compute Peak Signal-to-Noise Ratio (dB) between two same-sized bitmaps.
 *        Returns 999.0 for identical images (MSE == 0), or -1.0 on error/mismatch.
 */
double EXPORT freeimg_compare_psnr(const freeimg_bitmap *a,
                                   const freeimg_bitmap *b);

/**
 * @brief Compute Structural Similarity Index (SSIM in [-1.0..1.0], 1.0 = identical)
 *        over luminance between two same-sized bitmaps. Returns -2.0 on error.
 */
double EXPORT freeimg_compare_ssim(const freeimg_bitmap *a,
                                   const freeimg_bitmap *b);

/** @brief Compute a 64-bit perceptual hash (aHash, dHash, or 2D DCT pHash). */
fi_u64 EXPORT freeimg_perceptual_hash(const freeimg_bitmap *dib,
                                      freeimg_phash_algo algo);

/** @brief Return Hamming distance [0..64] between two 64-bit perceptual hashes. */
int EXPORT freeimg_phash_distance(fi_u64 hash_a, fi_u64 hash_b);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_TRANSFORM_H */
