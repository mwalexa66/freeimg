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
 * @file freeimg_dcraw.h
 * @brief Reentrant pure ANSI C89 non-Foveon camera RAW decoder.
 *
 * Decodes DNG, CR2, NEF, ARW, ORF, RW2, PEF, RAF, MRW, CRW, SR2, 3FR, and
 * TIFF/EP CFA/LinearRaw streams over @c freeimg_io with lossless JPEG (SOF3)
 * decompression, embedded JPEG preview extraction, Bayer demosaicing,
 * white balance, sRGB tone curve, and EXIF/GPS metadata attachment.
 */

#ifndef FREEIMG_DCRAW_H
#define FREEIMG_DCRAW_H

#include "freeimg_types.h"
#include "freeimg_io.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Validate whether a stream begins with a supported camera RAW signature. */
int fi_raw_validate_stream(const freeimg_io *io, freeimg_handle handle);

/** @brief Decode a camera RAW stream according to FREEIMG_RAW_* flags. */
freeimg_bitmap *fi_raw_decode_stream(const freeimg_io *io, freeimg_handle handle, int flags);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_DCRAW_H */
