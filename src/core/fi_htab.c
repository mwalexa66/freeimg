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
 * @file fi_htab.c
 * @brief Open-addressing hash table implementation with FNV-1a hashing.
 */

#include "fi_htab.h"
#include <string.h>

static const size_t g_fi_primes[] = {
    17, 37, 67, 131, 257, 521, 1031, 2053, 4099, 8209,
    16411, 32771, 65537, 131101, 262147, 524309, 1048583,
    2097169, 4194319, 8388617, 16777259
};

static size_t fi_next_prime(size_t n)
{
    size_t i;
    size_t count = sizeof(g_fi_primes) / sizeof(g_fi_primes[0]);
    for (i = 0; i < count; i++) {
        if (g_fi_primes[i] >= n) {
            return g_fi_primes[i];
        }
    }
    if ((n & 1U) == 0U) {
        n++;
    }
    return n;
}

static unsigned char fi_ascii_lower(unsigned char c)
{
    if (c >= (unsigned char)'A' && c <= (unsigned char)'Z') {
        return (unsigned char)(c + ('a' - 'A'));
    }
    return c;
}

size_t fi_hash_fnv1a_str(const void *key, void *user_ctx)
{
    const unsigned char *s = (const unsigned char *)key;
    size_t h = (size_t)2166136261UL;
    (void)user_ctx;
    if (s == NULL) {
        return 0;
    }
    while (*s != 0) {
        h ^= (size_t)(*s);
        h *= (size_t)16777619UL;
        s++;
    }
    return h;
}

size_t fi_hash_fnv1a_str_ci(const void *key, void *user_ctx)
{
    const unsigned char *s = (const unsigned char *)key;
    size_t h = (size_t)2166136261UL;
    (void)user_ctx;
    if (s == NULL) {
        return 0;
    }
    while (*s != 0) {
        h ^= (size_t)fi_ascii_lower(*s);
        h *= (size_t)16777619UL;
        s++;
    }
    return h;
}

size_t fi_hash_u32_key(const void *key, void *user_ctx)
{
    size_t x = (size_t)key;
    (void)user_ctx;
    x = ((x >> 16) ^ x) * (size_t)0x45d9f3bUL;
    x = ((x >> 16) ^ x) * (size_t)0x45d9f3bUL;
    x = (x >> 16) ^ x;
    return x;
}

int fi_cmp_str(const void *a, const void *b, void *user_ctx)
{
    (void)user_ctx;
    if (a == b) {
        return 0;
    }
    if (a == NULL) {
        return -1;
    }
    if (b == NULL) {
        return 1;
    }
    return strcmp((const char *)a, (const char *)b);
}

int fi_cmp_str_ci(const void *a, const void *b, void *user_ctx)
{
    const unsigned char *sa = (const unsigned char *)a;
    const unsigned char *sb = (const unsigned char *)b;
    (void)user_ctx;
    if (sa == sb) {
        return 0;
    }
    if (sa == NULL) {
        return -1;
    }
    if (sb == NULL) {
        return 1;
    }
    while (*sa != 0 && *sb != 0) {
        unsigned char ca = fi_ascii_lower(*sa);
        unsigned char cb = fi_ascii_lower(*sb);
        if (ca != cb) {
            return (ca < cb) ? -1 : 1;
        }
        sa++;
        sb++;
    }
    if (*sa == *sb) {
        return 0;
    }
    return (*sa < *sb) ? -1 : 1;
}

int fi_cmp_ptr(const void *a, const void *b, void *user_ctx)
{
    (void)user_ctx;
    if (a == b) {
        return 0;
    }
    return (a < b) ? -1 : 1;
}

