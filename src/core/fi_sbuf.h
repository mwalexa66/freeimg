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
 * @file fi_sbuf.h
 * @brief Dynamic string buffers, bounds-safe C89 string utilities, endian
 *        byte-swapping helpers, and zero-dependency UTF-8 <-> @c wchar_t
 *        conversion (Windows NT UTF-16 surrogate pairs & POSIX UTF-32).
 */

#ifndef FI_SBUF_H
#define FI_SBUF_H

#include "../freeimg_types.h"
#include "../freeimg_alloc.h"
#include <stddef.h>
#include <wchar.h>

typedef struct fi_sbuf {
    char  *data;
    size_t len;
    size_t cap;
} fi_sbuf;

#ifdef __cplusplus
extern "C" {
#endif

/* Dynamic byte/string buffer */
void  fi_sbuf_init(fi_sbuf *sb);
void  fi_sbuf_free(fi_sbuf *sb);
void  fi_sbuf_clear(fi_sbuf *sb);
int   fi_sbuf_reserve(fi_sbuf *sb, size_t extra);
int   fi_sbuf_append(fi_sbuf *sb, const char *s, size_t n);
int   fi_sbuf_append_str(fi_sbuf *sb, const char *s);
int   fi_sbuf_append_ch(fi_sbuf *sb, char ch);
int   fi_sbuf_append_fmt(fi_sbuf *sb, const char *fmt, ...);

/* Portable ANSI C89 string & Unicode helpers (allocated via g_freeimg_alloc) */
size_t   fi_strlcpy(char *dst, const char *src, size_t dst_size);
char    *fi_strdup(const char *s);
char    *fi_strndup(const char *s, size_t max_len);
wchar_t *fi_wcsdup(const wchar_t *ws);
size_t   fi_wcslen(const wchar_t *ws);
int      fi_stricmp(const char *a, const char *b);
int      fi_strnicmp(const char *a, const char *b, size_t n);

/* Zero-dependency UTF-8 <-> native wchar_t conversion */
char    *fi_wchar_to_utf8(const wchar_t *ws);
wchar_t *fi_utf8_to_wchar(const char *utf8);

/* Endian helpers */
fi_u16 fi_swap16(fi_u16 v);
fi_u32 fi_swap32(fi_u32 v);
fi_u64 fi_swap64(fi_u64 v);
fi_u16 fi_read_le16(const void *p);
fi_u32 fi_read_le32(const void *p);
fi_u16 fi_read_be16(const void *p);
fi_u32 fi_read_be32(const void *p);
void   fi_write_le16(void *p, fi_u16 v);
void   fi_write_le32(void *p, fi_u32 v);
void   fi_write_be16(void *p, fi_u16 v);
void   fi_write_be32(void *p, fi_u32 v);

#ifdef __cplusplus
}
#endif

#endif /* FI_SBUF_H */
