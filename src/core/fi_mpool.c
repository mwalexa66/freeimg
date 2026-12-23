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
 * @file fi_mpool.c
 * @brief Fixed-block slab memory pool implementation using ::g_freeimg_alloc.
 */

#include "fi_mpool.h"
#include <string.h>

#define FI_MPOOL_DEFAULT_BLOCKS 64

static fi_mpool_chunk *fi_mpool_new_chunk(size_t stride, size_t blocks)
{
    fi_mpool_chunk *chunk;
    size_t data_bytes;

    if (stride == 0 || blocks == 0) {
        return NULL;
    }
    if (blocks > ((size_t)-1 - FI_MPOOL_CHUNK_HDR_SIZE) / stride) {
        return NULL;
    }
    data_bytes = blocks * stride;
    chunk = (fi_mpool_chunk *)g_freeimg_alloc.malloc_fn(FI_MPOOL_CHUNK_HDR_SIZE + data_bytes);
    if (chunk != NULL) {
        chunk->next     = NULL;
        chunk->capacity = blocks;
        chunk->used     = 0;
    }
    return chunk;
}

fi_mpool *fi_mpool_init(size_t block_size, size_t blocks_per_chunk)
{
    fi_mpool *p;
    fi_mpool_chunk *first;
    size_t stride;
    size_t blocks;

    if (block_size == 0 || block_size > ((size_t)-1) - (FI_MPOOL_ALIGN_SIZE - 1)) {
        return NULL;
    }

    stride = FI_MPOOL_ALIGN_UP(block_size);
    if (stride < sizeof(fi_mpool_slot)) {
        stride = FI_MPOOL_ALIGN_UP(sizeof(fi_mpool_slot));
    }

    blocks = (blocks_per_chunk == 0) ? FI_MPOOL_DEFAULT_BLOCKS : blocks_per_chunk;

    p = (fi_mpool *)g_freeimg_alloc.calloc_fn(1, sizeof(fi_mpool));
    if (p == NULL) {
        return NULL;
    }

    first = fi_mpool_new_chunk(stride, blocks);
    if (first == NULL) {
        g_freeimg_alloc.free_fn(p);
        return NULL;
    }

    p->chunks           = first;
    p->tail_chunk       = first;
    p->alloc_chunk      = first;
    p->free_list        = NULL;
    p->block_size       = block_size;
    p->stride           = stride;
    p->blocks_per_chunk = blocks;
    p->active_count     = 0;
    p->total_capacity   = blocks;
    return p;
}

void fi_mpool_clear(fi_mpool *p)
{
    fi_mpool_chunk *curr;
    if (p == NULL) {
        return;
    }
    for (curr = p->chunks; curr != NULL; curr = curr->next) {
        curr->used = 0;
    }
    p->alloc_chunk  = p->chunks;
    p->free_list    = NULL;
    p->active_count = 0;
}

void fi_mpool_kill(fi_mpool *p)
{
    fi_mpool_chunk *curr;
    fi_mpool_chunk *next;

    if (p == NULL) {
        return;
    }
    curr = p->chunks;
    while (curr != NULL) {
        next = curr->next;
        g_freeimg_alloc.free_fn(curr);
        curr = next;
    }
    g_freeimg_alloc.free_fn(p);
}

void *fi_mpool_malloc(fi_mpool *p, size_t size)
{
    fi_mpool_slot *slot;
    fi_mpool_chunk *chunk;
    void *ptr;

    if (p == NULL || p->stride == 0 || size > p->block_size) {
        return NULL;
    }

    if (p->free_list != NULL) {
        slot = p->free_list;
        p->free_list = slot->next;
        slot->next = NULL;
        p->active_count++;
        return (void *)slot;
    }

    chunk = p->alloc_chunk;
    while (chunk != NULL && chunk->used >= chunk->capacity) {
        chunk = chunk->next;
    }

    if (chunk == NULL) {
        if (p->total_capacity > ((size_t)-1) - p->blocks_per_chunk) {
            return NULL;
        }
        chunk = fi_mpool_new_chunk(p->stride, p->blocks_per_chunk);
        if (chunk == NULL) {
            return NULL;
        }
        if (p->tail_chunk != NULL) {
            p->tail_chunk->next = chunk;
        } else {
            p->chunks = chunk;
        }
        p->tail_chunk = chunk;
        p->total_capacity += chunk->capacity;
    }

    p->alloc_chunk = chunk;
    ptr = FI_MPOOL_CHUNK_DATA(chunk) + (chunk->used * p->stride);
    chunk->used++;
    p->active_count++;
    return ptr;
}

void *fi_mpool_calloc(fi_mpool *p, size_t nmemb, size_t size)
{
    size_t total;
    void *ptr;

    if (p == NULL) {
        return NULL;
    }
    if (nmemb != 0 && size > ((size_t)-1) / nmemb) {
        return NULL;
    }
    total = nmemb * size;
    ptr = fi_mpool_malloc(p, total);
    if (ptr != NULL) {
        memset(ptr, 0, p->block_size);
    }
    return ptr;
}

int fi_mpool_owns(const fi_mpool *p, const void *ptr)
{
    const fi_mpool_chunk *chunk;
    const unsigned char *target;

    if (p == NULL || ptr == NULL || p->stride == 0) {
        return 0;
    }
    target = (const unsigned char *)ptr;
    for (chunk = p->chunks; chunk != NULL; chunk = chunk->next) {
        const unsigned char *base = FI_MPOOL_CHUNK_DATA(chunk);
        const unsigned char *end  = base + (chunk->used * p->stride);
        if (target >= base && target < end) {
            if ((size_t)(target - base) % p->stride == 0) {
                return 1;
            }
            return 0;
        }
    }
    return 0;
}

void fi_mpool_free(fi_mpool *p, void *ptr)
{
    fi_mpool_slot *slot;

    if (p == NULL || ptr == NULL || p->active_count == 0) {
        return;
    }
    if (!fi_mpool_owns(p, ptr)) {
        return;
    }
    slot = (fi_mpool_slot *)ptr;
    if (p->free_list == slot) {
        return;
    }
    slot->next = p->free_list;
    p->free_list = slot;
    p->active_count--;
}

size_t fi_mpool_active_count(const fi_mpool *p)
{
    return (p != NULL) ? p->active_count : 0;
}
