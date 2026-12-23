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
 * @file freeimg_alloc.c
 * @brief Implementation of the zero-overhead global allocator table
 *        (::g_freeimg_alloc) and cache-line-aligned allocation helpers.
 */

#include "freeimg_alloc.h"
#include <stdlib.h>
#include <string.h>

freeimg_allocator g_freeimg_alloc = { NULL, NULL, NULL, NULL };
static int g_freeimg_alloc_custom = 0;

void EXPORT freeimg_alloc_init(void)
{
    g_freeimg_alloc.malloc_fn  = malloc;
    g_freeimg_alloc.calloc_fn  = calloc;
    g_freeimg_alloc.realloc_fn = realloc;
    g_freeimg_alloc.free_fn    = free;
    g_freeimg_alloc_custom     = 0;
}

#if defined(BUILDING_SO) && (defined(__GNUC__) || defined(__clang__))
static void freeimg_so_alloc_init(void) __attribute__((constructor));
static void freeimg_so_alloc_init(void)
{
    freeimg_alloc_init();
}
#endif

void EXPORT freeimg_alloc_set(const freeimg_allocator *alloc)
{
    if (alloc == NULL) {
        freeimg_alloc_init();
        return;
    }
    g_freeimg_alloc.malloc_fn  = alloc->malloc_fn;
    g_freeimg_alloc.calloc_fn  = alloc->calloc_fn;
    g_freeimg_alloc.realloc_fn = alloc->realloc_fn;
    g_freeimg_alloc.free_fn    = alloc->free_fn;
    g_freeimg_alloc_custom     = 1;
}

void EXPORT freeimg_alloc_set_hooks(freeimg_malloc_fn malloc_fn,
                                    freeimg_calloc_fn calloc_fn,
                                    freeimg_realloc_fn realloc_fn,
                                    freeimg_free_fn free_fn)
{
    g_freeimg_alloc.malloc_fn  = malloc_fn;
    g_freeimg_alloc.calloc_fn  = calloc_fn;
    g_freeimg_alloc.realloc_fn = realloc_fn;
    g_freeimg_alloc.free_fn    = free_fn;
    g_freeimg_alloc_custom     = 1;
}

void EXPORT freeimg_alloc_get(freeimg_allocator *out_alloc)
{
    if (out_alloc == NULL) {
        return;
    }
    *out_alloc = g_freeimg_alloc;
}

void EXPORT freeimg_alloc_reset(void)
{
    freeimg_alloc_init();
}

int EXPORT freeimg_alloc_is_custom(void)
{
    return g_freeimg_alloc_custom;
}

void EXPORT *freeimg_aligned_malloc(size_t size, size_t alignment)
{
    size_t align;
    size_t extra;
    size_t total;
    unsigned char *raw;
    size_t raw_addr;
    size_t aligned_addr;
    void **backptr;

    if (size == 0) {
        return NULL;
    }
    if (g_freeimg_alloc.malloc_fn == NULL) {
        freeimg_alloc_init();
    }

    align = alignment;
    if (align < sizeof(void *)) {
        align = sizeof(void *);
    }
    if ((align & (align - 1)) != 0) {
        return NULL;
    }

    extra = align - 1 + sizeof(void *);
    if (size > ((size_t)-1) - extra) {
        return NULL;
    }
    total = size + extra;

    raw = (unsigned char *)g_freeimg_alloc.calloc_fn(1, total);
    if (raw == NULL) {
        return NULL;
    }

    raw_addr = (size_t)(raw + sizeof(void *));
    aligned_addr = (raw_addr + (align - 1)) & ~(align - 1);
    backptr = (void **)(aligned_addr - sizeof(void *));
    *backptr = (void *)raw;

    return (void *)aligned_addr;
}

void EXPORT freeimg_aligned_free(void *ptr)
{
    void **backptr;
    void *raw;

    if (ptr == NULL) {
        return;
    }
    backptr = (void **)((unsigned char *)ptr - sizeof(void *));
    raw = *backptr;
    g_freeimg_alloc.free_fn(raw);
}

void EXPORT freeimg_mem_free(void *ptr)
{
    if (ptr == NULL) {
        return;
    }
    g_freeimg_alloc.free_fn(ptr);
}
