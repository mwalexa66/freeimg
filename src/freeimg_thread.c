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
 * @file freeimg_thread.c
 * @brief Cross-platform Win32/POSIX mutex, event, and persistent parallel
 *        worker thread pool implementation.
 */

#if !defined(_WIN32) && !defined(_WIN64)
#  ifndef _POSIX_C_SOURCE
#    define _POSIX_C_SOURCE 200809L
#  endif
#  include <pthread.h>
#  include <time.h>
#  include <unistd.h>
#  include <errno.h>
#endif

#include "freeimg_thread.h"
#include "freeimg_alloc.h"
#include <string.h>

#if defined(_WIN32) || defined(_WIN64)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

/* =========================================================================
 * Platform Mutex & Event Primitives
 * ========================================================================= */
#if defined(_WIN32) || defined(_WIN64)

struct freeimg_mutex {
    CRITICAL_SECTION cs;
};

struct freeimg_event {
    HANDLE handle;
};

freeimg_mutex EXPORT *freeimg_mutex_create(void)
{
    freeimg_mutex *m = (freeimg_mutex *)g_freeimg_alloc.malloc_fn(sizeof(freeimg_mutex));
    if (m == NULL) {
        return NULL;
    }
    InitializeCriticalSection(&m->cs);
    return m;
}

void EXPORT freeimg_mutex_destroy(freeimg_mutex *mtx)
{
    if (mtx == NULL) {
        return;
    }
    DeleteCriticalSection(&mtx->cs);
    g_freeimg_alloc.free_fn(mtx);
}

void EXPORT freeimg_mutex_lock(freeimg_mutex *mtx)
{
    if (mtx != NULL) {
        EnterCriticalSection(&mtx->cs);
    }
}

int EXPORT freeimg_mutex_trylock(freeimg_mutex *mtx)
{
    if (mtx == NULL) {
        return 0;
    }
    return TryEnterCriticalSection(&mtx->cs) ? 1 : 0;
}

void EXPORT freeimg_mutex_unlock(freeimg_mutex *mtx)
{
    if (mtx != NULL) {
        LeaveCriticalSection(&mtx->cs);
    }
}

freeimg_event EXPORT *freeimg_event_create(int manual_reset, int initial_state)
{
    freeimg_event *ev = (freeimg_event *)g_freeimg_alloc.malloc_fn(sizeof(freeimg_event));
    if (ev == NULL) {
        return NULL;
    }
    ev->handle = CreateEventA(NULL,
                              manual_reset ? TRUE : FALSE,
                              initial_state ? TRUE : FALSE,
                              NULL);
    if (ev->handle == NULL) {
        g_freeimg_alloc.free_fn(ev);
        return NULL;
    }
    return ev;
}

void EXPORT freeimg_event_destroy(freeimg_event *ev)
{
    if (ev == NULL) {
        return;
    }
    if (ev->handle != NULL) {
        CloseHandle(ev->handle);
    }
    g_freeimg_alloc.free_fn(ev);
}

int EXPORT freeimg_event_set(freeimg_event *ev)
{
    if (ev == NULL || ev->handle == NULL) {
        return -1;
    }
    return SetEvent(ev->handle) ? 0 : -1;
}

int EXPORT freeimg_event_reset(freeimg_event *ev)
{
    if (ev == NULL || ev->handle == NULL) {
        return -1;
    }
    return ResetEvent(ev->handle) ? 0 : -1;
}

int EXPORT freeimg_event_wait(freeimg_event *ev, unsigned long timeout_ms)
{
    DWORD ms;
    DWORD r;
    if (ev == NULL || ev->handle == NULL) {
        return FREEIMG_WAIT_ERR;
    }
    ms = (timeout_ms == FREEIMG_WAIT_INFINITE) ? INFINITE : (DWORD)timeout_ms;
    r = WaitForSingleObject(ev->handle, ms);
    if (r == WAIT_OBJECT_0) {
        return FREEIMG_WAIT_OK;
    }
    if (r == WAIT_TIMEOUT) {
        return FREEIMG_WAIT_TIMEOUT;
    }
    return FREEIMG_WAIT_ERR;
}

