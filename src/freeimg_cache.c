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
 * @file freeimg_cache.c
 * @brief Thread-safe O(1) LRU image cache and multi-threaded background
 *        slider prefetcher implementation.
 */

#include "freeimg_cache.h"
#include "freeimg_alloc.h"
#include "freeimg_bitmap.h"
#include "freeimg_plugin.h"
#include "freeimg_toolkit.h"
#include "core/fi_dlist.h"
#include "core/fi_htab.h"
#include "core/fi_mpool.h"
#include "core/fi_sbuf.h"

#include <string.h>

/* =========================================================================
 * LRU Cache Internals
 * ========================================================================= */

typedef struct fi_cache_entry {
    fi_dlist_node   lru_link;   /* Must be first member for intrusive cast */
    char           *key;
    freeimg_bitmap *dib;
    size_t          bytes;
    int             ref_count;
    int             evicted;
} fi_cache_entry;

struct freeimg_cache {
    freeimg_mutex *mtx;
    fi_htab       *by_key;      /* char* -> fi_cache_entry* */
    fi_htab       *by_dib;      /* freeimg_bitmap* -> fi_cache_entry* */
    fi_dlist       lru;         /* head = MRU, tail = LRU */
    fi_mpool      *entry_pool;
    size_t         max_entries;
    size_t         max_bytes;
    size_t         bytes_used;
    fi_u64         hits;
    fi_u64         misses;
    fi_u64         evictions;
};

static size_t fi_hash_ptr_key(const void *key, void *user_ctx) {
    size_t v = (size_t)key;
    (void)user_ctx;
    v ^= v >> 16;
    v *= (size_t)0x45D9F3BUL;
    v ^= v >> 16;
    return v;
}

static void fi_cache_destroy_entry(freeimg_cache *cache, fi_cache_entry *e) {
    if (!e) return;
    if (e->dib) {
        fi_htab_delete(cache->by_dib, e->dib, NULL);
        freeimg_unload(e->dib);
        e->dib = NULL;
    }
    if (e->key) {
        g_freeimg_alloc.free_fn(e->key);
        e->key = NULL;
    }
    fi_mpool_free(cache->entry_pool, e);
}

static void fi_cache_detach_entry(freeimg_cache *cache, fi_cache_entry *e, int count_eviction) {
    fi_dlist_unlink_node(&cache->lru, &e->lru_link);
    fi_htab_delete(cache->by_key, e->key, NULL);
    if (cache->bytes_used >= e->bytes) {
        cache->bytes_used -= e->bytes;
    } else {
        cache->bytes_used = 0;
    }
    e->evicted = 1;
    if (count_eviction) {
        cache->evictions++;
    }
    if (e->ref_count <= 0) {
        fi_cache_destroy_entry(cache, e);
    }
}

static void fi_cache_evict_if_needed(freeimg_cache *cache) {
    while ((cache->max_entries > 0 && cache->lru.size > cache->max_entries) ||
           (cache->max_bytes   > 0 && cache->bytes_used > cache->max_bytes)) {
        fi_cache_entry *victim = (fi_cache_entry *)cache->lru.tail;
        if (!victim) break;
        /* Keep at least 1 entry if a single bitmap exceeds max_bytes? No, enforce strictly unless ref>0 */
        fi_cache_detach_entry(cache, victim, 1);
    }
}

freeimg_cache EXPORT *freeimg_cache_create(size_t max_entries, size_t max_bytes) {
    freeimg_cache *c = (freeimg_cache *)g_freeimg_alloc.calloc_fn(1, sizeof(freeimg_cache));
    if (!c) return NULL;

    c->mtx        = freeimg_mutex_create();
    c->by_key     = fi_htab_init(64, fi_hash_fnv1a_str, fi_cmp_str);
    c->by_dib     = fi_htab_init(64, fi_hash_ptr_key, fi_cmp_ptr);
    c->entry_pool = fi_mpool_init(sizeof(fi_cache_entry), 64);

    if (!c->mtx || !c->by_key || !c->by_dib || !c->entry_pool) {
        freeimg_cache_destroy(c);
        return NULL;
    }

    fi_dlist_init_in(&c->lru);
    c->max_entries = max_entries;
    c->max_bytes   = max_bytes;
    return c;
}

