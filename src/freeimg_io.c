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
 * @file freeimg_io.c
 * @brief Pluggable FILE*, opaque void*, memory-stream, and memory-mapped I/O
 *        implementation with Unicode wide-path support.
 */

#include "freeimg_io.h"
#include "freeimg_alloc.h"
#include "freeimg_thread.h"
#include "core/fi_mpool.h"
#include "core/fi_sbuf.h"
#include <string.h>

struct freeimg_memory {
    int    delete_me;
    long   file_length;
    long   data_length;
    fi_u8 *data;
    long   current_position;
};

static fi_mpool      *g_mem_pool = NULL;
static freeimg_mutex *g_mem_mtx  = NULL;

static void fi_io_ensure_pool(void)
{
    if (g_mem_pool == NULL) {
        g_mem_pool = fi_mpool_init(sizeof(freeimg_memory), 64);
    }
    if (g_mem_mtx == NULL) {
        g_mem_mtx = freeimg_mutex_create();
    }
}

void freeimg_io_pool_shutdown(void)
{
    if (g_mem_pool != NULL) {
        fi_mpool_kill(g_mem_pool);
        g_mem_pool = NULL;
    }
    if (g_mem_mtx != NULL) {
        freeimg_mutex_destroy(g_mem_mtx);
        g_mem_mtx = NULL;
    }
}

/* =========================================================================
 * Standard FILE* I/O Callbacks
 * ========================================================================= */
static unsigned int fi_std_read(void *buffer, unsigned int size,
                                unsigned int count, freeimg_handle handle)
{
    if (handle == NULL || buffer == NULL || size == 0U || count == 0U) {
        return 0U;
    }
    return (unsigned int)fread(buffer, (size_t)size, (size_t)count, (FILE *)handle);
}

static unsigned int fi_std_write(const void *buffer, unsigned int size,
                                 unsigned int count, freeimg_handle handle)
{
    if (handle == NULL || buffer == NULL || size == 0U || count == 0U) {
        return 0U;
    }
    return (unsigned int)fwrite(buffer, (size_t)size, (size_t)count, (FILE *)handle);
}

static int fi_std_seek(freeimg_handle handle, long offset, int origin)
{
    if (handle == NULL) {
        return -1;
    }
    return fseek((FILE *)handle, offset, origin);
}

static long fi_std_tell(freeimg_handle handle)
{
    if (handle == NULL) {
        return -1L;
    }
    return ftell((FILE *)handle);
}

void EXPORT freeimg_set_default_io(freeimg_io *io)
{
    if (io == NULL) {
        return;
    }
    io->read_proc  = fi_std_read;
    io->write_proc = fi_std_write;
    io->seek_proc  = fi_std_seek;
    io->tell_proc  = fi_std_tell;
}

/* =========================================================================
 * Memory-Mapped Read-Only I/O Callbacks (Zero-Copy)
 * ========================================================================= */
static unsigned int fi_mmap_read(void *buffer, unsigned int size,
                                 unsigned int count, freeimg_handle handle)
{
    return (unsigned int)freeimg_mread(buffer, (size_t)size, (size_t)count,
                                       (freeimg_filemap *)handle);
}

static unsigned int fi_mmap_write(const void *buffer, unsigned int size,
                                  unsigned int count, freeimg_handle handle)
{
    (void)buffer;
    (void)size;
    (void)count;
    (void)handle;
    return 0U;
}

static int fi_mmap_seek(freeimg_handle handle, long offset, int origin)
{
    return freeimg_mseek((freeimg_filemap *)handle, offset, origin);
}

static long fi_mmap_tell(freeimg_handle handle)
{
    return (long)freeimg_mtell((const freeimg_filemap *)handle);
}

void EXPORT freeimg_set_mmap_io(freeimg_io *io)
{
    if (io == NULL) {
        return;
    }
    io->read_proc  = fi_mmap_read;
    io->write_proc = fi_mmap_write;
    io->seek_proc  = fi_mmap_seek;
    io->tell_proc  = fi_mmap_tell;
}

/* =========================================================================
 * Dynamic Memory Stream I/O Callbacks
 * ========================================================================= */
static unsigned int fi_mem_read(void *buffer, unsigned int size,
                                unsigned int count, freeimg_handle handle)
{
    freeimg_memory *mh = (freeimg_memory *)handle;
    long rem;
    unsigned int items;
    size_t bytes;

    if (mh == NULL || buffer == NULL || size == 0U || count == 0U || mh->data == NULL) {
        return 0U;
    }
    if (mh->current_position >= mh->file_length) {
        return 0U;
    }
    rem = mh->file_length - mh->current_position;
    items = (unsigned int)((unsigned long)rem / (unsigned long)size);
    if (items > count) {
        items = count;
    }
    if (items == 0U) {
        if (rem > 0L) {
            memcpy(buffer, mh->data + mh->current_position, (size_t)rem);
            mh->current_position = mh->file_length;
        }
        return 0U;
    }
    bytes = (size_t)items * (size_t)size;
    memcpy(buffer, mh->data + mh->current_position, bytes);
    mh->current_position += (long)bytes;
    return items;
}