unsigned int EXPORT freeimg_cpu_count(void)
{
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return (si.dwNumberOfProcessors > 0) ? (unsigned int)si.dwNumberOfProcessors : 1U;
}

void EXPORT freeimg_sleep_ms(unsigned long ms)
{
    Sleep((DWORD)ms);
}

typedef HANDLE fi_os_thread;

#else /* POSIX */

struct freeimg_mutex {
    pthread_mutex_t mtx;
};

struct freeimg_event {
    pthread_mutex_t mtx;
    pthread_cond_t  cv;
    int             manual_reset;
    int             signaled;
};

freeimg_mutex EXPORT *freeimg_mutex_create(void)
{
    freeimg_mutex *m = (freeimg_mutex *)g_freeimg_alloc.malloc_fn(sizeof(freeimg_mutex));
    if (m == NULL) {
        return NULL;
    }
    if (pthread_mutex_init(&m->mtx, NULL) != 0) {
        g_freeimg_alloc.free_fn(m);
        return NULL;
    }
    return m;
}

void EXPORT freeimg_mutex_destroy(freeimg_mutex *mtx)
{
    if (mtx == NULL) {
        return;
    }
    pthread_mutex_destroy(&mtx->mtx);
    g_freeimg_alloc.free_fn(mtx);
}

void EXPORT freeimg_mutex_lock(freeimg_mutex *mtx)
{
    if (mtx != NULL) {
        pthread_mutex_lock(&mtx->mtx);
    }
}

int EXPORT freeimg_mutex_trylock(freeimg_mutex *mtx)
{
    if (mtx == NULL) {
        return 0;
    }
    return (pthread_mutex_trylock(&mtx->mtx) == 0) ? 1 : 0;
}

void EXPORT freeimg_mutex_unlock(freeimg_mutex *mtx)
{
    if (mtx != NULL) {
        pthread_mutex_unlock(&mtx->mtx);
    }
}

freeimg_event EXPORT *freeimg_event_create(int manual_reset, int initial_state)
{
    freeimg_event *ev = (freeimg_event *)g_freeimg_alloc.malloc_fn(sizeof(freeimg_event));
    if (ev == NULL) {
        return NULL;
    }
    if (pthread_mutex_init(&ev->mtx, NULL) != 0) {
        g_freeimg_alloc.free_fn(ev);
        return NULL;
    }
    if (pthread_cond_init(&ev->cv, NULL) != 0) {
        pthread_mutex_destroy(&ev->mtx);
        g_freeimg_alloc.free_fn(ev);
        return NULL;
    }
    ev->manual_reset = manual_reset ? 1 : 0;
    ev->signaled     = initial_state ? 1 : 0;
    return ev;
}

void EXPORT freeimg_event_destroy(freeimg_event *ev)
{
    if (ev == NULL) {
        return;
    }
    pthread_cond_destroy(&ev->cv);
    pthread_mutex_destroy(&ev->mtx);
    g_freeimg_alloc.free_fn(ev);
}

int EXPORT freeimg_event_set(freeimg_event *ev)
{
    if (ev == NULL) {
        return -1;
    }
    pthread_mutex_lock(&ev->mtx);
    ev->signaled = 1;
    if (ev->manual_reset) {
        pthread_cond_broadcast(&ev->cv);
    } else {
        pthread_cond_signal(&ev->cv);
    }
    pthread_mutex_unlock(&ev->mtx);
    return 0;
}

int EXPORT freeimg_event_reset(freeimg_event *ev)
{
    if (ev == NULL) {
        return -1;
    }
    pthread_mutex_lock(&ev->mtx);
    ev->signaled = 0;
    pthread_mutex_unlock(&ev->mtx);
    return 0;
}

