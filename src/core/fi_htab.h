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
 * @file fi_htab.h
 * @brief Open-addressing linear-probing hash table with dynamic prime rehashing
 *        (adapted standalone from @c libdglib's @c htab module).
 */

#ifndef FI_HTAB_H
#define FI_HTAB_H

#include "../freeimg_types.h"
#include "../freeimg_alloc.h"
#include <stddef.h>

#define FI_HTAB_EMPTY    0
#define FI_HTAB_OCCUPIED 1
#define FI_HTAB_DELETED  2

typedef size_t (*fi_htab_hash_fn)(const void *key, void *user_ctx);
typedef int    (*fi_htab_cmp_fn)(const void *a, const void *b, void *user_ctx);
typedef void   (*fi_htab_free_fn)(void *ptr, void *user_ctx);

typedef struct fi_htab_bucket {
    size_t        hash;
    void         *key;
    void         *value;
    unsigned char state;
} fi_htab_bucket;

typedef struct fi_htab {
    fi_htab_bucket *buckets;
    size_t          capacity;
    size_t          size;
    size_t          tombstones;
    fi_htab_hash_fn hash_fn;
    fi_htab_cmp_fn  cmp_fn;
    void           *user_ctx;
} fi_htab;

#ifdef __cplusplus
extern "C" {
#endif

/* Built-in hash & compare helpers */
size_t fi_hash_fnv1a_str(const void *key, void *user_ctx);
size_t fi_hash_fnv1a_str_ci(const void *key, void *user_ctx);
size_t fi_hash_u32_key(const void *key, void *user_ctx);
int    fi_cmp_str(const void *a, const void *b, void *user_ctx);
int    fi_cmp_str_ci(const void *a, const void *b, void *user_ctx);
int    fi_cmp_ptr(const void *a, const void *b, void *user_ctx);

/* Hash table lifecycle & operations */
fi_htab *fi_htab_init(size_t initial_capacity, fi_htab_hash_fn hash_fn, fi_htab_cmp_fn cmp_fn);
void     fi_htab_clear(fi_htab *t, fi_htab_free_fn free_key, fi_htab_free_fn free_val);
void     fi_htab_kill(fi_htab *t, fi_htab_free_fn free_key, fi_htab_free_fn free_val);
int      fi_htab_insert(fi_htab *t, void *key, void *value, void **old_value);
void    *fi_htab_search(const fi_htab *t, const void *key);
int      fi_htab_contains(const fi_htab *t, const void *key);
void    *fi_htab_delete(fi_htab *t, const void *key, void **out_key);

/* Iteration (returns -1 on end) */
long     fi_htab_first(const fi_htab *t);
long     fi_htab_next(const fi_htab *t, long prev_idx);
void    *fi_htab_bucket_key(const fi_htab *t, long idx);
void    *fi_htab_bucket_val(const fi_htab *t, long idx);

#ifdef __cplusplus
}
#endif

#endif /* FI_HTAB_H */