static unsigned int fi_mem_write(const void *buffer, unsigned int size,
                                 unsigned int count, freeimg_handle handle)
{
    freeimg_memory *mh = (freeimg_memory *)handle;
    size_t total;
    long needed;

    if (mh == NULL || buffer == NULL || size == 0U || count == 0U) {
        return 0U;
    }
    if (!mh->delete_me) {
        /* Read-only wrapped memory buffer */
        return 0U;
    }
    if ((size_t)count > ((size_t)0x7FFFFFFFUL) / (size_t)size) {
        return 0U;
    }
    total = (size_t)size * (size_t)count;
    if ((size_t)mh->current_position > (size_t)0x7FFFFFFFUL - total) {
        return 0U;
    }
    needed = mh->current_position + (long)total;

    while (needed > mh->data_length) {
        long new_len;
        fi_u8 *nb;
        if (mh->data_length == 0L) {
            new_len = 4096L;
        } else if (mh->data_length >= 0x40000000L) {
            if (mh->data_length == 0x7FFFFFFFL) {
                return 0U;
            }
            new_len = 0x7FFFFFFFL;
        } else {
            new_len = mh->data_length * 2L;
        }
        if (new_len < needed) {
            new_len = needed;
        }
        nb = (fi_u8 *)g_freeimg_alloc.realloc_fn(mh->data, (size_t)new_len);
        if (nb == NULL) {
            return 0U;
        }
        mh->data        = nb;
        mh->data_length = new_len;
    }

    memcpy(mh->data + mh->current_position, buffer, total);
    mh->current_position += (long)total;
    if (mh->current_position > mh->file_length) {
        mh->file_length = mh->current_position;
    }
    return count;
}

static int fi_mem_seek(freeimg_handle handle, long offset, int origin)
{
    freeimg_memory *mh = (freeimg_memory *)handle;
    if (mh == NULL) {
        return -1;
    }
    switch (origin) {
        case SEEK_SET:
            if (offset >= 0L) {
                mh->current_position = offset;
                return 0;
            }
            break;
        case SEEK_CUR:
            if (mh->current_position + offset >= 0L) {
                mh->current_position += offset;
                return 0;
            }
            break;
        case SEEK_END:
            if (mh->file_length + offset >= 0L) {
                mh->current_position = mh->file_length + offset;
                return 0;
            }
            break;
        default:
            break;
    }
    return -1;
}

static long fi_mem_tell(freeimg_handle handle)
{
    freeimg_memory *mh = (freeimg_memory *)handle;
    return (mh != NULL) ? mh->current_position : -1L;
}

void EXPORT freeimg_set_memory_io(freeimg_io *io)
{
    if (io == NULL) {
        return;
    }
    io->read_proc  = fi_mem_read;
    io->write_proc = fi_mem_write;
    io->seek_proc  = fi_mem_seek;
    io->tell_proc  = fi_mem_tell;
}

void EXPORT freeimg_set_custom_io(freeimg_io *io,
                                  freeimg_read_proc read_proc,
                                  freeimg_write_proc write_proc,
                                  freeimg_seek_proc seek_proc,
                                  freeimg_tell_proc tell_proc)
{
    if (io == NULL) {
        return;
    }
    io->read_proc  = read_proc;
    io->write_proc = write_proc;
    io->seek_proc  = seek_proc;
    io->tell_proc  = tell_proc;
}

/* =========================================================================
 * File Open / Create (FILE* & Opaque void*)
 * ========================================================================= */
FILE EXPORT *freeimg_open_file(const char *filename, const char *mode)
{
    if (filename == NULL || mode == NULL || filename[0] == '\0') {
        return NULL;
    }
    return fopen(filename, mode);
}

FILE EXPORT *freeimg_open_file_w(const wchar_t *filename, const wchar_t *mode)
{
    if (filename == NULL || mode == NULL || filename[0] == (wchar_t)0) {
        return NULL;
    }
#if defined(_WIN32) || defined(_WIN64)
    return _wfopen(filename, mode);
#else
    {
        char *u_path = fi_wchar_to_utf8(filename);
        char *u_mode = fi_wchar_to_utf8(mode);
        FILE *fp = NULL;
        if (u_path != NULL && u_mode != NULL) {
            fp = fopen(u_path, u_mode);
        }
        g_freeimg_alloc.free_fn(u_path);
        g_freeimg_alloc.free_fn(u_mode);
        return fp;
    }
#endif
}

