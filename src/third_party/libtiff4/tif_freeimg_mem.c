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
 * @file tif_freeimg_mem.c
 * @brief LibTIFF4 platform memory and diagnostic bridge routing all
 *        allocations through ::g_freeimg_alloc and all warnings/errors
 *        through @c freeimg_log (zero @c stderr output).
 */

#include "tiffiop.h"
#include "../../freeimg_alloc.h"
#include "../../freeimg_log.h"
#include <string.h>

void *_TIFFmalloc(tmsize_t s)
{
    if (s <= 0) {
        return NULL;
    }
    return g_freeimg_alloc.malloc_fn((size_t)s);
}

void *_TIFFcalloc(tmsize_t nmemb, tmsize_t siz)
{
    if (nmemb <= 0 || siz <= 0) {
        return NULL;
    }
    return g_freeimg_alloc.calloc_fn((size_t)nmemb, (size_t)siz);
}

void _TIFFfree(void *p)
{
    g_freeimg_alloc.free_fn(p);
}

void *_TIFFrealloc(void *p, tmsize_t s)
{
    if (s <= 0) {
        g_freeimg_alloc.free_fn(p);
        return NULL;
    }
    return g_freeimg_alloc.realloc_fn(p, (size_t)s);
}

void _TIFFmemset(void *p, int v, tmsize_t c)
{
    if (p != NULL && c > 0) {
        memset(p, v, (size_t)c);
    }
}

void _TIFFmemcpy(void *d, const void *s, tmsize_t c)
{
    if (d != NULL && s != NULL && c > 0) {
        memcpy(d, s, (size_t)c);
    }
}

int _TIFFmemcmp(const void *p1, const void *p2, tmsize_t c)
{
    if (c <= 0) {
        return 0;
    }
    return memcmp(p1, p2, (size_t)c);
}

static void fi_tiff_warning_handler(const char *module, const char *fmt, va_list ap)
{
    char msg[1024];
    char full[1100];
    if (fmt == NULL) {
        return;
    }
    freeimg_vsnprintf(msg, sizeof(msg), fmt, ap);
    if (module != NULL && module[0] != '\0') {
        freeimg_snprintf(full, sizeof(full), "%s: %s", module, msg);
        freeimg_log_puts(FREEIMG_FIF_TIFF, FREEIMG_LOG_WARNING, full);
    } else {
        freeimg_log_puts(FREEIMG_FIF_TIFF, FREEIMG_LOG_WARNING, msg);
    }
}

static void fi_tiff_error_handler(const char *module, const char *fmt, va_list ap)
{
    char msg[1024];
    char full[1100];
    if (fmt == NULL) {
        return;
    }
    freeimg_vsnprintf(msg, sizeof(msg), fmt, ap);
    if (module != NULL && module[0] != '\0') {
        freeimg_snprintf(full, sizeof(full), "%s: %s", module, msg);
        freeimg_log_puts(FREEIMG_FIF_TIFF, FREEIMG_LOG_ERROR, full);
    } else {
        freeimg_log_puts(FREEIMG_FIF_TIFF, FREEIMG_LOG_ERROR, msg);
    }
}

TIFFErrorHandler _TIFFwarningHandler = fi_tiff_warning_handler;
TIFFErrorHandler _TIFFerrorHandler   = fi_tiff_error_handler;