void EXPORT freeimg_cache_destroy(freeimg_cache *cache) {
    if (!cache) return;
    if (cache->mtx) {
        freeimg_mutex_lock(cache->mtx);
        /* Destroy all entries still in LRU list */
        while (cache->lru.head) {
            fi_cache_entry *e = (fi_cache_entry *)cache->lru.head;
            fi_dlist_unlink_node(&cache->lru, &e->lru_link);
            fi_htab_delete(cache->by_key, e->key, NULL);
            fi_cache_destroy_entry(cache, e);
        }
        /* Destroy any evicted-but-still-referenced entries tracked in by_dib */
        if (cache->by_dib) {
            long idx;
            for (idx = fi_htab_first(cache->by_dib); idx >= 0; idx = fi_htab_next(cache->by_dib, idx)) {
                fi_cache_entry *e = (fi_cache_entry *)fi_htab_bucket_val(cache->by_dib, idx);
                if (e) {
                    if (e->dib) { freeimg_unload(e->dib); e->dib = NULL; }
                    if (e->key) { g_freeimg_alloc.free_fn(e->key); e->key = NULL; }
                    fi_mpool_free(cache->entry_pool, e);
                }
            }
        }
        freeimg_mutex_unlock(cache->mtx);
    }

    if (cache->by_key)     fi_htab_kill(cache->by_key, NULL, NULL);
    if (cache->by_dib)     fi_htab_kill(cache->by_dib, NULL, NULL);
    if (cache->entry_pool) fi_mpool_kill(cache->entry_pool);
    if (cache->mtx)        freeimg_mutex_destroy(cache->mtx);
    g_freeimg_alloc.free_fn(cache);
}

void EXPORT freeimg_cache_set_limits(freeimg_cache *cache,
                                     size_t max_entries,
                                     size_t max_bytes) {
    if (!cache) return;
    freeimg_mutex_lock(cache->mtx);
    cache->max_entries = max_entries;
    cache->max_bytes   = max_bytes;
    fi_cache_evict_if_needed(cache);
    freeimg_mutex_unlock(cache->mtx);
}

int EXPORT freeimg_cache_put(freeimg_cache *cache,
                             const char *key,
                             freeimg_bitmap *dib,
                             int take_own) {
    freeimg_bitmap *stored;
    fi_cache_entry *existing;
    fi_cache_entry *entry;
    char *key_dup;
    size_t sz;

    if (!cache || !key || !dib) return 0;

    stored = take_own ? dib : freeimg_clone(dib);
    if (!stored) return 0;

    sz = (size_t)freeimg_get_memory_size(stored);
    key_dup = fi_strdup(key);
    if (!key_dup) {
        if (!take_own) freeimg_unload(stored);
        return 0;
    }

    freeimg_mutex_lock(cache->mtx);

    /* Replace existing entry for same key if present */
    existing = (fi_cache_entry *)fi_htab_search(cache->by_key, key);
    if (existing) {
        fi_cache_detach_entry(cache, existing, 0);
    }

    entry = (fi_cache_entry *)fi_mpool_calloc(cache->entry_pool, 1, sizeof(fi_cache_entry));
    if (!entry) {
        freeimg_mutex_unlock(cache->mtx);
        g_freeimg_alloc.free_fn(key_dup);
        if (!take_own) freeimg_unload(stored);
        return 0;
    }

    entry->key       = key_dup;
    entry->dib       = stored;
    entry->bytes     = sz;
    entry->ref_count = 0;
    entry->evicted   = 0;

    if (fi_htab_insert(cache->by_key, entry->key, entry, NULL) < 0 ||
        fi_htab_insert(cache->by_dib, entry->dib, entry, NULL) < 0) {
        fi_htab_delete(cache->by_key, entry->key, NULL);
        fi_htab_delete(cache->by_dib, entry->dib, NULL);
        fi_mpool_free(cache->entry_pool, entry);
        freeimg_mutex_unlock(cache->mtx);
        g_freeimg_alloc.free_fn(key_dup);
        if (!take_own) freeimg_unload(stored);
        return 0;
    }

    fi_dlist_push_front_node(&cache->lru, &entry->lru_link);
    cache->bytes_used += sz;

    /* Evict LRU entries if over limits (but do not evict the entry we just pushed if it's the only one) */
    while (cache->lru.size > 1 &&
           ((cache->max_entries > 0 && cache->lru.size > cache->max_entries) ||
            (cache->max_bytes   > 0 && cache->bytes_used > cache->max_bytes))) {
        fi_cache_entry *victim = (fi_cache_entry *)cache->lru.tail;
        if (!victim || victim == entry) break;
        fi_cache_detach_entry(cache, victim, 1);
    }

    freeimg_mutex_unlock(cache->mtx);
    return 1;
}

