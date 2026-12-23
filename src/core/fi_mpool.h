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
 * @file fi_mpool.h
 * @brief Internal fixed-block slab memory pool with intrusive O(1) free list
 *        (adapted standalone from @c libdglib's @c mpool module).
 */

#ifndef FI_MPOOL_H
#define FI_MPOOL_H

#include "../freeimg_types.h"
#include "../freeimg_alloc.h"
#include <stddef.h>

typedef union fi_mpool_align_u {
    void *ptr_val;
    long long_val;
    double double_val;
    void (*fn_val)(void);
} fi_mpool_align_u;

#define FI_MPOOL_ALIGN_SIZE        (sizeof(fi_mpool_align_u))
#define FI_MPOOL_ALIGN_UP(n)       (((n) + (FI_MPOOL_ALIGN_SIZE - 1)) & ~(FI_MPOOL_ALIGN_SIZE - 1))

typedef struct fi_mpool_slot {
    struct fi_mpool_slot *next;
} fi_mpool_slot;

typedef struct fi_mpool_chunk {
    struct fi_mpool_chunk *next;
    size_t capacity;
    size_t used;
} fi_mpool_chunk;

#define FI_MPOOL_CHUNK_HDR_SIZE    (FI_MPOOL_ALIGN_UP(sizeof(fi_mpool_chunk)))
#define FI_MPOOL_CHUNK_DATA(c)     ((c) != NULL ? ((unsigned char *)(c) + FI_MPOOL_CHUNK_HDR_SIZE) : NULL)

typedef struct fi_mpool {
    fi_mpool_chunk *chunks;
    fi_mpool_chunk *tail_chunk;
    fi_mpool_chunk *alloc_chunk;
    fi_mpool_slot  *free_list;
    size_t block_size;
    size_t stride;
    size_t blocks_per_chunk;
    size_t active_count;
    size_t total_capacity;
} fi_mpool;

#ifdef __cplusplus
extern "C" {
#endif

fi_mpool *fi_mpool_init(size_t block_size, size_t blocks_per_chunk);
void      fi_mpool_clear(fi_mpool *p);
void      fi_mpool_kill(fi_mpool *p);
void     *fi_mpool_malloc(fi_mpool *p, size_t size);
void     *fi_mpool_calloc(fi_mpool *p, size_t nmemb, size_t size);
void      fi_mpool_free(fi_mpool *p, void *ptr);
int       fi_mpool_owns(const fi_mpool *p, const void *ptr);
size_t    fi_mpool_active_count(const fi_mpool *p);

#ifdef __cplusplus
}
#endif

#endif /* FI_MPOOL_H */