fi_htab *fi_htab_init(size_t initial_capacity, fi_htab_hash_fn hash_fn, fi_htab_cmp_fn cmp_fn)
{
    fi_htab *t;
    size_t cap;

    cap = fi_next_prime((initial_capacity < 17) ? 17 : initial_capacity);
    t = (fi_htab *)g_freeimg_alloc.calloc_fn(1, sizeof(fi_htab));
    if (t == NULL) {
        return NULL;
    }
    t->buckets = (fi_htab_bucket *)g_freeimg_alloc.calloc_fn(cap, sizeof(fi_htab_bucket));
    if (t->buckets == NULL) {
        g_freeimg_alloc.free_fn(t);
        return NULL;
    }
    t->capacity   = cap;
    t->size       = 0;
    t->tombstones = 0;
    t->hash_fn    = (hash_fn != NULL) ? hash_fn : fi_hash_fnv1a_str;
    t->cmp_fn     = (cmp_fn  != NULL) ? cmp_fn  : fi_cmp_str;
    t->user_ctx   = NULL;
    return t;
}

static int fi_htab_rehash(fi_htab *t, size_t new_cap)
{
    fi_htab_bucket *nb;
    size_t i;

    new_cap = fi_next_prime(new_cap);
    nb = (fi_htab_bucket *)g_freeimg_alloc.calloc_fn(new_cap, sizeof(fi_htab_bucket));
    if (nb == NULL) {
        return -1;
    }

    for (i = 0; i < t->capacity; i++) {
        if (t->buckets[i].state == FI_HTAB_OCCUPIED) {
            size_t idx = t->buckets[i].hash % new_cap;
            while (nb[idx].state == FI_HTAB_OCCUPIED) {
                idx++;
                if (idx == new_cap) {
                    idx = 0;
                }
            }
            nb[idx] = t->buckets[i];
        }
    }

    g_freeimg_alloc.free_fn(t->buckets);
    t->buckets    = nb;
    t->capacity   = new_cap;
    t->tombstones = 0;
    return 0;
}

void fi_htab_clear(fi_htab *t, fi_htab_free_fn free_key, fi_htab_free_fn free_val)
{
    size_t i;
    if (t == NULL || t->buckets == NULL) {
        return;
    }
    for (i = 0; i < t->capacity; i++) {
        if (t->buckets[i].state == FI_HTAB_OCCUPIED) {
            if (free_val != NULL) {
                free_val(t->buckets[i].value, t->user_ctx);
            }
            if (free_key != NULL) {
                free_key(t->buckets[i].key, t->user_ctx);
            }
        }
        t->buckets[i].state = FI_HTAB_EMPTY;
        t->buckets[i].key   = NULL;
        t->buckets[i].value = NULL;
        t->buckets[i].hash  = 0;
    }
    t->size       = 0;
    t->tombstones = 0;
}

void fi_htab_kill(fi_htab *t, fi_htab_free_fn free_key, fi_htab_free_fn free_val)
{
    if (t == NULL) {
        return;
    }
    fi_htab_clear(t, free_key, free_val);
    if (t->buckets != NULL) {
        g_freeimg_alloc.free_fn(t->buckets);
    }
    g_freeimg_alloc.free_fn(t);
}

int fi_htab_insert(fi_htab *t, void *key, void *value, void **old_value)
{
    size_t h;
    size_t idx;
    size_t first_del;
    int has_del = 0;
    size_t probes = 0;

    if (t == NULL || t->buckets == NULL) {
        return -1;
    }

    if ((t->size + t->tombstones + 1) * 3 >= t->capacity * 2) {
        size_t next_cap = (t->size * 2 >= t->capacity) ? (t->capacity * 2) : t->capacity;
        if (fi_htab_rehash(t, next_cap) != 0) {
            return -1;
        }
    }

    h = t->hash_fn(key, t->user_ctx);
    idx = h % t->capacity;
    first_del = 0;

    while (probes < t->capacity) {
        fi_htab_bucket *b = &t->buckets[idx];
        if (b->state == FI_HTAB_EMPTY) {
            size_t dst = has_del ? first_del : idx;
            if (has_del) {
                t->tombstones--;
            }
            t->buckets[dst].hash  = h;
            t->buckets[dst].key   = key;
            t->buckets[dst].value = value;
            t->buckets[dst].state = FI_HTAB_OCCUPIED;
            t->size++;
            return 0;
        }
        if (b->state == FI_HTAB_DELETED) {
            if (!has_del) {
                first_del = idx;
                has_del = 1;
            }
        } else if (b->hash == h && t->cmp_fn(b->key, key, t->user_ctx) == 0) {
            if (old_value != NULL) {
                *old_value = b->value;
            }
            b->value = value;
            return 1;
        }
        idx++;
        if (idx == t->capacity) {
            idx = 0;
        }
        probes++;
    }

    if (has_del) {
        t->tombstones--;
        t->buckets[first_del].hash  = h;
        t->buckets[first_del].key   = key;
        t->buckets[first_del].value = value;
        t->buckets[first_del].state = FI_HTAB_OCCUPIED;
        t->size++;
        return 0;
    }
    return -1;
}

