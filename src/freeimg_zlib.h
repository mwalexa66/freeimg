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
 * @file freeimg_zlib.h
 * @brief ZLib compression, decompression, GZip, GUnzip, and CRC32 helpers.
 */

#ifndef FREEIMG_ZLIB_H
#define FREEIMG_ZLIB_H

#include "freeimg_types.h"

#ifdef __cplusplus
extern "C" {
#endif

fi_u32 EXPORT freeimg_zlib_compress(fi_u8 *target, fi_u32 target_size,
                                    const fi_u8 *source, fi_u32 source_size);
fi_u32 EXPORT freeimg_zlib_uncompress(fi_u8 *target, fi_u32 target_size,
                                      const fi_u8 *source, fi_u32 source_size);
fi_u32 EXPORT freeimg_zlib_gzip(fi_u8 *target, fi_u32 target_size,
                                const fi_u8 *source, fi_u32 source_size);
fi_u32 EXPORT freeimg_zlib_gunzip(fi_u8 *target, fi_u32 target_size,
                                  const fi_u8 *source, fi_u32 source_size);
fi_u32 EXPORT freeimg_zlib_crc32(fi_u32 crc, const fi_u8 *source, fi_u32 source_size);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_ZLIB_H */
