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
 * @file freeimg_thread.h
 * @brief Cross-platform (Win32/Win64 & POSIX pthreads) synchronization
 *        primitives and persistent parallel worker thread pool.
 *
 * Completely hides OS headers behind opaque handles while staying strictly
 * ANSI C89/C90 compliant.
 */

#ifndef FREEIMG_THREAD_H
#define FREEIMG_THREAD_H

#include "freeimg_types.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FREEIMG_WAIT_INFINITE 0xFFFFFFFFUL
#define FREEIMG_WAIT_OK       0
#define FREEIMG_WAIT_TIMEOUT  1
#define FREEIMG_WAIT_ERR     -1

typedef struct freeimg_mutex freeimg_mutex;
typedef struct freeimg_event freeimg_event;

/** @brief Background task callback signature for ::freeimg_threadpool. */
typedef void (*freeimg_job_fn)(void *arg);

/**
 * @brief Parallel-for range worker callback processing indices @c [start, end).
 * @param start    Inclusive start index.
 * @param end      Exclusive end index.
 * @param user_ctx Caller context pointer.
 */
typedef void (*freeimg_range_fn)(size_t start, size_t end, void *user_ctx);

/* Mutex primitives */
freeimg_mutex EXPORT *freeimg_mutex_create(void);
void          EXPORT  freeimg_mutex_destroy(freeimg_mutex *mtx);
void          EXPORT  freeimg_mutex_lock(freeimg_mutex *mtx);
int           EXPORT  freeimg_mutex_trylock(freeimg_mutex *mtx);
void          EXPORT  freeimg_mutex_unlock(freeimg_mutex *mtx);

/* Event primitives */
freeimg_event EXPORT *freeimg_event_create(int manual_reset, int initial_state);
void          EXPORT  freeimg_event_destroy(freeimg_event *ev);
int           EXPORT  freeimg_event_set(freeimg_event *ev);
int           EXPORT  freeimg_event_reset(freeimg_event *ev);
int           EXPORT  freeimg_event_wait(freeimg_event *ev, unsigned long timeout_ms);

/* CPU & sleep helpers */
unsigned int  EXPORT  freeimg_cpu_count(void);
void          EXPORT  freeimg_sleep_ms(unsigned long ms);

/* Worker thread pool */
freeimg_threadpool EXPORT *freeimg_threadpool_create(unsigned int num_threads);
void               EXPORT  freeimg_threadpool_destroy(freeimg_threadpool *pool);
unsigned int       EXPORT  freeimg_threadpool_size(const freeimg_threadpool *pool);
int                EXPORT  freeimg_threadpool_submit(freeimg_threadpool *pool,
                                                     freeimg_job_fn fn,
                                                     void *arg);
void               EXPORT  freeimg_threadpool_wait_idle(freeimg_threadpool *pool);
void               EXPORT  freeimg_threadpool_parallel_for(freeimg_threadpool *pool,
                                                           size_t count,
                                                           size_t min_grain,
                                                           freeimg_range_fn fn,
                                                           void *user_ctx);

/* Global shared library thread pool control */
void               EXPORT  freeimg_set_thread_count(unsigned int num_threads);
unsigned int       EXPORT  freeimg_get_thread_count(void);
freeimg_threadpool EXPORT *freeimg_get_threadpool(void);
void                       freeimg_threadpool_global_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_THREAD_H */