int EXPORT freeimg_event_wait(freeimg_event *ev, unsigned long timeout_ms)
{
    int rc = FREEIMG_WAIT_OK;
    if (ev == NULL) {
        return FREEIMG_WAIT_ERR;
    }
    pthread_mutex_lock(&ev->mtx);
    if (timeout_ms == FREEIMG_WAIT_INFINITE) {
        while (!ev->signaled) {
            pthread_cond_wait(&ev->cv, &ev->mtx);
        }
    } else {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec  += (time_t)(timeout_ms / 1000UL);
        ts.tv_nsec += (long)((timeout_ms % 1000UL) * 1000000UL);
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec  += 1;
            ts.tv_nsec -= 1000000000L;
        }
        while (!ev->signaled) {
            int w = pthread_cond_timedwait(&ev->cv, &ev->mtx, &ts);
            if (w == ETIMEDOUT) {
                rc = FREEIMG_WAIT_TIMEOUT;
                break;
            }
            if (w != 0) {
                rc = FREEIMG_WAIT_ERR;
                break;
            }
        }
    }
    if (rc == FREEIMG_WAIT_OK && !ev->manual_reset) {
        ev->signaled = 0;
    }
    pthread_mutex_unlock(&ev->mtx);
    return rc;
}

unsigned int EXPORT freeimg_cpu_count(void)
{
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return (n > 0) ? (unsigned int)n : 1U;
}

void EXPORT freeimg_sleep_ms(unsigned long ms)
{
    struct timespec ts;
    ts.tv_sec  = (time_t)(ms / 1000UL);
    ts.tv_nsec = (long)((ms % 1000UL) * 1000000UL);
    nanosleep(&ts, NULL);
}

typedef pthread_t fi_os_thread;

#endif

/* =========================================================================
 * Persistent Worker Thread Pool (with Parallel-For Support)
 * ========================================================================= */
typedef struct fi_pool_job {
    struct fi_pool_job *next;
    freeimg_job_fn      fn;
    void               *arg;
} fi_pool_job;

struct freeimg_threadpool {
    freeimg_mutex *mtx;
    freeimg_event *work_ev;
    freeimg_event *idle_ev;
    fi_os_thread  *threads;
#if defined(_WIN32) || defined(_WIN64)
    DWORD         *thread_ids;
#endif
    unsigned int   num_threads;
    fi_pool_job   *head;
    fi_pool_job   *tail;
    fi_pool_job   *free_jobs;
    size_t         pending;
    size_t         active;
    int            stopping;
};

static int fi_is_pool_worker(const freeimg_threadpool *pool)
{
    unsigned int i;
#if defined(_WIN32) || defined(_WIN64)
    DWORD self;
    if (pool == NULL || pool->thread_ids == NULL) {
        return 0;
    }
    self = GetCurrentThreadId();
    for (i = 0; i < pool->num_threads; i++) {
        if (pool->thread_ids[i] == self) {
            return 1;
        }
    }
#else
    pthread_t self;
    if (pool == NULL || pool->threads == NULL) {
        return 0;
    }
    self = pthread_self();
    for (i = 0; i < pool->num_threads; i++) {
        if (pthread_equal(pool->threads[i], self)) {
            return 1;
        }
    }
#endif
    return 0;
}

static void fi_pool_worker_loop(freeimg_threadpool *pool)
{
    for (;;) {
        fi_pool_job *job = NULL;

        freeimg_mutex_lock(pool->mtx);
        while (pool->head == NULL && !pool->stopping) {
            freeimg_event_reset(pool->work_ev);
            freeimg_mutex_unlock(pool->mtx);
            freeimg_event_wait(pool->work_ev, FREEIMG_WAIT_INFINITE);
            freeimg_mutex_lock(pool->mtx);
        }

        if (pool->head == NULL && pool->stopping) {
            freeimg_mutex_unlock(pool->mtx);
            break;
        }

        job = pool->head;
        pool->head = job->next;
        if (pool->head == NULL) {
            pool->tail = NULL;
        }
        pool->pending--;
        pool->active++;
        freeimg_mutex_unlock(pool->mtx);

        if (job->fn != NULL) {
            job->fn(job->arg);
        }

        freeimg_mutex_lock(pool->mtx);
        job->next = pool->free_jobs;
        pool->free_jobs = job;
        pool->active--;
        if (pool->pending == 0 && pool->active == 0) {
            freeimg_event_set(pool->idle_ev);
        }
        freeimg_mutex_unlock(pool->mtx);
    }
}