int EXPORT freeimg_cache_put_w(freeimg_cache *cache,
                               const wchar_t *key,
                               freeimg_bitmap *dib,
                               int take_own) {
    char *u8;
    int ok;
    if (!key) return 0;
    u8 = fi_wchar_to_utf8(key);
    if (!u8) return 0;
    ok = freeimg_cache_put(cache, u8, dib, take_own);
    g_freeimg_alloc.free_fn(u8);
    return ok;
}

freeimg_bitmap EXPORT *freeimg_cache_acquire(freeimg_cache *cache, const char *key) {
    fi_cache_entry *e;
    freeimg_bitmap *dib = NULL;

    if (!cache || !key) return NULL;
    freeimg_mutex_lock(cache->mtx);
    e = (fi_cache_entry *)fi_htab_search(cache->by_key, key);
    if (e) {
        /* Promote to MRU head */
        fi_dlist_unlink_node(&cache->lru, &e->lru_link);
        fi_dlist_push_front_node(&cache->lru, &e->lru_link);
        e->ref_count++;
        cache->hits++;
        dib = e->dib;
    } else {
        cache->misses++;
    }
    freeimg_mutex_unlock(cache->mtx);
    return dib;
}

freeimg_bitmap EXPORT *freeimg_cache_acquire_w(freeimg_cache *cache, const wchar_t *key) {
    char *u8;
    freeimg_bitmap *dib;
    if (!key) return NULL;
    u8 = fi_wchar_to_utf8(key);
    if (!u8) return NULL;
    dib = freeimg_cache_acquire(cache, u8);
    g_freeimg_alloc.free_fn(u8);
    return dib;
}

void EXPORT freeimg_cache_release(freeimg_cache *cache, freeimg_bitmap *dib) {
    fi_cache_entry *e;
    if (!cache || !dib) return;
    freeimg_mutex_lock(cache->mtx);
    e = (fi_cache_entry *)fi_htab_search(cache->by_dib, dib);
    if (e) {
        if (e->ref_count > 0) e->ref_count--;
        if (e->evicted && e->ref_count == 0) {
            fi_cache_destroy_entry(cache, e);
        }
    }
    freeimg_mutex_unlock(cache->mtx);
}

freeimg_bitmap EXPORT *freeimg_cache_get_clone(freeimg_cache *cache, const char *key) {
    freeimg_bitmap *ref = freeimg_cache_acquire(cache, key);
    freeimg_bitmap *clone;
    if (!ref) return NULL;
    clone = freeimg_clone(ref);
    freeimg_cache_release(cache, ref);
    return clone;
}

