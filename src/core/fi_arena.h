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
 * @file fi_arena.h
 * @brief Region-based linear bump allocator with LIFO checkpoints and O(1)
 *        per-frame teardown (adapted standalone from @c libdglib's @c arena).
 */

#ifndef FI_ARENA_H
#define FI_ARENA_H

#include "../freeimg_types.h"
#include "../freeimg_alloc.h"
#include <stddef.h>

#define FI_ARENA_DEFAULT_BLOCK_SIZE ((size_t)65536)

typedef union fi_arena_align_u {
    void *ptr_val;
    long long_val;
    double double_val;
    void (*fn_val)(void);
} fi_arena_align_u;

#define FI_ARENA_DEFAULT_ALIGN (sizeof(fi_arena_align_u))

typedef struct fi_arena_block {
    struct fi_arena_block *next;
    size_t capacity;
    size_t used;
} fi_arena_block;

#define FI_ARENA_BLOCK_HDR_SIZE \
    ((sizeof(fi_arena_block) + (FI_ARENA_DEFAULT_ALIGN - 1)) & ~(FI_ARENA_DEFAULT_ALIGN - 1))

#define FI_ARENA_BLOCK_DATA(b) ((unsigned char *)(b) + FI_ARENA_BLOCK_HDR_SIZE)

typedef struct fi_arena_mark {
    fi_arena_block *block;
    size_t used;
} fi_arena_mark;

typedef struct fi_arena {
    fi_arena_block *head;
    fi_arena_block *tail;
    fi_arena_block *curr;
    size_t default_block_size;
    size_t total_allocated;
    size_t total_capacity;
    int    auto_grow;
} fi_arena;

#ifdef __cplusplus
extern "C" {
#endif

fi_arena     *fi_arena_init(size_t block_size, int auto_grow);
void          fi_arena_clear(fi_arena *a);
void          fi_arena_kill(fi_arena *a);
void         *fi_arena_alloc(fi_arena *a, size_t size);
void         *fi_arena_calloc(fi_arena *a, size_t nmemb, size_t size);
void         *fi_arena_alloc_aligned(fi_arena *a, size_t size, size_t alignment);
char         *fi_arena_strdup(fi_arena *a, const char *str);
void         *fi_arena_memdup(fi_arena *a, const void *src, size_t size);
fi_arena_mark fi_arena_save(const fi_arena *a);
void          fi_arena_restore(fi_arena *a, fi_arena_mark mark);

#ifdef __cplusplus
}
#endif

#endif /* FI_ARENA_H */