#if defined(_WIN32) || defined(_WIN64)
static DWORD WINAPI fi_win_worker_entry(LPVOID param)
{
    fi_pool_worker_loop((freeimg_threadpool *)param);
    return 0;
}
#else
static void *fi_posix_worker_entry(void *param)
{
    fi_pool_worker_loop((freeimg_threadpool *)param);
    return NULL;
}
#endif

freeimg_threadpool EXPORT *freeimg_threadpool_create(unsigned int num_threads)
{
    freeimg_threadpool *pool;
    unsigned int n;
    unsigned int i;

    n = (num_threads == 0U) ? freeimg_cpu_count() : num_threads;
    if (n > 32U) {
        n = 32U;
    }
    if (n == 0U) {
        n = 1U;
    }

    pool = (freeimg_threadpool *)g_freeimg_alloc.calloc_fn(1, sizeof(freeimg_threadpool));
    if (pool == NULL) {
        return NULL;
    }

    pool->mtx     = freeimg_mutex_create();
    pool->work_ev = freeimg_event_create(1, 0);
    pool->idle_ev = freeimg_event_create(1, 1);
    pool->threads = (fi_os_thread *)g_freeimg_alloc.calloc_fn(n, sizeof(fi_os_thread));
#if defined(_WIN32) || defined(_WIN64)
    pool->thread_ids = (DWORD *)g_freeimg_alloc.calloc_fn(n, sizeof(DWORD));
    if (pool->mtx == NULL || pool->work_ev == NULL || pool->idle_ev == NULL ||
        pool->threads == NULL || pool->thread_ids == NULL) {
        freeimg_threadpool_destroy(pool);
        return NULL;
    }
#else
    if (pool->mtx == NULL || pool->work_ev == NULL || pool->idle_ev == NULL || pool->threads == NULL) {
        freeimg_threadpool_destroy(pool);
        return NULL;
    }
#endif

    /* Hold pool->mtx while spawning workers so num_threads and thread IDs are
     * fully published before any worker can run a job and call fi_is_pool_worker. */
    freeimg_mutex_lock(pool->mtx);
    pool->num_threads = 0;
    for (i = 0; i < n; i++) {
#if defined(_WIN32) || defined(_WIN64)
        DWORD tid = 0;
        HANDLE h = CreateThread(NULL, 0, fi_win_worker_entry, pool, 0, &tid);
        if (h == NULL) {
            break;
        }
        pool->threads[pool->num_threads]    = h;
        pool->thread_ids[pool->num_threads] = tid;
        pool->num_threads++;
#else
        if (pthread_create(&pool->threads[pool->num_threads], NULL, fi_posix_worker_entry, pool) != 0) {
            break;
        }
        pool->num_threads++;
#endif
    }
    freeimg_mutex_unlock(pool->mtx);

    if (pool->num_threads == 0) {
        freeimg_threadpool_destroy(pool);
        return NULL;
    }
    return pool;
}