freeimg_bitmap EXPORT *freeimg_cache_get_clone_w(freeimg_cache *cache, const wchar_t *key) {
    char *u8;
    freeimg_bitmap *dib;
    if (!key) return NULL;
    u8 = fi_wchar_to_utf8(key);
    if (!u8) return NULL;
    dib = freeimg_cache_get_clone(cache, u8);
    g_freeimg_alloc.free_fn(u8);
    return dib;
}

int EXPORT freeimg_cache_contains(freeimg_cache *cache, const char *key) {
    int found;
    if (!cache || !key) return 0;
    freeimg_mutex_lock(cache->mtx);
    found = fi_htab_contains(cache->by_key, key);
    freeimg_mutex_unlock(cache->mtx);
    return found;
}

int EXPORT freeimg_cache_contains_w(freeimg_cache *cache, const wchar_t *key) {
    char *u8;
    int found;
    if (!key) return 0;
    u8 = fi_wchar_to_utf8(key);
    if (!u8) return 0;
    found = freeimg_cache_contains(cache, u8);
    g_freeimg_alloc.free_fn(u8);
    return found;
}

int EXPORT freeimg_cache_remove(freeimg_cache *cache, const char *key) {
    fi_cache_entry *e;
    int removed = 0;
    if (!cache || !key) return 0;
    freeimg_mutex_lock(cache->mtx);
    e = (fi_cache_entry *)fi_htab_search(cache->by_key, key);
    if (e) {
        fi_cache_detach_entry(cache, e, 0);
        removed = 1;
    }
    freeimg_mutex_unlock(cache->mtx);
    return removed;
}

int EXPORT freeimg_cache_remove_w(freeimg_cache *cache, const wchar_t *key) {
    char *u8;
    int removed;
    if (!key) return 0;
    u8 = fi_wchar_to_utf8(key);
    if (!u8) return 0;
    removed = freeimg_cache_remove(cache, u8);
    g_freeimg_alloc.free_fn(u8);
    return removed;
}

void EXPORT freeimg_cache_clear(freeimg_cache *cache) {
    if (!cache) return;
    freeimg_mutex_lock(cache->mtx);
    while (cache->lru.head) {
        fi_cache_entry *e = (fi_cache_entry *)cache->lru.head;
        fi_cache_detach_entry(cache, e, 0);
    }
    freeimg_mutex_unlock(cache->mtx);
}

void EXPORT freeimg_cache_get_stats(freeimg_cache *cache, freeimg_cache_stats *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!cache) return;
    freeimg_mutex_lock(cache->mtx);
    out->entry_count = cache->lru.size;
    out->max_entries = cache->max_entries;
    out->bytes_used  = cache->bytes_used;
    out->max_bytes   = cache->max_bytes;
    out->hits        = cache->hits;
    out->misses      = cache->misses;
    out->evictions   = cache->evictions;
    freeimg_mutex_unlock(cache->mtx);
}

/* =========================================================================
 * Multi-Threaded Background Slider Prefetcher
 * ========================================================================= */

struct freeimg_prefetch {
    freeimg_cache      *cache;
    int                 owns_cache;
    freeimg_threadpool *pool;
    unsigned int        max_thumb_dim;
    int                 load_flags;

    freeimg_mutex      *mtx;
    freeimg_event      *idle_ev;
    fi_htab            *inflight;   /* char* key -> (void*)1 */
    fi_u64              generation;
    size_t              in_flight_cnt;

    freeimg_prefetch_cb cb;
    void               *cb_ctx;

    fi_u64              submitted;
    fi_u64              completed;
    fi_u64              skipped_cached;
    fi_u64              cancelled;
    fi_u64              failed;
};

typedef struct fi_prefetch_job {
    freeimg_prefetch *pf;
    char             *key;        /* UTF-8 cache key & narrow path */
    wchar_t          *path_w;     /* Non-NULL if submitted via _w */
    fi_u64            gen;
} fi_prefetch_job;

