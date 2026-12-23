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
 * @file freeimg_filemap.c
 * @brief Cross-platform Win32 / POSIX memory-mapped file reader implementation.
 */

#if !defined(_WIN32) && !defined(_WIN64)
#  ifndef _POSIX_C_SOURCE
#    define _POSIX_C_SOURCE 200809L
#  endif
#  ifndef _FILE_OFFSET_BITS
#    define _FILE_OFFSET_BITS 64
#  endif
#  include <sys/types.h>
#  include <sys/stat.h>
#  include <sys/mman.h>
#  include <fcntl.h>
#  include <unistd.h>
#endif

#include "freeimg_filemap.h"
#include "freeimg_alloc.h"
#include "core/fi_sbuf.h"
#include <stdio.h>
#include <string.h>

#if defined(_WIN32) || defined(_WIN64)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

struct freeimg_filemap {
    const fi_u8 *data;
    size_t       size;
    size_t       pos;
    int          is_mapped;
    void        *raw_map;
    void        *os_handle1;
    void        *os_handle2;
};

#if defined(_WIN32) || defined(_WIN64)

static freeimg_filemap *fi_mopen_win32_handle(HANDLE h_file)
{
    LARGE_INTEGER li;
    size_t fsize;
    HANDLE h_map;
    void *view;
    freeimg_filemap *fm;

    if (h_file == INVALID_HANDLE_VALUE) {
        return NULL;
    }
    if (!GetFileSizeEx(h_file, &li) || li.QuadPart < 0) {
        CloseHandle(h_file);
        return NULL;
    }

    fm = (freeimg_filemap *)g_freeimg_alloc.calloc_fn(1, sizeof(freeimg_filemap));
    if (fm == NULL) {
        CloseHandle(h_file);
        return NULL;
    }
    fm->os_handle1 = (void *)INVALID_HANDLE_VALUE;

    if (li.HighPart == 0 && li.LowPart == 0) {
        CloseHandle(h_file);
        return fm;
    }

    if (sizeof(size_t) <= 4) {
        if (li.HighPart != 0) {
            g_freeimg_alloc.free_fn(fm);
            CloseHandle(h_file);
            return NULL;
        }
        fsize = (size_t)(unsigned long)li.LowPart;
    } else {
        fsize = ((((size_t)(unsigned long)li.HighPart) << 16) << 16) |
                (size_t)(unsigned long)li.LowPart;
    }

    h_map = CreateFileMappingA(h_file, NULL, PAGE_READONLY, 0, 0, NULL);
    if (h_map == NULL) {
        g_freeimg_alloc.free_fn(fm);
        CloseHandle(h_file);
        return NULL;
    }

    view = MapViewOfFile(h_map, FILE_MAP_READ, 0, 0, 0);
    if (view == NULL) {
        CloseHandle(h_map);
        CloseHandle(h_file);
        g_freeimg_alloc.free_fn(fm);
        return NULL;
    }

    fm->data       = (const fi_u8 *)view;
    fm->size       = fsize;
    fm->pos        = 0;
    fm->is_mapped  = 1;
    fm->raw_map    = view;
    fm->os_handle1 = (void *)h_file;
    fm->os_handle2 = (void *)h_map;
    return fm;
}

