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
 * @file freeimg_filemap.h
 * @brief Cross-platform (Win32/Win64 & POSIX) zero-copy memory-mapped file
 *        reader (adapted standalone from @c libdglib's @c dgfilemap).
 */

#ifndef FREEIMG_FILEMAP_H
#define FREEIMG_FILEMAP_H

#include "freeimg_types.h"
#include <stddef.h>
#include <wchar.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Memory-map an existing file read-only by narrow path.
 * @param path File path (UTF-8 on POSIX, ANSI/UTF-8 on Windows).
 * @return Handle to mapped file, or NULL on error.
 */
freeimg_filemap EXPORT *freeimg_mopen(const char *path);

/**
 * @brief Memory-map an existing file read-only by Unicode @c wchar_t path.
 *
 * Supports Windows extended-length `\\?\` and `\\?\UNC\` paths and converts
 * transparently to UTF-8 on POSIX.
 *
 * @param path Wide file path.
 * @return Handle to mapped file, or NULL on error.
 */
freeimg_filemap EXPORT *freeimg_mopen_w(const wchar_t *path);

/**
 * @brief Wrap an existing caller-owned memory buffer as a read-only filemap.
 * @param data Pointer to bytes (not freed on close).
 * @param size Byte length of @p data.
 * @return Handle to memory-backed filemap, or NULL on error.
 */
freeimg_filemap EXPORT *freeimg_mopen_mem(const void *data, size_t size);

/**
 * @brief Unmap and release a ::freeimg_filemap handle.
 * @param fm Handle returned by freeimg_mopen(), freeimg_mopen_w(), or freeimg_mopen_mem().
 */
void EXPORT freeimg_mclose(freeimg_filemap *fm);

/**
 * @brief Return read-only base pointer to mapped bytes.
 * @param fm Filemap handle.
 * @return Pointer to mapped bytes, or NULL if empty/invalid.
 */
const fi_u8 EXPORT *freeimg_mdata(const freeimg_filemap *fm);

/**
 * @brief Return total mapped byte length.
 * @param fm Filemap handle.
 * @return Size in bytes.
 */
size_t EXPORT freeimg_msize(const freeimg_filemap *fm);

/**
 * @brief Return current read cursor offset in bytes.
 * @param fm Filemap handle.
 * @return Current byte offset.
 */
size_t EXPORT freeimg_mtell(const freeimg_filemap *fm);

/**
 * @brief Reposition read cursor using @c SEEK_SET / @c SEEK_CUR / @c SEEK_END.
 * @param fm     Filemap handle.
 * @param offset Signed byte offset.
 * @param origin @c SEEK_SET, @c SEEK_CUR, or @c SEEK_END.
 * @return 0 on success, -1 on out-of-range or invalid handle.
 */
int EXPORT freeimg_mseek(freeimg_filemap *fm, long offset, int origin);

/**
 * @brief Read up to @p count items of @p size bytes each from mapped cursor.
 * @param dst   Destination buffer.
 * @param size  Item size in bytes.
 * @param count Maximum items to read.
 * @param fm    Filemap handle.
 * @return Number of complete items read.
 */
size_t EXPORT freeimg_mread(void *dst, size_t size, size_t count, freeimg_filemap *fm);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_FILEMAP_H */