static freeimg_bitmap *fi_prefetch_decode_one(const freeimg_prefetch *pf,
                                              const char *path,
                                              const wchar_t *path_w) {
    freeimg_bitmap *dib;

    dib = path_w ? freeimg_load_auto_w(path_w, pf->load_flags)
                 : freeimg_load_auto(path, pf->load_flags);
    if (!dib) return NULL;

    if (pf->max_thumb_dim > 0) {
        unsigned w = freeimg_get_width(dib);
        unsigned h = freeimg_get_height(dib);
        if (w > pf->max_thumb_dim || h > pf->max_thumb_dim) {
            unsigned nw, nh;
            freeimg_bitmap *scaled;
            if (w >= h) {
                nw = pf->max_thumb_dim;
                nh = (unsigned)((fi_u64)h * nw / w);
            } else {
                nh = pf->max_thumb_dim;
                nw = (unsigned)((fi_u64)w * nh / h);
            }
            if (nw < 1) nw = 1;
            if (nh < 1) nh = 1;
            scaled = freeimg_rescale(dib, (int)nw, (int)nh, FREEIMG_FILTER_BILINEAR);
            if (scaled) {
                freeimg_unload(dib);
                dib = scaled;
            }
        }
    }
    return dib;
}

static void fi_prefetch_worker(void *arg) {
    fi_prefetch_job *job = (fi_prefetch_job *)arg;
    freeimg_prefetch *pf = job->pf;
    freeimg_bitmap *dib = NULL;
    freeimg_prefetch_cb cb = NULL;
    void *cb_ctx = NULL;
    int stale = 0;
    int ok = 0;

    freeimg_mutex_lock(pf->mtx);
    if (job->gen != pf->generation) {
        stale = 1;
        pf->cancelled++;
    } else {
        cb     = pf->cb;
        cb_ctx = pf->cb_ctx;
    }
    freeimg_mutex_unlock(pf->mtx);

    if (!stale && !freeimg_cache_contains(pf->cache, job->key)) {
        dib = fi_prefetch_decode_one(pf, job->key, job->path_w);
        if (dib) {
            if (freeimg_cache_put(pf->cache, job->key, dib, 1)) {
                ok = 1;
            } else {
                freeimg_unload(dib);
                dib = NULL;
            }
        }
    } else if (!stale) {
        ok = 1;
    }

    if (!stale && cb) {
        freeimg_bitmap *ref = freeimg_cache_acquire(pf->cache, job->key);
        cb(job->key, ref, ok, cb_ctx);
        if (ref) freeimg_cache_release(pf->cache, ref);
    }

    freeimg_mutex_lock(pf->mtx);
    {
        void *old_k = NULL;
        fi_htab_delete(pf->inflight, job->key, &old_k);
        if (old_k) g_freeimg_alloc.free_fn(old_k);
    }
    if (!stale) {
        if (ok) pf->completed++;
        else    pf->failed++;
    }
    if (pf->in_flight_cnt > 0) pf->in_flight_cnt--;
    if (pf->in_flight_cnt == 0) {
        freeimg_event_set(pf->idle_ev);
    }
    freeimg_mutex_unlock(pf->mtx);

    if (job->path_w) g_freeimg_alloc.free_fn(job->path_w);
    g_freeimg_alloc.free_fn(job->key);
    g_freeimg_alloc.free_fn(job);
}