static wchar_t *fi_win_to_ext_path_w(const wchar_t *path)
{
    size_t len = fi_wcslen(path);
    size_t i;
    wchar_t *out;

    if (len >= 4 && path[0] == (wchar_t)'\\' && path[1] == (wchar_t)'\\' &&
        (path[2] == (wchar_t)'?' || path[2] == (wchar_t)'.') &&
        path[3] == (wchar_t)'\\') {
        return NULL;
    }
    if (len >= 3 && (path[0] == (wchar_t)'\\' || path[0] == (wchar_t)'/') &&
        (path[1] == (wchar_t)'\\' || path[1] == (wchar_t)'/') &&
        path[2] != (wchar_t)'\\' && path[2] != (wchar_t)'/') {
        out = (wchar_t *)g_freeimg_alloc.malloc_fn((len + 7) * sizeof(wchar_t));
        if (out == NULL) {
            return NULL;
        }
        out[0] = (wchar_t)'\\'; out[1] = (wchar_t)'\\';
        out[2] = (wchar_t)'?';  out[3] = (wchar_t)'\\';
        out[4] = (wchar_t)'U';  out[5] = (wchar_t)'N';
        out[6] = (wchar_t)'C';  out[7] = (wchar_t)'\\';
        for (i = 2; i < len; i++) {
            out[6 + i] = (path[i] == (wchar_t)'/') ? (wchar_t)'\\' : path[i];
        }
        out[6 + len] = (wchar_t)0;
        return out;
    }
    if (len >= 3 &&
        ((path[0] >= (wchar_t)'A' && path[0] <= (wchar_t)'Z') ||
         (path[0] >= (wchar_t)'a' && path[0] <= (wchar_t)'z')) &&
        path[1] == (wchar_t)':' &&
        (path[2] == (wchar_t)'\\' || path[2] == (wchar_t)'/')) {
        out = (wchar_t *)g_freeimg_alloc.malloc_fn((len + 5) * sizeof(wchar_t));
        if (out == NULL) {
            return NULL;
        }
        out[0] = (wchar_t)'\\'; out[1] = (wchar_t)'\\';
        out[2] = (wchar_t)'?';  out[3] = (wchar_t)'\\';
        for (i = 0; i < len; i++) {
            out[4 + i] = (path[i] == (wchar_t)'/') ? (wchar_t)'\\' : path[i];
        }
        out[4 + len] = (wchar_t)0;
        return out;
    }
    return NULL;
}

freeimg_filemap EXPORT *freeimg_mopen(const char *path)
{
    HANDLE h_file;

    if (path == NULL || path[0] == '\0') {
        return NULL;
    }
    h_file = CreateFileA(path,
                         GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         NULL,
                         OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
                         NULL);
    return fi_mopen_win32_handle(h_file);
}

freeimg_filemap EXPORT *freeimg_mopen_w(const wchar_t *path)
{
    HANDLE h_file;
    wchar_t *ext;

    if (path == NULL || path[0] == (wchar_t)0) {
        return NULL;
    }
    h_file = CreateFileW(path,
                         GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         NULL,
                         OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
                         NULL);
    if (h_file == INVALID_HANDLE_VALUE) {
        ext = fi_win_to_ext_path_w(path);
        if (ext != NULL) {
            h_file = CreateFileW(ext,
                                 GENERIC_READ,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 NULL,
                                 OPEN_EXISTING,
                                 FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
                                 NULL);
            g_freeimg_alloc.free_fn(ext);
        }
    }
    return fi_mopen_win32_handle(h_file);
}

void EXPORT freeimg_mclose(freeimg_filemap *fm)
{
    if (fm == NULL) {
        return;
    }
    if (fm->is_mapped) {
        if (fm->raw_map != NULL) {
            UnmapViewOfFile(fm->raw_map);
        }
        if (fm->os_handle2 != NULL) {
            CloseHandle((HANDLE)fm->os_handle2);
        }
        if (fm->os_handle1 != (void *)INVALID_HANDLE_VALUE && fm->os_handle1 != NULL) {
            CloseHandle((HANDLE)fm->os_handle1);
        }
    }
    g_freeimg_alloc.free_fn(fm);
}

#else /* POSIX */

