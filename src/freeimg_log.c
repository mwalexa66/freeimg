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
 * @file freeimg_log.c
 * @brief Thread-safe, GUI-friendly customizable logging and strict ANSI C89
 *        bounded string formatter.
 */

#include "freeimg_log.h"
#include <stdio.h>
#include <string.h>

static freeimg_log_fn        g_log_fn      = NULL;
static void                 *g_log_ctx     = NULL;
static freeimg_log_level     g_log_level   = FREEIMG_LOG_WARNING;
static freeimg_output_msg_fn g_out_msg_fn  = NULL;
static void                 *g_out_msg_ctx = NULL;

/* =========================================================================
 * Strict ANSI C89 Bounded Formatter (no C99 vsnprintf dependency)
 * ========================================================================= */
static void fi_fmt_putc(char *dst, size_t cap, size_t *pos, char ch)
{
    if (*pos + 1 < cap) {
        dst[*pos] = ch;
    }
    (*pos)++;
}

static void fi_fmt_puts(char *dst, size_t cap, size_t *pos, const char *s, int max_len)
{
    int n = 0;
    if (s == NULL) {
        s = "(null)";
    }
    while (*s != '\0' && (max_len < 0 || n < max_len)) {
        fi_fmt_putc(dst, cap, pos, *s);
        s++;
        n++;
    }
}

static void fi_fmt_uint(char *dst, size_t cap, size_t *pos,
                        unsigned long val, unsigned base, int upper,
                        int width, int zero_pad, int left_align, int neg)
{
    static const char digs_lo[] = "0123456789abcdef";
    static const char digs_hi[] = "0123456789ABCDEF";
    const char *digs = upper ? digs_hi : digs_lo;
    char tmp[32];
    int len = 0;
    int total;
    int pad;

    if (val == 0UL) {
        tmp[len++] = '0';
    } else {
        while (val != 0UL && len < 31) {
            tmp[len++] = digs[val % base];
            val /= base;
        }
    }

    total = len + (neg ? 1 : 0);
    pad = (width > total) ? (width - total) : 0;

    if (!left_align) {
        if (neg && zero_pad) {
            fi_fmt_putc(dst, cap, pos, '-');
            neg = 0;
        }
        while (pad > 0) {
            fi_fmt_putc(dst, cap, pos, zero_pad ? '0' : ' ');
            pad--;
        }
    }
    if (neg) {
        fi_fmt_putc(dst, cap, pos, '-');
    }
    while (len > 0) {
        fi_fmt_putc(dst, cap, pos, tmp[--len]);
    }
    if (left_align) {
        while (pad > 0) {
            fi_fmt_putc(dst, cap, pos, ' ');
            pad--;
        }
    }
}

size_t EXPORT freeimg_vsnprintf(char *dst, size_t dst_size, const char *fmt, va_list ap)
{
    size_t pos = 0;
    const char *p;

    if (dst == NULL || dst_size == 0) {
        return 0;
    }
    if (fmt == NULL) {
        dst[0] = '\0';
        return 0;
    }

    for (p = fmt; *p != '\0'; p++) {
        int left_align = 0;
        int zero_pad = 0;
        int width = 0;
        int prec = -1;
        int is_long = 0;
        int is_short = 0;

        if (*p != '%') {
            fi_fmt_putc(dst, dst_size, &pos, *p);
            continue;
        }
        p++;
        if (*p == '\0') {
            break;
        }
        if (*p == '%') {
            fi_fmt_putc(dst, dst_size, &pos, '%');
            continue;
        }

        /* Flags */
        while (*p == '-' || *p == '0' || *p == '+' || *p == ' ' || *p == '#') {
            if (*p == '-') {
                left_align = 1;
            } else if (*p == '0') {
                zero_pad = 1;
            }
            p++;
        }

        /* Width */
        if (*p == '*') {
            width = va_arg(ap, int);
            if (width < 0) {
                left_align = 1;
                width = -width;
            }
            p++;
        } else {
            while (*p >= '0' && *p <= '9') {
                width = width * 10 + (*p - '0');
                p++;
            }
        }

        /* Precision */
        if (*p == '.') {
            p++;
            prec = 0;
            if (*p == '*') {
                prec = va_arg(ap, int);
                if (prec < 0) {
                    prec = -1;
                }
                p++;
            } else {
                while (*p >= '0' && *p <= '9') {
                    prec = prec * 10 + (*p - '0');
                    p++;
                }
            }
        }

        /* Length modifier */
        if (*p == 'l') {
            is_long = 1;
            p++;
            if (*p == 'l') {
                p++;
            }
        } else if (*p == 'h') {
            is_short = 1;
            p++;
            if (*p == 'h') {
                p++;
            }
        } else if (*p == 'z') {
            is_long = 1;
            p++;
        }
        (void)is_short;

        switch (*p) {
            case 's': {
                const char *s = va_arg(ap, const char *);
                fi_fmt_puts(dst, dst_size, &pos, s, prec);
                break;
            }
            case 'c': {
                char c = (char)va_arg(ap, int);
                fi_fmt_putc(dst, dst_size, &pos, c);
                break;
            }
            case 'd':
            case 'i': {
                long v = is_long ? va_arg(ap, long) : (long)va_arg(ap, int);
                unsigned long uv;
                int neg = 0;
                if (v < 0) {
                    neg = 1;
                    uv = (unsigned long)(-(v + 1)) + 1UL;
                } else {
                    uv = (unsigned long)v;
                }
                fi_fmt_uint(dst, dst_size, &pos, uv, 10U, 0, width, zero_pad, left_align, neg);
                break;
            }
            case 'u': {
                unsigned long uv = is_long ? va_arg(ap, unsigned long)
                                           : (unsigned long)va_arg(ap, unsigned int);
                fi_fmt_uint(dst, dst_size, &pos, uv, 10U, 0, width, zero_pad, left_align, 0);
                break;
            }
            case 'x':
            case 'X': {
                unsigned long uv = is_long ? va_arg(ap, unsigned long)
                                           : (unsigned long)va_arg(ap, unsigned int);
                fi_fmt_uint(dst, dst_size, &pos, uv, 16U, (*p == 'X'), width, zero_pad, left_align, 0);
                break;
            }
            case 'o': {
                unsigned long uv = is_long ? va_arg(ap, unsigned long)
                                           : (unsigned long)va_arg(ap, unsigned int);
                fi_fmt_uint(dst, dst_size, &pos, uv, 8U, 0, width, zero_pad, left_align, 0);
                break;
            }
            case 'p': {
                void *ptr = va_arg(ap, void *);
                fi_fmt_puts(dst, dst_size, &pos, "0x", -1);
                fi_fmt_uint(dst, dst_size, &pos, (unsigned long)(size_t)ptr, 16U, 0, 0, 0, 0, 0);
                break;
            }
            case 'f':
            case 'F':
            case 'g':
            case 'G':
            case 'e':
            case 'E': {
                double dv = va_arg(ap, double);
                char fspec[32];
                char fbuf[128];
                int flen = 0;
                fspec[flen++] = '%';
                if (prec >= 0 && prec <= 18) {
                    fspec[flen++] = '.';
                    if (prec >= 10) {
                        fspec[flen++] = (char)('0' + (prec / 10));
                    }
                    fspec[flen++] = (char)('0' + (prec % 10));
                }
                fspec[flen++] = *p;
                fspec[flen] = '\0';
                sprintf(fbuf, fspec, dv);
                fi_fmt_puts(dst, dst_size, &pos, fbuf, -1);
                break;
            }
            default:
                if (*p != '\0') {
                    fi_fmt_putc(dst, dst_size, &pos, *p);
                }
                break;
        }
        if (*p == '\0') {
            break;
        }
    }

    if (pos < dst_size) {
        dst[pos] = '\0';
        return pos;
    }
    dst[dst_size - 1] = '\0';
    return dst_size - 1;
}