freeimg_prefetch EXPORT *freeimg_prefetch_create(freeimg_cache *cache,
                                                 freeimg_threadpool *pool,
                                                 unsigned int max_thumb_dim,
                                                 int load_flags) {
    freeimg_prefetch *pf = (freeimg_prefetch *)g_freeimg_alloc.calloc_fn(1, sizeof(freeimg_prefetch));
    if (!pf) return NULL;

    if (cache) {
        pf->cache = cache;
        pf->owns_cache = 0;
    } else {
        pf->cache = freeimg_cache_create(64, (size_t)256 * 1024 * 1024);
        pf->owns_cache = 1;
    }

    pf->pool          = pool ? pool : freeimg_get_threadpool();
    pf->max_thumb_dim = max_thumb_dim;
    pf->load_flags    = load_flags;
    pf->mtx           = freeimg_mutex_create();
    pf->idle_ev       = freeimg_event_create(1, 1); /* manual-reset, initially signaled */
    pf->inflight      = fi_htab_init(64, fi_hash_fnv1a_str, fi_cmp_str);
    pf->generation    = 1;

    if (!pf->cache || !pf->pool || !pf->mtx || !pf->idle_ev || !pf->inflight) {
        freeimg_prefetch_destroy(pf);
        return NULL;
    }
    return pf;
}

void EXPORT freeimg_prefetch_destroy(freeimg_prefetch *pf) {
    if (!pf) return;
    if (pf->mtx && pf->idle_ev) {
        freeimg_prefetch_cancel_pending(pf);
        freeimg_prefetch_wait_idle(pf);
    }
    if (pf->inflight) {
        long idx;
        for (idx = fi_htab_first(pf->inflight); idx >= 0; idx = fi_htab_next(pf->inflight, idx)) {
            void *k = fi_htab_bucket_key(pf->inflight, idx);
            if (k) g_freeimg_alloc.free_fn(k);
        }
        fi_htab_kill(pf->inflight, NULL, NULL);
    }
    if (pf->idle_ev) freeimg_event_destroy(pf->idle_ev);
    if (pf->mtx)     freeimg_mutex_destroy(pf->mtx);
    if (pf->owns_cache && pf->cache) freeimg_cache_destroy(pf->cache);
    g_freeimg_alloc.free_fn(pf);
}

freeimg_cache EXPORT *freeimg_prefetch_get_cache(freeimg_prefetch *pf) {
    return pf ? pf->cache : NULL;
}

void EXPORT freeimg_prefetch_set_callback(freeimg_prefetch *pf,
                                          freeimg_prefetch_cb cb,
                                          void *user_ctx) {
    if (!pf) return;
    freeimg_mutex_lock(pf->mtx);
    pf->cb     = cb;
    pf->cb_ctx = user_ctx;
    freeimg_mutex_unlock(pf->mtx);
}

static int fi_prefetch_submit_internal(freeimg_prefetch *pf,
                                       const char *key,
                                       const wchar_t *path_w,
                                       fi_u64 gen) {
    fi_prefetch_job *job;
    char *inf_key;

    if (freeimg_cache_contains(pf->cache, key)) {
        freeimg_mutex_lock(pf->mtx);
        pf->skipped_cached++;
        freeimg_mutex_unlock(pf->mtx);
        return 1;
    }

    freeimg_mutex_lock(pf->mtx);
    if (fi_htab_contains(pf->inflight, key)) {
        freeimg_mutex_unlock(pf->mtx);
        return 1;
    }

    job = (fi_prefetch_job *)g_freeimg_alloc.calloc_fn(1, sizeof(fi_prefetch_job));
    inf_key = fi_strdup(key);
    if (!job || !inf_key) {
        g_freeimg_alloc.free_fn(job);
        g_freeimg_alloc.free_fn(inf_key);
        freeimg_mutex_unlock(pf->mtx);
        return 0;
    }

    job->pf  = pf;
    job->key = fi_strdup(key);
    job->path_w = path_w ? fi_wcsdup(path_w) : NULL;
    job->gen = gen;

    if (!job->key || (path_w && !job->path_w) ||
        fi_htab_insert(pf->inflight, inf_key, (void *)1, NULL) < 0) {
        g_freeimg_alloc.free_fn(job->key);
        g_freeimg_alloc.free_fn(job->path_w);
        g_freeimg_alloc.free_fn(job);
        g_freeimg_alloc.free_fn(inf_key);
        freeimg_mutex_unlock(pf->mtx);
        return 0;
    }

    pf->in_flight_cnt++;
    pf->submitted++;
    freeimg_event_reset(pf->idle_ev);
    freeimg_mutex_unlock(pf->mtx);

    if (freeimg_threadpool_submit(pf->pool, fi_prefetch_worker, job) != 0) {
        /* Fallback: clean up if pool rejected */
        freeimg_mutex_lock(pf->mtx);
        {
            void *old_k = NULL;
            fi_htab_delete(pf->inflight, job->key, &old_k);
            if (old_k) g_freeimg_alloc.free_fn(old_k);
        }
        if (pf->in_flight_cnt > 0) pf->in_flight_cnt--;
        if (pf->in_flight_cnt == 0) freeimg_event_set(pf->idle_ev);
        pf->failed++;
        freeimg_mutex_unlock(pf->mtx);
        g_freeimg_alloc.free_fn(job->path_w);
        g_freeimg_alloc.free_fn(job->key);
        g_freeimg_alloc.free_fn(job);
        return 0;
    }

    return 1;
}