freeimg_filemap EXPORT *freeimg_mopen(const char *path)
{
    int fd;
    struct stat st;
    void *view;
    freeimg_filemap *fm;

    if (path == NULL || path[0] == '\0') {
        return NULL;
    }
    fd = open(path, O_RDONLY);
    if (fd < 0) {
        return NULL;
    }
    if (fstat(fd, &st) != 0 || st.st_size < 0) {
        close(fd);
        return NULL;
    }

    fm = (freeimg_filemap *)g_freeimg_alloc.calloc_fn(1, sizeof(freeimg_filemap));
    if (fm == NULL) {
        close(fd);
        return NULL;
    }

    if (st.st_size == 0) {
        close(fd);
        return fm;
    }

    view = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (view == MAP_FAILED) {
        g_freeimg_alloc.free_fn(fm);
        return NULL;
    }
#ifdef POSIX_MADV_SEQUENTIAL
    (void)posix_madvise(view, (size_t)st.st_size, POSIX_MADV_SEQUENTIAL);
#endif
    fm->data      = (const fi_u8 *)view;
    fm->size      = (size_t)st.st_size;
    fm->pos       = 0;
    fm->is_mapped = 1;
    fm->raw_map   = view;
    return fm;
}

freeimg_filemap EXPORT *freeimg_mopen_w(const wchar_t *path)
{
    char *utf8;
    freeimg_filemap *fm;
    if (path == NULL || path[0] == (wchar_t)0) {
        return NULL;
    }
    utf8 = fi_wchar_to_utf8(path);
    if (utf8 == NULL) {
        return NULL;
    }
    fm = freeimg_mopen(utf8);
    g_freeimg_alloc.free_fn(utf8);
    return fm;
}

void EXPORT freeimg_mclose(freeimg_filemap *fm)
{
    if (fm == NULL) {
        return;
    }
    if (fm->is_mapped && fm->raw_map != NULL && fm->size > 0) {
        munmap(fm->raw_map, fm->size);
    }
    g_freeimg_alloc.free_fn(fm);
}

#endif

freeimg_filemap EXPORT *freeimg_mopen_mem(const void *data, size_t size)
{
    freeimg_filemap *fm;
    if (data == NULL && size > 0) {
        return NULL;
    }
    fm = (freeimg_filemap *)g_freeimg_alloc.calloc_fn(1, sizeof(freeimg_filemap));
    if (fm == NULL) {
        return NULL;
    }
    fm->data      = (const fi_u8 *)data;
    fm->size      = size;
    fm->pos       = 0;
    fm->is_mapped = 0;
    return fm;
}

const fi_u8 EXPORT *freeimg_mdata(const freeimg_filemap *fm)
{
    return (fm != NULL) ? fm->data : NULL;
}

size_t EXPORT freeimg_msize(const freeimg_filemap *fm)
{
    return (fm != NULL) ? fm->size : 0;
}

size_t EXPORT freeimg_mtell(const freeimg_filemap *fm)
{
    return (fm != NULL) ? fm->pos : 0;
}

int EXPORT freeimg_mseek(freeimg_filemap *fm, long offset, int origin)
{
    size_t base;
    size_t target;

    if (fm == NULL) {
        return -1;
    }
    if (origin == SEEK_SET) {
        base = 0;
    } else if (origin == SEEK_CUR) {
        base = fm->pos;
    } else if (origin == SEEK_END) {
        base = fm->size;
    } else {
        return -1;
    }

    if (offset < 0) {
        size_t back = (size_t)(-offset);
        if (back > base) {
            return -1;
        }
        target = base - back;
    } else {
        size_t fwd = (size_t)offset;
        if (fwd > fm->size - base) {
            target = fm->size;
        } else {
            target = base + fwd;
        }
    }

    fm->pos = target;
    return 0;
}

size_t EXPORT freeimg_mread(void *dst, size_t size, size_t count, freeimg_filemap *fm)
{
    size_t avail;
    size_t items;
    size_t bytes;

    if (fm == NULL || dst == NULL || size == 0 || count == 0) {
        return 0;
    }
    if (fm->pos >= fm->size) {
        return 0;
    }
    avail = fm->size - fm->pos;
    items = avail / size;
    if (items > count) {
        items = count;
    }
    if (items == 0) {
        return 0;
    }
    bytes = items * size;
    memcpy(dst, fm->data + fm->pos, bytes);
    fm->pos += bytes;
    return items;
}
