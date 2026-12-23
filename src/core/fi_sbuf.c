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
 * @file fi_sbuf.c
 * @brief Dynamic string buffers, bounds-safe C89 string utilities, endian
 *        helpers, and UTF-8 <-> @c wchar_t conversion implementation.
 */

#include "fi_sbuf.h"
#include "../freeimg_log.h"
#include <stdarg.h>
#include <string.h>

void fi_sbuf_init(fi_sbuf *sb)
{
    if (sb == NULL) {
        return;
    }
    sb->data = NULL;
    sb->len  = 0;
    sb->cap  = 0;
}

void fi_sbuf_free(fi_sbuf *sb)
{
    if (sb == NULL) {
        return;
    }
    if (sb->data != NULL) {
        g_freeimg_alloc.free_fn(sb->data);
    }
    sb->data = NULL;
    sb->len  = 0;
    sb->cap  = 0;
}

void fi_sbuf_clear(fi_sbuf *sb)
{
    if (sb == NULL) {
        return;
    }
    sb->len = 0;
    if (sb->data != NULL) {
        sb->data[0] = '\0';
    }
}

int fi_sbuf_reserve(fi_sbuf *sb, size_t extra)
{
    size_t needed;
    size_t new_cap;
    char *nb;

    if (sb == NULL) {
        return -1;
    }
    if (extra > ((size_t)-1) - sb->len - 1) {
        return -1;
    }
    needed = sb->len + extra + 1;
    if (needed <= sb->cap) {
        return 0;
    }
    new_cap = (sb->cap == 0) ? 64 : sb->cap;
    while (new_cap < needed) {
        if (new_cap > ((size_t)-1) / 2) {
            new_cap = needed;
            break;
        }
        new_cap *= 2;
    }
    nb = (char *)g_freeimg_alloc.realloc_fn(sb->data, new_cap);
    if (nb == NULL) {
        return -1;
    }
    sb->data = nb;
    sb->cap  = new_cap;
    return 0;
}

int fi_sbuf_append(fi_sbuf *sb, const char *s, size_t n)
{
    if (sb == NULL || (s == NULL && n > 0)) {
        return -1;
    }
    if (fi_sbuf_reserve(sb, n) != 0) {
        return -1;
    }
    if (n > 0) {
        memcpy(sb->data + sb->len, s, n);
        sb->len += n;
    }
    sb->data[sb->len] = '\0';
    return 0;
}

int fi_sbuf_append_str(fi_sbuf *sb, const char *s)
{
    if (s == NULL) {
        return 0;
    }
    return fi_sbuf_append(sb, s, strlen(s));
}

int fi_sbuf_append_ch(fi_sbuf *sb, char ch)
{
    return fi_sbuf_append(sb, &ch, 1);
}

int fi_sbuf_append_fmt(fi_sbuf *sb, const char *fmt, ...)
{
    char tmp[512];
    va_list ap;
    size_t n;

    if (sb == NULL || fmt == NULL) {
        return -1;
    }
    va_start(ap, fmt);
    n = freeimg_vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    return fi_sbuf_append(sb, tmp, n);
}

size_t fi_strlcpy(char *dst, const char *src, size_t dst_size)
{
    size_t src_len = (src != NULL) ? strlen(src) : 0;
    if (dst != NULL && dst_size > 0) {
        size_t copy = (src_len >= dst_size) ? (dst_size - 1) : src_len;
        if (copy > 0 && src != NULL) {
            memcpy(dst, src, copy);
        }
        dst[copy] = '\0';
    }
    return src_len;
}

char *fi_strdup(const char *s)
{
    size_t n;
    char *out;
    if (s == NULL) {
        return NULL;
    }
    n = strlen(s) + 1;
    out = (char *)g_freeimg_alloc.malloc_fn(n);
    if (out != NULL) {
        memcpy(out, s, n);
    }
    return out;
}

char *fi_strndup(const char *s, size_t max_len)
{
    size_t n = 0;
    char *out;
    if (s == NULL) {
        return NULL;
    }
    while (n < max_len && s[n] != '\0') {
        n++;
    }
    out = (char *)g_freeimg_alloc.malloc_fn(n + 1);
    if (out != NULL) {
        if (n > 0) {
            memcpy(out, s, n);
        }
        out[n] = '\0';
    }
    return out;
}

size_t fi_wcslen(const wchar_t *ws)
{
    const wchar_t *p = ws;
    if (ws == NULL) {
        return 0;
    }
    while (*p != (wchar_t)0) {
        p++;
    }
    return (size_t)(p - ws);
}

wchar_t *fi_wcsdup(const wchar_t *ws)
{
    size_t n;
    wchar_t *out;
    if (ws == NULL) {
        return NULL;
    }
    n = fi_wcslen(ws) + 1;
    out = (wchar_t *)g_freeimg_alloc.malloc_fn(n * sizeof(wchar_t));
    if (out != NULL) {
        memcpy(out, ws, n * sizeof(wchar_t));
    }
    return out;
}