int EXPORT freeimg_prefetch_request(freeimg_prefetch *pf, const char *filename) {
    fi_u64 gen;
    if (!pf || !filename) return 0;
    freeimg_mutex_lock(pf->mtx);
    gen = pf->generation;
    freeimg_mutex_unlock(pf->mtx);
    return fi_prefetch_submit_internal(pf, filename, NULL, gen);
}

int EXPORT freeimg_prefetch_request_w(freeimg_prefetch *pf, const wchar_t *filename) {
    char *u8;
    fi_u64 gen;
    int ok;
    if (!pf || !filename) return 0;
    u8 = fi_wchar_to_utf8(filename);
    if (!u8) return 0;
    freeimg_mutex_lock(pf->mtx);
    gen = pf->generation;
    freeimg_mutex_unlock(pf->mtx);
    ok = fi_prefetch_submit_internal(pf, u8, filename, gen);
    g_freeimg_alloc.free_fn(u8);
    return ok;
}

int EXPORT freeimg_prefetch_set_window(freeimg_prefetch *pf,
                                       const char * const *filenames,
                                       size_t count,
                                       size_t current_index,
                                       size_t lookbehind,
                                       size_t lookahead) {
    fi_u64 gen;
    size_t max_d, d;

    if (!pf || !filenames || count == 0 || current_index >= count) return 0;

    freeimg_mutex_lock(pf->mtx);
    pf->generation++;
    gen = pf->generation;
    freeimg_mutex_unlock(pf->mtx);

    /* Distance-priority submission: current, +1, -1, +2, -2, ... */
    if (filenames[current_index]) {
        fi_prefetch_submit_internal(pf, filenames[current_index], NULL, gen);
    }

    max_d = (lookahead > lookbehind) ? lookahead : lookbehind;
    for (d = 1; d <= max_d; d++) {
        if (d <= lookahead && current_index + d < count && filenames[current_index + d]) {
            fi_prefetch_submit_internal(pf, filenames[current_index + d], NULL, gen);
        }
        if (d <= lookbehind && current_index >= d && filenames[current_index - d]) {
            fi_prefetch_submit_internal(pf, filenames[current_index - d], NULL, gen);
        }
    }
    return 1;
}

