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
 * @file freeimg_alloc.h
 * @brief Zero-overhead pluggable global memory allocator for @c freeimg.
 *
 * Mirrors @c libdglib's @c dgalloc design: every internal allocation across
 * @c freeimg, its slab pools, arenas, caches, and bundled third-party C codecs
 * (ZLib, LibPNG, LibJPEG, LibTIFF4, LibOpenJPEG, LibWebP, LibJXR, EXR, dcraw)
 * dispatches directly through ::g_freeimg_alloc function pointers with zero
 * wrapper overhead on hot paths.
 *
 * ### Initialization Rules
 * - **Windows DLL (@c freeimg.dll)**: freeimg_alloc_init() is called
 *   automatically from @c DllMain (@c DLL_PROCESS_ATTACH).
 * - **Linux/POSIX Shared Library (@c libfreeimg.so)**: freeimg_alloc_init() is
 *   called automatically from a @c __attribute__((constructor)) hook.
 * - **Static Library (@c libfreeimg_static.a / @c freeimg_static.lib)**:
 *   Call freeimg_alloc_init() (or freeimg_alloc_set() /
 *   freeimg_alloc_set_hooks()) once at startup before any allocating call, or
 *   call freeimg_init().
 */

#ifndef FREEIMG_ALLOC_H
#define FREEIMG_ALLOC_H

#include "freeimg_types.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Custom @c malloc callback signature. */
typedef void *(*freeimg_malloc_fn)(size_t size);

/** @brief Custom @c calloc callback signature. */
typedef void *(*freeimg_calloc_fn)(size_t nmemb, size_t size);

/** @brief Custom @c realloc callback signature. */
typedef void *(*freeimg_realloc_fn)(void *ptr, size_t size);

/** @brief Custom @c free callback signature. */
typedef void (*freeimg_free_fn)(void *ptr);

/**
 * @struct freeimg_allocator
 * @brief Function-pointer table holding active global allocator hooks.
 */
typedef struct freeimg_allocator {
    freeimg_malloc_fn  malloc_fn;  /**< Direct @c malloc hook (must be non-NULL). */
    freeimg_calloc_fn  calloc_fn;  /**< Direct @c calloc hook (must be non-NULL). */
    freeimg_realloc_fn realloc_fn; /**< Direct @c realloc hook (must be non-NULL). */
    freeimg_free_fn    free_fn;    /**< Direct @c free hook (must be non-NULL). */
} freeimg_allocator;

/**
 * @brief Active global allocator table invoked directly by all @c freeimg modules.
 */
extern EXPORT freeimg_allocator g_freeimg_alloc;

/**
 * @brief Bind ::g_freeimg_alloc to the standard C RTL allocator.
 */
void EXPORT freeimg_alloc_init(void);

/**
 * @brief Install custom allocator hooks from @p alloc, or reset to RTL if NULL.
 * @param alloc Pointer to a table with four non-NULL hooks, or NULL to reset.
 */
void EXPORT freeimg_alloc_set(const freeimg_allocator *alloc);

/**
 * @brief Install individual custom allocator hooks.
 * @param malloc_fn  Custom @c malloc implementation (non-NULL).
 * @param calloc_fn  Custom @c calloc implementation (non-NULL).
 * @param realloc_fn Custom @c realloc implementation (non-NULL).
 * @param free_fn    Custom @c free implementation (non-NULL).
 */
void EXPORT freeimg_alloc_set_hooks(freeimg_malloc_fn malloc_fn,
                                    freeimg_calloc_fn calloc_fn,
                                    freeimg_realloc_fn realloc_fn,
                                    freeimg_free_fn free_fn);

/**
 * @brief Copy the active allocator function-pointer table into @p out_alloc.
 * @param out_alloc Destination struct (NULL-safe no-op).
 */
void EXPORT freeimg_alloc_get(freeimg_allocator *out_alloc);

/**
 * @brief Reset ::g_freeimg_alloc back to the standard C RTL allocator.
 */
void EXPORT freeimg_alloc_reset(void);

/**
 * @brief Query whether a custom allocator is currently installed.
 * @return 1 if custom hooks are active, 0 if using standard C RTL.
 */
int EXPORT freeimg_alloc_is_custom(void);

/**
 * @brief Allocate @p size bytes aligned to power-of-two boundary @p alignment
 *        through ::g_freeimg_alloc (zero-initialized).
 * @param size      Requested payload bytes.
 * @param alignment Power-of-two alignment in bytes (e.g. 16, 32, 64).
 * @return Aligned zero-initialized pointer, or NULL on error/OOM.
 */
void EXPORT *freeimg_aligned_malloc(size_t size, size_t alignment);

/**
 * @brief Free a pointer allocated with freeimg_aligned_malloc().
 * @param ptr Pointer to release (NULL-safe).
 */
void EXPORT freeimg_aligned_free(void *ptr);

/**
 * @brief Release a raw buffer allocated via ::g_freeimg_alloc (cross-CRT safe).
 * @param ptr Buffer pointer to free (NULL-safe).
 */
void EXPORT freeimg_mem_free(void *ptr);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_ALLOC_H */