static unsigned char fi_lower_ch(unsigned char c)
{
    return (c >= (unsigned char)'A' && c <= (unsigned char)'Z')
           ? (unsigned char)(c + ('a' - 'A')) : c;
}

int fi_stricmp(const char *a, const char *b)
{
    const unsigned char *pa = (const unsigned char *)a;
    const unsigned char *pb = (const unsigned char *)b;
    if (pa == pb) {
        return 0;
    }
    if (pa == NULL) {
        return -1;
    }
    if (pb == NULL) {
        return 1;
    }
    while (*pa != 0 && *pb != 0) {
        unsigned char ca = fi_lower_ch(*pa);
        unsigned char cb = fi_lower_ch(*pb);
        if (ca != cb) {
            return (ca < cb) ? -1 : 1;
        }
        pa++;
        pb++;
    }
    if (*pa == *pb) {
        return 0;
    }
    return (*pa < *pb) ? -1 : 1;
}

int fi_strnicmp(const char *a, const char *b, size_t n)
{
    const unsigned char *pa = (const unsigned char *)a;
    const unsigned char *pb = (const unsigned char *)b;
    size_t i;
    if (n == 0 || pa == pb) {
        return 0;
    }
    if (pa == NULL) {
        return -1;
    }
    if (pb == NULL) {
        return 1;
    }
    for (i = 0; i < n; i++) {
        unsigned char ca = fi_lower_ch(pa[i]);
        unsigned char cb = fi_lower_ch(pb[i]);
        if (ca != cb || ca == 0) {
            return (ca < cb) ? -1 : ((ca > cb) ? 1 : 0);
        }
    }
    return 0;
}

/* =========================================================================
 * UTF-8 <-> Native wchar_t Conversion (NT UTF-16 & POSIX UTF-32)
 * ========================================================================= */
char *fi_wchar_to_utf8(const wchar_t *ws)
{
    fi_sbuf sb;
    size_t i;
    size_t len;

    if (ws == NULL) {
        return NULL;
    }
    fi_sbuf_init(&sb);
    len = fi_wcslen(ws);
    if (fi_sbuf_reserve(&sb, len + 16) != 0) {
        return NULL;
    }

    for (i = 0; i < len; i++) {
        unsigned long cp = (unsigned long)(unsigned int)ws[i];
        char enc[4];
        size_t n = 0;

        if (sizeof(wchar_t) == 2 && cp >= 0xD800UL && cp <= 0xDBFFUL && (i + 1) < len) {
            unsigned long lo = (unsigned long)(unsigned int)ws[i + 1];
            if (lo >= 0xDC00UL && lo <= 0xDFFFUL) {
                cp = 0x10000UL + (((cp - 0xD800UL) << 10) | (lo - 0xDC00UL));
                i++;
            }
        }

        if (cp <= 0x7FUL) {
            enc[0] = (char)cp;
            n = 1;
        } else if (cp <= 0x7FFUL) {
            enc[0] = (char)(0xC0UL | (cp >> 6));
            enc[1] = (char)(0x80UL | (cp & 0x3FUL));
            n = 2;
        } else if (cp <= 0xFFFFUL) {
            enc[0] = (char)(0xE0UL | (cp >> 12));
            enc[1] = (char)(0x80UL | ((cp >> 6) & 0x3FUL));
            enc[2] = (char)(0x80UL | (cp & 0x3FUL));
            n = 3;
        } else if (cp <= 0x10FFFFUL) {
            enc[0] = (char)(0xF0UL | (cp >> 18));
            enc[1] = (char)(0x80UL | ((cp >> 12) & 0x3FUL));
            enc[2] = (char)(0x80UL | ((cp >> 6) & 0x3FUL));
            enc[3] = (char)(0x80UL | (cp & 0x3FUL));
            n = 4;
        } else {
            enc[0] = '?';
            n = 1;
        }
        if (fi_sbuf_append(&sb, enc, n) != 0) {
            fi_sbuf_free(&sb);
            return NULL;
        }
    }

    if (sb.data == NULL) {
        return fi_strdup("");
    }
    return sb.data;
}

