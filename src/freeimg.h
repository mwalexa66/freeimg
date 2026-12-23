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
 * @file freeimg.h
 * @brief Master umbrella header for the standalone strict ANSI C89/C90
 *        @c freeimg image processing and codec library.
 *
 * Include this single header to access the entire @c freeimg public API:
 * - Zero-overhead customizable allocator (@c freeimg_alloc.h)
 * - GUI-safe customizable logging (@c freeimg_log.h)
 * - Cross-platform zero-copy memory-mapped files (@c freeimg_filemap.h)
 * - Cross-platform synchronization & worker thread pool (@c freeimg_thread.h)
 * - Narrow, Unicode (@c wchar_t), @c FILE*, opaque @c void*, and memory I/O (@c freeimg_io.h)
 * - Slab-pooled 32-byte aligned bitmaps (@c freeimg_bitmap.h)
 * - 38 image format codecs & O(1) plugin registry (@c freeimg_plugin.h)
 * - Multi-page TIFF/GIF/ICO containers (@c freeimg_multipage.h)
 * - Full EXIF 2.32 + GPS Sub-IFD geotagging & IPTC/XMP/GeoTIFF metadata (@c freeimg_metadata.h, @c freeimg_exif.h)
 * - Parallel pixel conversions, quantizers, dithering, HDR tone mapping,
 *   resampling, rotation, color curves, and lossless JPEG transforms
 * - Spatial filters, color grading, EXIF auto-orientation, blend modes (@c freeimg_filter.h)
 * - Affine/perspective warps, morphology, Otsu/adaptive threshold, PSNR/SSIM & pHash (@c freeimg_transform.h)
 * - Anti-aliased 2D drawing primitives & non-recursive flood fill (@c freeimg_draw.h)
 * - Native OpenEXR 2.0 half-float utilities (@c freeimg_exr.h)
 * - Thread-safe byte-bounded LRU image cache & background slider prefetcher (@c freeimg_cache.h)
 */

#ifndef FREEIMG_H
#define FREEIMG_H

#include "freeimg_types.h"
#include "freeimg_alloc.h"
#include "freeimg_log.h"
#include "freeimg_filemap.h"
#include "freeimg_thread.h"
#include "freeimg_io.h"
#include "freeimg_zlib.h"
#include "freeimg_bitmap.h"
#include "freeimg_plugin.h"
#include "freeimg_multipage.h"
#include "freeimg_metadata.h"
#include "freeimg_exif.h"
#include "freeimg_convert.h"
#include "freeimg_quantize.h"
#include "freeimg_tonemap.h"
#include "freeimg_toolkit.h"
#include "freeimg_filter.h"
#include "freeimg_transform.h"
#include "freeimg_draw.h"
#include "freeimg_exr.h"
#include "freeimg_cache.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Return library short name ("freeimg"). */
const char EXPORT *freeimg_get_name(void);

/** @brief Return semantic version string ("1.0.0"). */
const char EXPORT *freeimg_get_version(void);

/** @brief Return MIT copyright and license summary string. */
const char EXPORT *freeimg_get_copyright_message(void);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_H */