void EXPORT freeimg_threadpool_destroy(freeimg_threadpool *pool)
{
    unsigned int i;
    fi_pool_job *j;
    fi_pool_job *next;

    if (pool == NULL) {
        return;
    }

    if (pool->mtx != NULL && pool->work_ev != NULL && pool->num_threads > 0) {
        freeimg_mutex_lock(pool->mtx);
        pool->stopping = 1;
        freeimg_event_set(pool->work_ev);
        freeimg_mutex_unlock(pool->mtx);

        for (i = 0; i < pool->num_threads; i++) {
#if defined(_WIN32) || defined(_WIN64)
            WaitForSingleObject(pool->threads[i], INFINITE);
            CloseHandle(pool->threads[i]);
#else
            pthread_join(pool->threads[i], NULL);
#endif
        }
    }

    j = pool->head;
    while (j != NULL) {
        next = j->next;
        g_freeimg_alloc.free_fn(j);
        j = next;
    }
    j = pool->free_jobs;
    while (j != NULL) {
        next = j->next;
        g_freeimg_alloc.free_fn(j);
        j = next;
    }

    if (pool->threads != NULL) {
        g_freeimg_alloc.free_fn(pool->threads);
    }
#if defined(_WIN32) || defined(_WIN64)
    if (pool->thread_ids != NULL) {
        g_freeimg_alloc.free_fn(pool->thread_ids);
    }
#endif
    if (pool->idle_ev != NULL) {
        freeimg_event_destroy(pool->idle_ev);
    }
    if (pool->work_ev != NULL) {
        freeimg_event_destroy(pool->work_ev);
    }
    if (pool->mtx != NULL) {
        freeimg_mutex_destroy(pool->mtx);
    }
    g_freeimg_alloc.free_fn(pool);
}

unsigned int EXPORT freeimg_threadpool_size(const freeimg_threadpool *pool)
{
    return (pool != NULL) ? pool->num_threads : 0U;
}

int EXPORT freeimg_threadpool_submit(freeimg_threadpool *pool, freeimg_job_fn fn, void *arg)
{
    fi_pool_job *job;

    if (pool == NULL || fn == NULL) {
        return -1;
    }

    freeimg_mutex_lock(pool->mtx);
    if (pool->stopping) {
        freeimg_mutex_unlock(pool->mtx);
        return -1;
    }

    if (pool->free_jobs != NULL) {
        job = pool->free_jobs;
        pool->free_jobs = job->next;
    } else {
        job = (fi_pool_job *)g_freeimg_alloc.malloc_fn(sizeof(fi_pool_job));
        if (job == NULL) {
            freeimg_mutex_unlock(pool->mtx);
            return -1;
        }
    }

    job->fn   = fn;
    job->arg  = arg;
    job->next = NULL;

    if (pool->tail != NULL) {
        pool->tail->next = job;
    } else {
        pool->head = job;
    }
    pool->tail = job;
    pool->pending++;
    freeimg_event_reset(pool->idle_ev);
    freeimg_event_set(pool->work_ev);
    freeimg_mutex_unlock(pool->mtx);
    return 0;
}

void EXPORT freeimg_threadpool_wait_idle(freeimg_threadpool *pool)
{
    if (pool == NULL || fi_is_pool_worker(pool)) {
        return;
    }
    freeimg_event_wait(pool->idle_ev, FREEIMG_WAIT_INFINITE);
}

/* Parallel-for batch state */
typedef struct fi_pfor_chunk {
    freeimg_range_fn fn;
    void            *user_ctx;
    size_t           start;
    size_t           end;
    freeimg_mutex   *done_mtx;
    freeimg_event   *done_ev;
    unsigned int    *remaining;
} fi_pfor_chunk;

static void fi_pfor_worker(void *arg)
{
    fi_pfor_chunk *c = (fi_pfor_chunk *)arg;
    unsigned int left;

    c->fn(c->start, c->end, c->user_ctx);

    freeimg_mutex_lock(c->done_mtx);
    (*c->remaining)--;
    left = *c->remaining;
    freeimg_mutex_unlock(c->done_mtx);
    if (left == 0U) {
        freeimg_event_set(c->done_ev);
    }
}