static long fi_htab_find_slot(const fi_htab *t, const void *key)
{
    size_t h;
    size_t idx;
    size_t probes = 0;

    if (t == NULL || t->buckets == NULL || t->size == 0) {
        return -1L;
    }
    h = t->hash_fn(key, t->user_ctx);
    idx = h % t->capacity;
    while (probes < t->capacity) {
        const fi_htab_bucket *b = &t->buckets[idx];
        if (b->state == FI_HTAB_EMPTY) {
            return -1L;
        }
        if (b->state == FI_HTAB_OCCUPIED &&
            b->hash == h &&
            t->cmp_fn(b->key, key, t->user_ctx) == 0) {
            return (long)idx;
        }
        idx++;
        if (idx == t->capacity) {
            idx = 0;
        }
        probes++;
    }
    return -1L;
}

void *fi_htab_search(const fi_htab *t, const void *key)
{
    long slot = fi_htab_find_slot(t, key);
    if (slot < 0L) {
        return NULL;
    }
    return t->buckets[slot].value;
}

int fi_htab_contains(const fi_htab *t, const void *key)
{
    return (fi_htab_find_slot(t, key) >= 0L) ? 1 : 0;
}

void *fi_htab_delete(fi_htab *t, const void *key, void **out_key)
{
    long slot = fi_htab_find_slot(t, key);
    void *val;

    if (slot < 0L) {
        return NULL;
    }
    val = t->buckets[slot].value;
    if (out_key != NULL) {
        *out_key = t->buckets[slot].key;
    }
    t->buckets[slot].state = FI_HTAB_DELETED;
    t->buckets[slot].key   = NULL;
    t->buckets[slot].value = NULL;
    t->size--;
    t->tombstones++;
    return val;
}

long fi_htab_first(const fi_htab *t)
{
    return fi_htab_next(t, -1L);
}

long fi_htab_next(const fi_htab *t, long prev_idx)
{
    size_t i;
    if (t == NULL || t->buckets == NULL || t->size == 0) {
        return -1L;
    }
    i = (prev_idx < 0L) ? 0 : ((size_t)prev_idx + 1);
    while (i < t->capacity) {
        if (t->buckets[i].state == FI_HTAB_OCCUPIED) {
            return (long)i;
        }
        i++;
    }
    return -1L;
}

void *fi_htab_bucket_key(const fi_htab *t, long idx)
{
    if (t == NULL || idx < 0L || (size_t)idx >= t->capacity) {
        return NULL;
    }
    if (t->buckets[idx].state != FI_HTAB_OCCUPIED) {
        return NULL;
    }
    return t->buckets[idx].key;
}

void *fi_htab_bucket_val(const fi_htab *t, long idx)
{
    if (t == NULL || idx < 0L || (size_t)idx >= t->capacity) {
        return NULL;
    }
    if (t->buckets[idx].state != FI_HTAB_OCCUPIED) {
        return NULL;
    }
    return t->buckets[idx].value;
}
