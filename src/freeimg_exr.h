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
 * @file freeimg_exr.h
 * @brief Native standalone ANSI C89 OpenEXR 2.0 codec and IEEE-754 half-float
 *        conversion utilities.
 *
 * Supports scanline and tiled OpenEXR images with NO_COMPRESSION, RLE, ZIPS,
 * ZIP, PIZ, PXR24, B44, and B44A compression, plus Luminance/Chroma (Y/RY/BY)
 * decoding and encoding, parallelized across @c freeimg_threadpool.
 */

#ifndef FREEIMG_EXR_H
#define FREEIMG_EXR_H

#include "freeimg_types.h"
#include "freeimg_io.h"

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * IEEE-754 Binary16 (Half-Float) <-> Binary32 (Float) Conversion
 * ========================================================================= */

/** @brief Convert an IEEE-754 16-bit half-float bit pattern to 32-bit float. */
float EXPORT freeimg_half_to_float(fi_u16 h);

/** @brief Convert a 32-bit float to an IEEE-754 16-bit half-float bit pattern. */
fi_u16 EXPORT freeimg_float_to_half(float f);

/* =========================================================================
 * Internal OpenEXR Codec Entry Points (used by plugins/fi_exr.c)
 * ========================================================================= */

int             fi_exr_validate_stream(const freeimg_io *io, freeimg_handle handle);
freeimg_bitmap *fi_exr_decode_stream(const freeimg_io *io, freeimg_handle handle, int flags);
int             fi_exr_encode_stream(const freeimg_io *io, freeimg_bitmap *dib,
                                     freeimg_handle handle, int flags);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_EXR_H */