FILE EXPORT *freeimg_create_file(const char *filename)
{
    return freeimg_open_file(filename, "wb");
}

FILE EXPORT *freeimg_create_file_w(const wchar_t *filename)
{
    static const wchar_t wmode[3] = { (wchar_t)'w', (wchar_t)'b', (wchar_t)0 };
    return freeimg_open_file_w(filename, wmode);
}

int EXPORT freeimg_close_file(FILE *fp)
{
    if (fp == NULL) {
        return 0;
    }
    return fclose(fp);
}

void EXPORT *freeimg_open_handle(const char *filename, const char *mode)
{
    return (void *)freeimg_open_file(filename, mode);
}

void EXPORT *freeimg_open_handle_w(const wchar_t *filename, const wchar_t *mode)
{
    return (void *)freeimg_open_file_w(filename, mode);
}

void EXPORT *freeimg_create_handle(const char *filename)
{
    return (void *)freeimg_create_file(filename);
}

void EXPORT *freeimg_create_handle_w(const wchar_t *filename)
{
    return (void *)freeimg_create_file_w(filename);
}

int EXPORT freeimg_close_handle(void *handle)
{
    return freeimg_close_file((FILE *)handle);
}

/* =========================================================================
 * Memory Stream API
 * ========================================================================= */
freeimg_memory EXPORT *freeimg_open_memory(fi_u8 *data, fi_u32 size_in_bytes)
{
    freeimg_memory *mh;

    if (g_freeimg_alloc.malloc_fn == NULL) {
        freeimg_alloc_init();
    }
    fi_io_ensure_pool();

    if (g_mem_mtx != NULL && g_mem_pool != NULL) {
        freeimg_mutex_lock(g_mem_mtx);
        mh = (freeimg_memory *)fi_mpool_calloc(g_mem_pool, 1, sizeof(freeimg_memory));
        freeimg_mutex_unlock(g_mem_mtx);
    } else {
        mh = (freeimg_memory *)g_freeimg_alloc.calloc_fn(1, sizeof(freeimg_memory));
    }

    if (mh == NULL) {
        return NULL;
    }

    if (data != NULL && size_in_bytes > 0U) {
        mh->delete_me   = 0;
        mh->data        = data;
        mh->data_length = (long)size_in_bytes;
        mh->file_length = (long)size_in_bytes;
    } else {
        mh->delete_me   = 1;
        mh->data        = NULL;
        mh->data_length = 0L;
        mh->file_length = 0L;
    }
    mh->current_position = 0L;
    return mh;
}

void EXPORT freeimg_close_memory(freeimg_memory *stream)
{
    if (stream == NULL) {
        return;
    }
    if (stream->delete_me && stream->data != NULL) {
        g_freeimg_alloc.free_fn(stream->data);
    }
    stream->data = NULL;

    if (g_mem_mtx != NULL && g_mem_pool != NULL) {
        int owned;
        freeimg_mutex_lock(g_mem_mtx);
        owned = fi_mpool_owns(g_mem_pool, stream);
        if (owned) {
            fi_mpool_free(g_mem_pool, stream);
        }
        freeimg_mutex_unlock(g_mem_mtx);
        if (!owned) {
            g_freeimg_alloc.free_fn(stream);
        }
    } else {
        g_freeimg_alloc.free_fn(stream);
    }
}

long EXPORT freeimg_tell_memory(freeimg_memory *stream)
{
    return fi_mem_tell((freeimg_handle)stream);
}

int EXPORT freeimg_seek_memory(freeimg_memory *stream, long offset, int origin)
{
    return (fi_mem_seek((freeimg_handle)stream, offset, origin) == 0) ? 1 : 0;
}

int EXPORT freeimg_acquire_memory(freeimg_memory *stream,
                                  fi_u8 **data,
                                  fi_u32 *size_in_bytes)
{
    if (stream == NULL || data == NULL || size_in_bytes == NULL) {
        return 0;
    }
    *data          = stream->data;
    *size_in_bytes = (fi_u32)stream->file_length;
    return 1;
}

unsigned int EXPORT freeimg_read_memory(void *buffer,
                                        unsigned int size,
                                        unsigned int count,
                                        freeimg_memory *stream)
{
    return fi_mem_read(buffer, size, count, (freeimg_handle)stream);
}

unsigned int EXPORT freeimg_write_memory(const void *buffer,
                                         unsigned int size,
                                         unsigned int count,
                                         freeimg_memory *stream)
{
    return fi_mem_write(buffer, size, count, (freeimg_handle)stream);
}