void EXPORT freeimg_threadpool_parallel_for(freeimg_threadpool *pool,
                                            size_t count,
                                            size_t min_grain,
                                            freeimg_range_fn fn,
                                            void *user_ctx)
{
    unsigned int nchunks;
    unsigned int i;
    size_t grain;
    fi_pfor_chunk chunks[32];
    freeimg_mutex *done_mtx;
    freeimg_event *done_ev;
    unsigned int remaining;
    size_t cur;

    if (fn == NULL || count == 0) {
        return;
    }
    grain = (min_grain == 0) ? 1 : min_grain;
    if (pool == NULL || pool->num_threads <= 1U || count <= grain || fi_is_pool_worker(pool)) {
        fn(0, count, user_ctx);
        return;
    }

    nchunks = pool->num_threads;
    if (nchunks > 32U) {
        nchunks = 32U;
    }
    if ((size_t)nchunks > (count + grain - 1) / grain) {
        nchunks = (unsigned int)((count + grain - 1) / grain);
    }
    if (nchunks <= 1U) {
        fn(0, count, user_ctx);
        return;
    }

    done_mtx = freeimg_mutex_create();
    done_ev  = freeimg_event_create(1, 0);
    if (done_mtx == NULL || done_ev == NULL) {
        freeimg_mutex_destroy(done_mtx);
        freeimg_event_destroy(done_ev);
        fn(0, count, user_ctx);
        return;
    }

    remaining = nchunks - 1U;
    cur = 0;
    for (i = 0; i < nchunks; i++) {
        size_t len = (count - cur) / (size_t)(nchunks - i);
        chunks[i].fn        = fn;
        chunks[i].user_ctx  = user_ctx;
        chunks[i].start     = cur;
        chunks[i].end       = cur + len;
        chunks[i].done_mtx  = done_mtx;
        chunks[i].done_ev   = done_ev;
        chunks[i].remaining = &remaining;
        cur += len;
    }

    /* Submit chunks 1..nchunks-1 to pool workers, execute chunk 0 on calling thread */
    for (i = 1; i < nchunks; i++) {
        if (freeimg_threadpool_submit(pool, fi_pfor_worker, &chunks[i]) != 0) {
            /* Fallback: run directly on caller if submission fails */
            fi_pfor_worker(&chunks[i]);
        }
    }

    fn(chunks[0].start, chunks[0].end, user_ctx);

    freeimg_event_wait(done_ev, FREEIMG_WAIT_INFINITE);
    freeimg_event_destroy(done_ev);
    freeimg_mutex_destroy(done_mtx);
}

/* =========================================================================
 * Global Library Thread Pool
 * ========================================================================= */
static freeimg_threadpool *g_fi_threadpool = NULL;
static unsigned int        g_fi_thread_req = 0U; /* 0 = auto */

void EXPORT freeimg_set_thread_count(unsigned int num_threads)
{
    if (g_fi_threadpool != NULL) {
        freeimg_threadpool_destroy(g_fi_threadpool);
        g_fi_threadpool = NULL;
    }
    g_fi_thread_req = num_threads;
}

unsigned int EXPORT freeimg_get_thread_count(void)
{
    if (g_fi_thread_req > 0U) {
        return g_fi_thread_req;
    }
    return freeimg_cpu_count();
}

freeimg_threadpool EXPORT *freeimg_get_threadpool(void)
{
    unsigned int n;
    if (g_fi_thread_req == 1U) {
        return NULL;
    }
    if (g_fi_threadpool == NULL) {
        n = (g_fi_thread_req == 0U) ? freeimg_cpu_count() : g_fi_thread_req;
        if (n > 8U && g_fi_thread_req == 0U) {
            n = 8U; /* Sensible default cap to avoid over-subscribing memory bandwidth */
        }
        if (n > 1U) {
            g_fi_threadpool = freeimg_threadpool_create(n);
        }
    }
    return g_fi_threadpool;
}

void freeimg_threadpool_global_shutdown(void)
{
    if (g_fi_threadpool != NULL) {
        freeimg_threadpool_destroy(g_fi_threadpool);
        g_fi_threadpool = NULL;
    }
}
