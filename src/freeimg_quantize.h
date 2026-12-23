/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_quantize.h
 * @brief Color quantization (Xiaolin Wu, NeuQuant, LFP) and monochrome
 *        thresholding / halftoning (Floyd-Steinberg, Bayer, Clustered dot).
 */

#ifndef FREEIMG_QUANTIZE_H
#define FREEIMG_QUANTIZE_H

#include "freeimg_types.h"

#ifdef __cplusplus
extern "C" {
#endif

freeimg_bitmap EXPORT *freeimg_threshold(freeimg_bitmap *dib, fi_u8 threshold);
freeimg_bitmap EXPORT *freeimg_dither(freeimg_bitmap *dib, freeimg_dither_algo algorithm);
freeimg_bitmap EXPORT *freeimg_color_quantize(freeimg_bitmap *dib, freeimg_quantize quantize);
freeimg_bitmap EXPORT *freeimg_color_quantize_ex(freeimg_bitmap *dib,
                                                 freeimg_quantize quantize,
                                                 int palette_size,
                                                 int reserve_size,
                                                 const freeimg_rgbquad *reserve_palette);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_QUANTIZE_H */