wchar_t *fi_utf8_to_wchar(const char *utf8)
{
    const unsigned char *p;
    size_t cap;
    size_t len = 0;
    wchar_t *out;

    if (utf8 == NULL) {
        return NULL;
    }
    cap = strlen(utf8) + 2;
    out = (wchar_t *)g_freeimg_alloc.malloc_fn(cap * sizeof(wchar_t));
    if (out == NULL) {
        return NULL;
    }

    p = (const unsigned char *)utf8;
    while (*p != 0) {
        unsigned long cp;
        if (*p < 0x80U) {
            cp = *p++;
        } else if ((*p & 0xE0U) == 0xC0U && (p[1] & 0xC0U) == 0x80U) {
            cp = ((unsigned long)(*p & 0x1FU) << 6) | (unsigned long)(p[1] & 0x3FU);
            p += 2;
        } else if ((*p & 0xF0U) == 0xE0U && (p[1] & 0xC0U) == 0x80U && (p[2] & 0xC0U) == 0x80U) {
            cp = ((unsigned long)(*p & 0x0FU) << 12) |
                 ((unsigned long)(p[1] & 0x3FU) << 6) |
                 (unsigned long)(p[2] & 0x3FU);
            p += 3;
        } else if ((*p & 0xF8U) == 0xF0U && (p[1] & 0xC0U) == 0x80U &&
                   (p[2] & 0xC0U) == 0x80U && (p[3] & 0xC0U) == 0x80U) {
            cp = ((unsigned long)(*p & 0x07U) << 18) |
                 ((unsigned long)(p[1] & 0x3FU) << 12) |
                 ((unsigned long)(p[2] & 0x3FU) << 6) |
                 (unsigned long)(p[3] & 0x3FU);
            p += 4;
        } else {
            cp = (unsigned long)'?';
            p++;
        }

        if (len + 3 >= cap) {
            wchar_t *nb;
            cap *= 2;
            nb = (wchar_t *)g_freeimg_alloc.realloc_fn(out, cap * sizeof(wchar_t));
            if (nb == NULL) {
                g_freeimg_alloc.free_fn(out);
                return NULL;
            }
            out = nb;
        }

        if (sizeof(wchar_t) == 2 && cp > 0xFFFFUL) {
            unsigned long v = cp - 0x10000UL;
            out[len++] = (wchar_t)(0xD800UL + (v >> 10));
            out[len++] = (wchar_t)(0xDC00UL + (v & 0x3FFUL));
        } else {
            out[len++] = (wchar_t)cp;
        }
    }

    out[len] = (wchar_t)0;
    return out;
}

/* =========================================================================
 * Endian Byte-Swap & Unaligned Read/Write Helpers
 * ========================================================================= */
fi_u16 fi_swap16(fi_u16 v)
{
    return (fi_u16)(((v & 0x00FFU) << 8) | ((v & 0xFF00U) >> 8));
}

fi_u32 fi_swap32(fi_u32 v)
{
    return ((v & 0x000000FFUL) << 24) |
           ((v & 0x0000FF00UL) << 8)  |
           ((v & 0x00FF0000UL) >> 8)  |
           ((v & 0xFF000000UL) >> 24);
}

fi_u64 fi_swap64(fi_u64 v)
{
    fi_u32 lo = (fi_u32)(v & 0xFFFFFFFFUL);
    fi_u32 hi = (fi_u32)((v >> 16) >> 16);
    fi_u64 slo = (fi_u64)fi_swap32(lo);
    fi_u64 shi = (fi_u64)fi_swap32(hi);
    return ((slo << 16) << 16) | shi;
}

fi_u16 fi_read_le16(const void *p)
{
    const fi_u8 *b = (const fi_u8 *)p;
    return (fi_u16)((fi_u16)b[0] | ((fi_u16)b[1] << 8));
}

fi_u32 fi_read_le32(const void *p)
{
    const fi_u8 *b = (const fi_u8 *)p;
    return ((fi_u32)b[0]) |
           ((fi_u32)b[1] << 8) |
           ((fi_u32)b[2] << 16) |
           ((fi_u32)b[3] << 24);
}

fi_u16 fi_read_be16(const void *p)
{
    const fi_u8 *b = (const fi_u8 *)p;
    return (fi_u16)(((fi_u16)b[0] << 8) | (fi_u16)b[1]);
}

fi_u32 fi_read_be32(const void *p)
{
    const fi_u8 *b = (const fi_u8 *)p;
    return ((fi_u32)b[0] << 24) |
           ((fi_u32)b[1] << 16) |
           ((fi_u32)b[2] << 8)  |
           ((fi_u32)b[3]);
}

void fi_write_le16(void *p, fi_u16 v)
{
    fi_u8 *b = (fi_u8 *)p;
    b[0] = (fi_u8)(v & 0xFFU);
    b[1] = (fi_u8)((v >> 8) & 0xFFU);
}

void fi_write_le32(void *p, fi_u32 v)
{
    fi_u8 *b = (fi_u8 *)p;
    b[0] = (fi_u8)(v & 0xFFUL);
    b[1] = (fi_u8)((v >> 8) & 0xFFUL);
    b[2] = (fi_u8)((v >> 16) & 0xFFUL);
    b[3] = (fi_u8)((v >> 24) & 0xFFUL);
}

void fi_write_be16(void *p, fi_u16 v)
{
    fi_u8 *b = (fi_u8 *)p;
    b[0] = (fi_u8)((v >> 8) & 0xFFU);
    b[1] = (fi_u8)(v & 0xFFU);
}

void fi_write_be32(void *p, fi_u32 v)
{
    fi_u8 *b = (fi_u8 *)p;
    b[0] = (fi_u8)((v >> 24) & 0xFFUL);
    b[1] = (fi_u8)((v >> 16) & 0xFFUL);
    b[2] = (fi_u8)((v >> 8) & 0xFFUL);
    b[3] = (fi_u8)(v & 0xFFUL);
}
