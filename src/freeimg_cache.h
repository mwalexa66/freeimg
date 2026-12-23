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
 * @file freeimg_cache.h
 * @brief Thread-safe O(1) byte-bounded LRU image/thumbnail cache and
 *        multi-threaded background slider prefetcher.
 *
 * Designed for high-speed photo viewers, contact sheets, and image sliders:
 * - O(1) lookup via open-addressing hash table (@c fi_htab)
 * - O(1) LRU promotion and eviction via intrusive doubly-linked list (@c fi_dlist)
 * - O(1) zero-fragmentation node allocation via slab pool (@c fi_mpool)
 * - Zero-copy reference-counted bitmap checkout (@c freeimg_cache_acquire /
 *   @c freeimg_cache_release)
 * - Generation-tagged background prefetching over @c freeimg_threadpool +
 *   zero-copy OS memory-mapped I/O (@c freeimg_filemap)
 */

#ifndef FREEIMG_CACHE_H
#define FREEIMG_CACHE_H

#include "freeimg_types.h"
#include "freeimg_thread.h"
#include <stddef.h>
#include <wchar.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Runtime statistics snapshot for ::freeimg_cache. */
typedef struct freeimg_cache_stats {
    size_t entry_count;   /**< Current number of cached bitmaps. */
    size_t max_entries;   /**< Configured entry limit (0 = unlimited). */
    size_t bytes_used;    /**< Current total bitmap memory held (bytes). */
    size_t max_bytes;     /**< Configured byte budget (0 = unlimited). */
    fi_u64 hits;          /**< Cumulative cache hits. */
    fi_u64 misses;        /**< Cumulative cache misses. */
    fi_u64 evictions;     /**< Cumulative LRU evictions. */
} freeimg_cache_stats;

/** @brief Runtime statistics snapshot for ::freeimg_prefetch. */
typedef struct freeimg_prefetch_stats {
    fi_u64 submitted;     /**< Total decode jobs submitted. */
    fi_u64 completed;     /**< Total decode jobs completed and cached. */
    fi_u64 skipped_cached;/**< Requests satisfied without queueing (already cached). */
    fi_u64 cancelled;     /**< Stale jobs cancelled when slider window moved. */
    fi_u64 failed;        /**< Decode jobs that failed to load. */
    size_t in_flight;     /**< Currently queued/active background jobs. */
} freeimg_prefetch_stats;

/**
 * @brief Optional completion callback invoked on a worker thread when a
 *        background prefetch finishes.
 *
 * @note Do NOT unload @p dib inside the callback; it is owned by the cache.
 */
typedef void (*freeimg_prefetch_cb)(const char *key,
                                    freeimg_bitmap *dib,
                                    int success,
                                    void *user_ctx);

/* =========================================================================
 * Thread-Safe O(1) Byte-Bounded LRU Image Cache
 * ========================================================================= */

/**
 * @brief Create a new thread-safe LRU image cache.
 * @param max_entries Maximum cached entries (0 for unlimited).
 * @param max_bytes   Maximum total bitmap bytes (0 for unlimited).
 */
freeimg_cache EXPORT *freeimg_cache_create(size_t max_entries, size_t max_bytes);

/** @brief Destroy a cache and unload all unreferenced bitmaps. */
void EXPORT freeimg_cache_destroy(freeimg_cache *cache);

/** @brief Update entry and byte limits (evicts LRU entries immediately if needed). */
void EXPORT freeimg_cache_set_limits(freeimg_cache *cache,
                                     size_t max_entries,
                                     size_t max_bytes);

/**
 * @brief Insert or replace a bitmap in the cache.
 * @param cache     Target cache.
 * @param key       UTF-8/ASCII lookup key (e.g. file path).
 * @param dib       Bitmap to store.
 * @param take_own  Non-zero to transfer ownership of @p dib to cache;
 *                  zero to clone @p dib so caller retains ownership.
 * @return 1 on success, 0 on failure.
 */
int EXPORT freeimg_cache_put(freeimg_cache *cache,
                             const char *key,
                             freeimg_bitmap *dib,
                             int take_own);

/** @brief Wide-character (@c wchar_t) variant of freeimg_cache_put(). */
int EXPORT freeimg_cache_put_w(freeimg_cache *cache,
                               const wchar_t *key,
                               freeimg_bitmap *dib,
                               int take_own);

/**
 * @brief Look up @p key and increment its reference count (zero-copy checkout).
 *
 * Caller MUST call freeimg_cache_release() when finished reading the bitmap.
 * Returns NULL on cache miss.
 */
freeimg_bitmap EXPORT *freeimg_cache_acquire(freeimg_cache *cache, const char *key);

/** @brief Wide-character (@c wchar_t) variant of freeimg_cache_acquire(). */
freeimg_bitmap EXPORT *freeimg_cache_acquire_w(freeimg_cache *cache, const wchar_t *key);

/** @brief Release a bitmap previously checked out with freeimg_cache_acquire(). */
void EXPORT freeimg_cache_release(freeimg_cache *cache, freeimg_bitmap *dib);