size_t EXPORT freeimg_snprintf(char *dst, size_t dst_size, const char *fmt, ...)
{
    va_list ap;
    size_t n;
    va_start(ap, fmt);
    n = freeimg_vsnprintf(dst, dst_size, fmt, ap);
    va_end(ap);
    return n;
}

/* =========================================================================
 * Callback Configuration & Message Dispatch
 * ========================================================================= */
void EXPORT freeimg_log_set_callback(freeimg_log_fn fn, void *user_ctx)
{
    g_log_fn  = fn;
    g_log_ctx = user_ctx;
}

void EXPORT freeimg_log_set_level(freeimg_log_level min_level)
{
    g_log_level = min_level;
}

freeimg_log_level EXPORT freeimg_log_get_level(void)
{
    return g_log_level;
}

void EXPORT freeimg_set_output_message(freeimg_output_msg_fn fn, void *user_ctx)
{
    g_out_msg_fn  = fn;
    g_out_msg_ctx = user_ctx;
}

void EXPORT freeimg_log_puts(int fif, freeimg_log_level level, const char *msg)
{
    freeimg_log_fn lfn;
    void *lctx;
    freeimg_output_msg_fn ofn;
    void *octx;

    if (msg == NULL) {
        return;
    }

    lfn  = g_log_fn;
    lctx = g_log_ctx;
    if (lfn != NULL && level >= g_log_level) {
        lfn(fif, level, msg, lctx);
    }

    ofn  = g_out_msg_fn;
    octx = g_out_msg_ctx;
    if (ofn != NULL && level >= FREEIMG_LOG_WARNING) {
        ofn(fif, msg, octx);
    }
}

void EXPORT freeimg_log_vmsg(int fif, freeimg_log_level level, const char *fmt, va_list ap)
{
    char buf[1024];

    if (fmt == NULL) {
        return;
    }
    if (g_log_fn == NULL && g_out_msg_fn == NULL) {
        return;
    }
    if (g_log_fn != NULL && level < g_log_level &&
        (g_out_msg_fn == NULL || level < FREEIMG_LOG_WARNING)) {
        return;
    }

    freeimg_vsnprintf(buf, sizeof(buf), fmt, ap);
    freeimg_log_puts(fif, level, buf);
}

void EXPORT freeimg_log_msg(int fif, freeimg_log_level level, const char *fmt, ...)
{
    va_list ap;
    if (g_log_fn == NULL && g_out_msg_fn == NULL) {
        return;
    }
    va_start(ap, fmt);
    freeimg_log_vmsg(fif, level, fmt, ap);
    va_end(ap);
}

void EXPORT freeimg_output_message(int fif, const char *fmt, ...)
{
    va_list ap;
    if (g_log_fn == NULL && g_out_msg_fn == NULL) {
        return;
    }
    va_start(ap, fmt);
    freeimg_log_vmsg(fif, FREEIMG_LOG_ERROR, fmt, ap);
    va_end(ap);
}
