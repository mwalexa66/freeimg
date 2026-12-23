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
 * @file fi_arena.c
 * @brief Region-based linear bump allocator implementation.
 */

#include "fi_arena.h"
#include <string.h>

#define FI_ARENA_MAX_AUTO_BLOCK ((size_t)16 * 1024 * 1024)

static int fi_arena_is_pow2(size_t n)
{
    return (n != 0 && (n & (n - 1)) == 0) ? 1 : 0;
}

static size_t fi_arena_align_off(const unsigned char *base, size_t offset, size_t align)
{
    size_t addr = (size_t)(base + offset);
    size_t rem  = addr & (align - 1);
    if (rem != 0) {
        size_t pad = align - rem;
        if (pad > ((size_t)-1) - offset) {
            return (size_t)-1;
        }
        offset += pad;
    }
    return offset;
}

static fi_arena_block *fi_arena_new_block(size_t capacity)
{
    fi_arena_block *b;

    if (capacity == 0 || capacity > ((size_t)-1 - FI_ARENA_BLOCK_HDR_SIZE)) {
        return NULL;
    }
    b = (fi_arena_block *)g_freeimg_alloc.malloc_fn(FI_ARENA_BLOCK_HDR_SIZE + capacity);
    if (b != NULL) {
        b->next     = NULL;
        b->capacity = capacity;
        b->used     = 0;
    }
    return b;
}

fi_arena *fi_arena_init(size_t block_size, int auto_grow)
{
    fi_arena *a;
    fi_arena_block *first;
    size_t cap;

    cap = (block_size == 0) ? FI_ARENA_DEFAULT_BLOCK_SIZE : block_size;
    a = (fi_arena *)g_freeimg_alloc.calloc_fn(1, sizeof(fi_arena));
    if (a == NULL) {
        return NULL;
    }
    first = fi_arena_new_block(cap);
    if (first == NULL) {
        g_freeimg_alloc.free_fn(a);
        return NULL;
    }
    a->head               = first;
    a->tail               = first;
    a->curr               = first;
    a->default_block_size = cap;
    a->total_allocated    = 0;
    a->total_capacity     = cap;
    a->auto_grow          = (auto_grow != 0) ? 1 : 0;
    return a;
}

void fi_arena_clear(fi_arena *a)
{
    fi_arena_block *b;
    if (a == NULL) {
        return;
    }
    for (b = a->head; b != NULL; b = b->next) {
        b->used = 0;
    }
    a->curr            = a->head;
    a->total_allocated = 0;
}

void fi_arena_kill(fi_arena *a)
{
    fi_arena_block *b;
    fi_arena_block *next;
    if (a == NULL) {
        return;
    }
    b = a->head;
    while (b != NULL) {
        next = b->next;
        g_freeimg_alloc.free_fn(b);
        b = next;
    }
    g_freeimg_alloc.free_fn(a);
}

void *fi_arena_alloc_aligned(fi_arena *a, size_t size, size_t alignment)
{
    fi_arena_block *b;
    unsigned char *base;
    size_t aligned_off;
    size_t new_used;
    size_t min_cap;
    size_t cap;

    if (a == NULL || size == 0 || !fi_arena_is_pow2(alignment)) {
        return NULL;
    }

    b = a->curr;
    while (b != NULL) {
        base = FI_ARENA_BLOCK_DATA(b);
        aligned_off = fi_arena_align_off(base, b->used, alignment);
        if (aligned_off != (size_t)-1 &&
            aligned_off <= b->capacity &&
            size <= b->capacity - aligned_off) {
            new_used = aligned_off + size;
            a->total_allocated += (new_used - b->used);
            b->used = new_used;
            a->curr = b;
            return (void *)(base + aligned_off);
        }
        b = b->next;
    }

    if (size > ((size_t)-1) - alignment) {
        return NULL;
    }
    min_cap = size + (alignment - 1);
    cap = a->default_block_size;
    if (a->auto_grow && a->tail != NULL) {
        if (a->tail->capacity < FI_ARENA_MAX_AUTO_BLOCK) {
            cap = (a->tail->capacity > FI_ARENA_MAX_AUTO_BLOCK / 2)
                  ? FI_ARENA_MAX_AUTO_BLOCK
                  : (a->tail->capacity * 2);
        } else {
            cap = FI_ARENA_MAX_AUTO_BLOCK;
        }
    }
    if (cap < min_cap) {
        cap = min_cap;
    }

    b = fi_arena_new_block(cap);
    if (b == NULL) {
        return NULL;
    }
    if (a->tail != NULL) {
        a->tail->next = b;
    } else {
        a->head = b;
    }
    a->tail = b;
    a->curr = b;
    a->total_capacity += cap;

    base = FI_ARENA_BLOCK_DATA(b);
    aligned_off = fi_arena_align_off(base, 0, alignment);
    if (aligned_off == (size_t)-1 || aligned_off + size > b->capacity) {
        return NULL;
    }
    b->used = aligned_off + size;
    a->total_allocated += b->used;
    return (void *)(base + aligned_off);
}

void *fi_arena_alloc(fi_arena *a, size_t size)
{
    return fi_arena_alloc_aligned(a, size, FI_ARENA_DEFAULT_ALIGN);
}

void *fi_arena_calloc(fi_arena *a, size_t nmemb, size_t size)
{
    size_t total;
    void *ptr;

    if (a == NULL || nmemb == 0 || size == 0) {
        return NULL;
    }
    if (size > ((size_t)-1) / nmemb) {
        return NULL;
    }
    total = nmemb * size;
    ptr = fi_arena_alloc_aligned(a, total, FI_ARENA_DEFAULT_ALIGN);
    if (ptr != NULL) {
        memset(ptr, 0, total);
    }
    return ptr;
}

char *fi_arena_strdup(fi_arena *a, const char *str)
{
    size_t len;
    char *copy;
    if (a == NULL || str == NULL) {
        return NULL;
    }
    len = strlen(str);
    copy = (char *)fi_arena_alloc_aligned(a, len + 1, 1);
    if (copy != NULL) {
        memcpy(copy, str, len + 1);
    }
    return copy;
}

void *fi_arena_memdup(fi_arena *a, const void *src, size_t size)
{
    void *copy;
    if (a == NULL || src == NULL || size == 0) {
        return NULL;
    }
    copy = fi_arena_alloc(a, size);
    if (copy != NULL) {
        memcpy(copy, src, size);
    }
    return copy;
}

fi_arena_mark fi_arena_save(const fi_arena *a)
{
    fi_arena_mark m;
    if (a == NULL || a->curr == NULL) {
        m.block = NULL;
        m.used  = 0;
        return m;
    }
    m.block = a->curr;
    m.used  = a->curr->used;
    return m;
}

void fi_arena_restore(fi_arena *a, fi_arena_mark mark)
{
    fi_arena_block *b;
    size_t total = 0;
    int found = 0;

    if (a == NULL || mark.block == NULL) {
        return;
    }
    for (b = a->head; b != NULL; b = b->next) {
        if (b == mark.block) {
            found = 1;
            break;
        }
    }
    if (!found || mark.used > mark.block->capacity) {
        return;
    }
    mark.block->used = mark.used;
    for (b = mark.block->next; b != NULL; b = b->next) {
        b->used = 0;
    }
    a->curr = mark.block;
    for (b = a->head; b != NULL; b = b->next) {
        total += b->used;
    }
    a->total_allocated = total;
}