/** @brief Look up @p key and return an independent clone (owned by caller). */
freeimg_bitmap EXPORT *freeimg_cache_get_clone(freeimg_cache *cache, const char *key);

/** @brief Wide-character (@c wchar_t) variant of freeimg_cache_get_clone(). */
freeimg_bitmap EXPORT *freeimg_cache_get_clone_w(freeimg_cache *cache, const wchar_t *key);

/** @brief Return 1 if @p key is currently cached without updating LRU order. */
int EXPORT freeimg_cache_contains(freeimg_cache *cache, const char *key);

/** @brief Wide-character (@c wchar_t) variant of freeimg_cache_contains(). */
int EXPORT freeimg_cache_contains_w(freeimg_cache *cache, const wchar_t *key);

/** @brief Remove a single entry from the cache. Returns 1 if removed. */
int EXPORT freeimg_cache_remove(freeimg_cache *cache, const char *key);

/** @brief Wide-character (@c wchar_t) variant of freeimg_cache_remove(). */
int EXPORT freeimg_cache_remove_w(freeimg_cache *cache, const wchar_t *key);

/** @brief Evict all entries from the cache. */
void EXPORT freeimg_cache_clear(freeimg_cache *cache);

/** @brief Copy a thread-safe statistics snapshot into @p out. */
void EXPORT freeimg_cache_get_stats(freeimg_cache *cache, freeimg_cache_stats *out);

/* =========================================================================
 * Multi-Threaded Background Slider Prefetcher
 * ========================================================================= */

/**
 * @brief Create a background image/thumbnail prefetcher for slider apps.
 *
 * @param cache         Backing LRU cache (NULL to allocate a default 64-item /
 *                      256 MB internal cache owned by the prefetcher).
 * @param pool          Worker thread pool (NULL to use global library pool).
 * @param max_thumb_dim If > 0, decoded images larger than @p max_thumb_dim are
 *                      downscaled proportionally before caching.
 * @param load_flags    Codec load flags passed to @c freeimg_load_auto().
 */
freeimg_prefetch EXPORT *freeimg_prefetch_create(freeimg_cache *cache,
                                                 freeimg_threadpool *pool,
                                                 unsigned int max_thumb_dim,
                                                 int load_flags);

/** @brief Cancel pending work, wait for active workers, and destroy prefetcher. */
void EXPORT freeimg_prefetch_destroy(freeimg_prefetch *pf);

/** @brief Access the backing ::freeimg_cache used by @p pf. */
freeimg_cache EXPORT *freeimg_prefetch_get_cache(freeimg_prefetch *pf);

/** @brief Register an optional completion callback (thread-safe). */
void EXPORT freeimg_prefetch_set_callback(freeimg_prefetch *pf,
                                          freeimg_prefetch_cb cb,
                                          void *user_ctx);

/** @brief Submit a single file path for asynchronous prefetch into the cache. */
int EXPORT freeimg_prefetch_request(freeimg_prefetch *pf, const char *filename);

/** @brief Wide-character (@c wchar_t) variant of freeimg_prefetch_request(). */
int EXPORT freeimg_prefetch_request_w(freeimg_prefetch *pf, const wchar_t *filename);

/**
 * @brief Update the active slider window and prefetch neighbors in distance
 *        priority order (@c current, +1, -1, +2, -2, ...).
 *
 * Automatically cancels queued stale jobs from previous slider positions.
 */
int EXPORT freeimg_prefetch_set_window(freeimg_prefetch *pf,
                                       const char * const *filenames,
                                       size_t count,
                                       size_t current_index,
                                       size_t lookbehind,
                                       size_t lookahead);

/** @brief Wide-character (@c wchar_t) variant of freeimg_prefetch_set_window(). */
int EXPORT freeimg_prefetch_set_window_w(freeimg_prefetch *pf,
                                         const wchar_t * const *filenames,
                                         size_t count,
                                         size_t current_index,
                                         size_t lookbehind,
                                         size_t lookahead);

/**
 * @brief Retrieve a cached image (zero-copy acquire) or decode synchronously
 *        and insert into the cache on a miss.
 *
 * Caller MUST call freeimg_cache_release(freeimg_prefetch_get_cache(pf), dib).
 */
freeimg_bitmap EXPORT *freeimg_prefetch_get_or_load(freeimg_prefetch *pf,
                                                    const char *filename);

/** @brief Wide-character (@c wchar_t) variant of freeimg_prefetch_get_or_load(). */
freeimg_bitmap EXPORT *freeimg_prefetch_get_or_load_w(freeimg_prefetch *pf,
                                                      const wchar_t *filename);

/** @brief Cancel all queued prefetch jobs that have not yet started decoding. */
void EXPORT freeimg_prefetch_cancel_pending(freeimg_prefetch *pf);

/** @brief Block until all currently queued and running prefetch jobs finish. */
void EXPORT freeimg_prefetch_wait_idle(freeimg_prefetch *pf);

/** @brief Retrieve a thread-safe statistics snapshot. */
void EXPORT freeimg_prefetch_get_stats(freeimg_prefetch *pf,
                                       freeimg_prefetch_stats *out);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_CACHE_H */
