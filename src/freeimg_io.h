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
 * @file freeimg_io.h
 * @brief Customizable cross-compiler I/O subsystem supporting @c FILE*,
 *        opaque @c void* streams, in-memory buffers, and zero-copy
 *        memory-mapped files (narrow @c char* and wide @c wchar_t* paths).
 *
 * Every file-based routine has both a @c FILE* variant and a cross-compiler
 * opaque @c void* handle variant so callers linking across different CRTs
 * (e.g. MSVC host + MinGW DLL or Delphi/Rust FFI) never pass raw @c FILE*
 * structures across DLL boundaries.
 */

#ifndef FREEIMG_IO_H
#define FREEIMG_IO_H

#include "freeimg_types.h"
#include "freeimg_filemap.h"
#include <stdio.h>
#include <stddef.h>
#include <wchar.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Opaque stream handle type (cross-compiler safe @c void*). */
typedef void *freeimg_handle;

/** @brief Custom stream read callback (returns count of @p size-byte items read). */
typedef unsigned int (*freeimg_read_proc)(void *buffer,
                                          unsigned int size,
                                          unsigned int count,
                                          freeimg_handle handle);

/** @brief Custom stream write callback (returns count of @p size-byte items written). */
typedef unsigned int (*freeimg_write_proc)(const void *buffer,
                                           unsigned int size,
                                           unsigned int count,
                                           freeimg_handle handle);

/** @brief Custom stream seek callback (returns 0 on success, non-zero on error). */
typedef int (*freeimg_seek_proc)(freeimg_handle handle, long offset, int origin);

/** @brief Custom stream tell callback (returns current byte offset or -1L). */
typedef long (*freeimg_tell_proc)(freeimg_handle handle);

/**
 * @struct freeimg_io
 * @brief Pluggable I/O callback vtable used by all @c freeimg codecs.
 */
typedef struct freeimg_io {
    freeimg_read_proc  read_proc;  /**< Read callback. */
    freeimg_write_proc write_proc; /**< Write callback. */
    freeimg_seek_proc  seek_proc;  /**< Seek callback. */
    freeimg_tell_proc  tell_proc;  /**< Tell callback. */
} freeimg_io;

/* =========================================================================
 * Built-in I/O Vtable Initializers
 * ========================================================================= */

/** @brief Populate @p io with default @c FILE* callbacks. */
void EXPORT freeimg_set_default_io(freeimg_io *io);

/** @brief Populate @p io with dynamic in-memory ::freeimg_memory callbacks. */
void EXPORT freeimg_set_memory_io(freeimg_io *io);

/** @brief Populate @p io with zero-copy read-only ::freeimg_filemap callbacks. */
void EXPORT freeimg_set_mmap_io(freeimg_io *io);

/** @brief Populate @p io with caller-supplied custom @c void* stream callbacks. */
void EXPORT freeimg_set_custom_io(freeimg_io *io,
                                  freeimg_read_proc read_proc,
                                  freeimg_write_proc write_proc,
                                  freeimg_seek_proc seek_proc,
                                  freeimg_tell_proc tell_proc);

/* =========================================================================
 * Cross-Platform File Open / Create (FILE* & Opaque void* Counterparts)
 * ========================================================================= */

/** @brief Open a file as @c FILE* using narrow path. */
FILE EXPORT *freeimg_open_file(const char *filename, const char *mode);

/** @brief Open a file as @c FILE* using Unicode @c wchar_t path. */
FILE EXPORT *freeimg_open_file_w(const wchar_t *filename, const wchar_t *mode);

/** @brief Create/truncate a binary file for writing as @c FILE* (narrow path). */
FILE EXPORT *freeimg_create_file(const char *filename);

/** @brief Create/truncate a binary file for writing as @c FILE* (wide path). */
FILE EXPORT *freeimg_create_file_w(const wchar_t *filename);

/** @brief Close a @c FILE* opened via freeimg_open_file() / freeimg_create_file(). */
int EXPORT freeimg_close_file(FILE *fp);

/** @brief Open a file as an opaque cross-compiler @c void* handle (narrow path). */
void EXPORT *freeimg_open_handle(const char *filename, const char *mode);

/** @brief Open a file as an opaque cross-compiler @c void* handle (wide path). */
void EXPORT *freeimg_open_handle_w(const wchar_t *filename, const wchar_t *mode);

/** @brief Create/truncate a binary file as an opaque @c void* handle (narrow path). */
void EXPORT *freeimg_create_handle(const char *filename);

/** @brief Create/truncate a binary file as an opaque @c void* handle (wide path). */
void EXPORT *freeimg_create_handle_w(const wchar_t *filename);

/** @brief Close an opaque file handle returned by freeimg_open_handle*(). */
int EXPORT freeimg_close_handle(void *handle);

/* =========================================================================
 * In-Memory Stream API (freeimg_memory)
 * ========================================================================= */

/**
 * @brief Open a read-only wrapped buffer (if @p data != NULL) or a dynamic
 *        read/write memory stream (if @p data == NULL).
 */
freeimg_memory EXPORT *freeimg_open_memory(fi_u8 *data, fi_u32 size_in_bytes);

/** @brief Close and release a ::freeimg_memory stream. */
void EXPORT freeimg_close_memory(freeimg_memory *stream);

/** @brief Return current byte offset within @p stream. */
long EXPORT freeimg_tell_memory(freeimg_memory *stream);

/** @brief Reposition cursor within @p stream (returns 1 on success, 0 on error). */
int EXPORT freeimg_seek_memory(freeimg_memory *stream, long offset, int origin);

/** @brief Retrieve raw byte pointer and byte length of @p stream (1 on success). */
int EXPORT freeimg_acquire_memory(freeimg_memory *stream,
                                  fi_u8 **data,
                                  fi_u32 *size_in_bytes);

/** @brief Read @p count items of @p size bytes from @p stream. */
unsigned int EXPORT freeimg_read_memory(void *buffer,
                                        unsigned int size,
                                        unsigned int count,
                                        freeimg_memory *stream);

/** @brief Write @p count items of @p size bytes into @p stream. */
unsigned int EXPORT freeimg_write_memory(const void *buffer,
                                         unsigned int size,
                                         unsigned int count,
                                         freeimg_memory *stream);

/** @brief Internal slab pool teardown called by freeimg_shutdown(). */
void freeimg_io_pool_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_IO_H */