int EXPORT freeimg_prefetch_set_window_w(freeimg_prefetch *pf,
                                         const wchar_t * const *filenames,
                                         size_t count,
                                         size_t current_index,
                                         size_t lookbehind,
                                         size_t lookahead) {
    fi_u64 gen;
    size_t max_d, d;

    if (!pf || !filenames || count == 0 || current_index >= count) return 0;

    freeimg_mutex_lock(pf->mtx);
    pf->generation++;
    gen = pf->generation;
    freeimg_mutex_unlock(pf->mtx);

    if (filenames[current_index]) {
        char *u8 = fi_wchar_to_utf8(filenames[current_index]);
        if (u8) {
            fi_prefetch_submit_internal(pf, u8, filenames[current_index], gen);
            g_freeimg_alloc.free_fn(u8);
        }
    }

    max_d = (lookahead > lookbehind) ? lookahead : lookbehind;
    for (d = 1; d <= max_d; d++) {
        if (d <= lookahead && current_index + d < count && filenames[current_index + d]) {
            char *u8 = fi_wchar_to_utf8(filenames[current_index + d]);
            if (u8) {
                fi_prefetch_submit_internal(pf, u8, filenames[current_index + d], gen);
                g_freeimg_alloc.free_fn(u8);
            }
        }
        if (d <= lookbehind && current_index >= d && filenames[current_index - d]) {
            char *u8 = fi_wchar_to_utf8(filenames[current_index - d]);
            if (u8) {
                fi_prefetch_submit_internal(pf, u8, filenames[current_index - d], gen);
                g_freeimg_alloc.free_fn(u8);
            }
        }
    }
    return 1;
}

freeimg_bitmap EXPORT *freeimg_prefetch_get_or_load(freeimg_prefetch *pf,
                                                    const char *filename) {
    freeimg_bitmap *dib;
    if (!pf || !filename) return NULL;
    dib = freeimg_cache_acquire(pf->cache, filename);
    if (dib) return dib;

    dib = fi_prefetch_decode_one(pf, filename, NULL);
    if (!dib) return NULL;
    if (!freeimg_cache_put(pf->cache, filename, dib, 1)) {
        freeimg_unload(dib);
        return NULL;
    }
    return freeimg_cache_acquire(pf->cache, filename);
}

freeimg_bitmap EXPORT *freeimg_prefetch_get_or_load_w(freeimg_prefetch *pf,
                                                      const wchar_t *filename) {
    char *u8;
    freeimg_bitmap *dib;
    if (!pf || !filename) return NULL;
    u8 = fi_wchar_to_utf8(filename);
    if (!u8) return NULL;

    dib = freeimg_cache_acquire(pf->cache, u8);
    if (dib) {
        g_freeimg_alloc.free_fn(u8);
        return dib;
    }

    dib = fi_prefetch_decode_one(pf, u8, filename);
    if (!dib) {
        g_freeimg_alloc.free_fn(u8);
        return NULL;
    }
    if (!freeimg_cache_put(pf->cache, u8, dib, 1)) {
        freeimg_unload(dib);
        g_freeimg_alloc.free_fn(u8);
        return NULL;
    }
    dib = freeimg_cache_acquire(pf->cache, u8);
    g_freeimg_alloc.free_fn(u8);
    return dib;
}

void EXPORT freeimg_prefetch_cancel_pending(freeimg_prefetch *pf) {
    if (!pf) return;
    freeimg_mutex_lock(pf->mtx);
    pf->generation++;
    freeimg_mutex_unlock(pf->mtx);
}

void EXPORT freeimg_prefetch_wait_idle(freeimg_prefetch *pf) {
    if (!pf || !pf->idle_ev) return;
    freeimg_event_wait(pf->idle_ev, FREEIMG_WAIT_INFINITE);
}

void EXPORT freeimg_prefetch_get_stats(freeimg_prefetch *pf,
                                       freeimg_prefetch_stats *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!pf) return;
    freeimg_mutex_lock(pf->mtx);
    out->submitted      = pf->submitted;
    out->completed      = pf->completed;
    out->skipped_cached = pf->skipped_cached;
    out->cancelled      = pf->cancelled;
    out->failed         = pf->failed;
    out->in_flight      = pf->in_flight_cnt;
    freeimg_mutex_unlock(pf->mtx);
}
