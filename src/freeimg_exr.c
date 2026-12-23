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
 * @file freeimg_exr.c
 * @brief Native standalone ANSI C89 OpenEXR 2.0 reader & writer.
 *
 * Implements full OpenEXR 2.0 header parsing, scanline & tiled decoding,
 * scanline encoding, and all standard compression codecs:
 * - NO_COMPRESSION (0)
 * - RLE (1)
 * - ZIPS (2) & ZIP (3)
 * - PIZ (4): 16-bit bitmap compression + 2D integer Haar wavelet + canonical Huffman
 * - PXR24 (5): 24-bit float truncation + channel delta + byte transposition + ZLib
 * - B44 (6) & B44A (7): 4x4 half-float log-space block codec
 *
 * Multi-chunk encoding and decoding run in parallel on @c freeimg_threadpool.
 * Zero C++ dependencies, zero stdout/stderr I/O, 100% @c g_freeimg_alloc.
 */

#include "freeimg_exr.h"
#include "freeimg_alloc.h"
#include "freeimg_bitmap.h"
#include "freeimg_log.h"
#include "freeimg_thread.h"
#include "freeimg_zlib.h"
#include "core/fi_sbuf.h"
#include "core/fi_arena.h"

#include <string.h>
#include <math.h>

static fi_u64 exr_read_le64(const fi_u8 *p) {
    fi_u64 lo = (fi_u64)fi_read_le32(p);
    fi_u64 hi = (fi_u64)fi_read_le32(p + 4);
    return lo | (hi << 32);
}

static void exr_write_le64(fi_u8 *p, fi_u64 v) {
    fi_write_le32(p, (fi_u32)(v & 0xFFFFFFFFUL));
    fi_write_le32(p + 4, (fi_u32)((v >> 32) & 0xFFFFFFFFUL));
}

/* =========================================================================
 * OpenEXR Constants & Structures
 * ========================================================================= */

#define EXR_MAGIC            0x01312F76UL
#define EXR_VERSION_MASK     0x000000FFUL
#define EXR_FLAG_TILED       0x00000200UL
#define EXR_FLAG_LONG_NAMES  0x00000400UL
#define EXR_FLAG_NON_IMAGE   0x00000800UL
#define EXR_FLAG_MULTIPART   0x00001000UL

#define EXR_PT_UINT          0
#define EXR_PT_HALF          1
#define EXR_PT_FLOAT         2

#define EXR_COMP_NONE        0
#define EXR_COMP_RLE         1
#define EXR_COMP_ZIPS        2
#define EXR_COMP_ZIP         3
#define EXR_COMP_PIZ         4
#define EXR_COMP_PXR24       5
#define EXR_COMP_B44         6
#define EXR_COMP_B44A        7

#define EXR_MAX_CHANNELS     64
#define EXR_MAX_NAME         256

typedef struct exr_channel {
    char   name[EXR_MAX_NAME];
    int    pixel_type;
    fi_u8  p_linear;
    int    x_sampling;
    int    y_sampling;
} exr_channel;

typedef struct exr_header {
    exr_channel channels[EXR_MAX_CHANNELS];
    int         num_channels;
    int         compression;
    fi_i32      data_xmin, data_ymin, data_xmax, data_ymax;
    fi_i32      disp_xmin, disp_ymin, disp_xmax, disp_ymax;
    int         line_order;
    float       pixel_aspect;
    int         is_tiled;
    fi_u32      tile_x_size;
    fi_u32      tile_y_size;
    fi_u8       tile_mode;
    int         width;
    int         height;
} exr_header;

/* =========================================================================
 * IEEE-754 Half-Float <-> Float Conversion (Bit-Exact, Reentrant)
 * ========================================================================= */

static float exr_u32_to_float(fi_u32 u) {
    float f;
    memcpy(&f, &u, sizeof(float));
    return f;
}

static fi_u32 exr_float_to_u32(float f) {
    fi_u32 u;
    memcpy(&u, &f, sizeof(fi_u32));
    return u;
}

float EXPORT freeimg_half_to_float(fi_u16 h) {
    fi_u32 sign = (fi_u32)(h >> 15) & 1UL;
    fi_u32 exp  = (fi_u32)(h >> 10) & 0x1FUL;
    fi_u32 mant = (fi_u32)(h & 0x03FFU);
    fi_u32 out;

    if (exp == 0) {
        if (mant == 0) {
            out = sign << 31;
        } else {
            /* Subnormal half-float -> normalized float32 */
            exp = 127 - 14;
            while ((mant & 0x0400UL) == 0) {
                mant <<= 1;
                exp--;
            }
            mant &= 0x03FFUL;
            out = (sign << 31) | (exp << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        /* Inf or NaN */
        out = (sign << 31) | 0x7F800000UL | (mant << 13);
    } else {
        out = (sign << 31) | ((exp + (127 - 15)) << 23) | (mant << 13);
    }

    return exr_u32_to_float(out);
}

fi_u16 EXPORT freeimg_float_to_half(float f) {
    fi_u32 bits = exr_float_to_u32(f);
    fi_u32 sign = (bits >> 16) & 0x8000UL;
    int    exp  = (int)((bits >> 23) & 0xFFUL) - 127 + 15;
    fi_u32 mant = bits & 0x007FFFFFUL;

    if (((bits >> 23) & 0xFFUL) == 0xFFUL) {
        /* Inf or NaN */
        if (mant == 0) {
            return (fi_u16)(sign | 0x7C00UL);
        }
        mant >>= 13;
        return (fi_u16)(sign | 0x7C00UL | mant | (mant == 0 ? 1UL : 0UL));
    }

    if (exp <= 0) {
        if (exp < -10) {
            return (fi_u16)sign;
        }
        mant |= 0x00800000UL;
        {
            unsigned int shift = (unsigned int)(14 - exp);
            fi_u32 half_lsb = 1UL << (shift - 1);
            fi_u32 round_bit = (mant + half_lsb - 1UL + ((mant >> shift) & 1UL)) >> shift;
            return (fi_u16)(sign | round_bit);
        }
    } else if (exp >= 31) {
        return (fi_u16)(sign | 0x7C00UL);
    }

    /* Round to nearest even */
    mant = mant + 0x00000FFFUL + ((mant >> 13) & 1UL);
    if (mant & 0x00800000UL) {
        mant = 0;
        exp++;
        if (exp >= 31) {
            return (fi_u16)(sign | 0x7C00UL);
        }
    }

    return (fi_u16)(sign | ((fi_u32)exp << 10) | (mant >> 13));
}

/* =========================================================================
 * Stream Helpers
 * ========================================================================= */

static int exr_read_exact(const freeimg_io *io, freeimg_handle h, void *buf, size_t n) {
    if (n == 0) return 1;
    return io->read_proc(buf, 1, (unsigned)n, h) == (unsigned)n;
}

static int exr_write_exact(const freeimg_io *io, freeimg_handle h, const void *buf, size_t n) {
    if (n == 0) return 1;
    return io->write_proc(buf, 1, (unsigned)n, h) == (unsigned)n;
}

static int exr_read_cstr(const freeimg_io *io, freeimg_handle h, char *out, size_t max_len) {
    size_t i = 0;
    fi_u8 c;
    for (;;) {
        if (io->read_proc(&c, 1, 1, h) != 1) return 0;
        if (c == 0) {
            out[i] = '\0';
            return 1;
        }
        if (i + 1 < max_len) {
            out[i++] = (char)c;
        }
    }
}

static int exr_write_cstr(const freeimg_io *io, freeimg_handle h, const char *s) {
    size_t len = strlen(s) + 1;
    return exr_write_exact(io, h, s, len);
}

static int exr_lines_per_chunk(int comp) {
    switch (comp) {
        case EXR_COMP_NONE:
        case EXR_COMP_RLE:
        case EXR_COMP_ZIPS:
            return 1;
        case EXR_COMP_ZIP:
        case EXR_COMP_PXR24:
            return 16;
        case EXR_COMP_PIZ:
        case EXR_COMP_B44:
        case EXR_COMP_B44A:
            return 32;
        default:
            return 1;
    }
}

static size_t exr_pt_size(int pt) {
    return (pt == EXR_PT_HALF) ? 2 : 4;
}

/* =========================================================================
 * Predictor & Reorder (RLE / ZIPS / ZIP)
 * ========================================================================= */

static void exr_reorder_and_predict(const fi_u8 *src, fi_u8 *dst, size_t n) {
    size_t half = (n + 1) / 2;
    size_t i;
    fi_u8 *t1 = dst;
    fi_u8 *t2 = dst + half;
    const fi_u8 *p = src;
    const fi_u8 *end = src + n;

    while (p < end) {
        *t1++ = *p++;
        if (p < end) {
            *t2++ = *p++;
        }
    }

    if (n > 1) {
        for (i = n - 1; i >= 1; i--) {
            int d = (int)dst[i] - (int)dst[i - 1] + 128;
            dst[i] = (fi_u8)(d & 0xFF);
        }
    }
}

static void exr_unpredict_and_unreorder(fi_u8 *src, fi_u8 *dst, size_t n) {
    size_t half = (n + 1) / 2;
    size_t i;
    const fi_u8 *t1 = src;
    const fi_u8 *t2 = src + half;
    fi_u8 *out = dst;
    fi_u8 *end = dst + n;

    for (i = 1; i < n; i++) {
        int d = (int)src[i - 1] + (int)src[i] - 128;
        src[i] = (fi_u8)(d & 0xFF);
    }

    while (out < end) {
        *out++ = *t1++;
        if (out < end) {
            *out++ = *t2++;
        }
    }
}

/* =========================================================================
 * RLE Codec
 * ========================================================================= */

static size_t exr_rle_compress(const fi_u8 *in, size_t in_len, fi_u8 *out, size_t out_cap) {
    const fi_u8 *run_start = in;
    const fi_u8 *run_end = in + 1;
    const fi_u8 *in_end = in + in_len;
    fi_u8 *dst = out;
    fi_u8 *dst_end = out + out_cap;

    while (run_start < in_end) {
        while (run_end < in_end && *run_start == *run_end && (run_end - run_start) < 128) {
            run_end++;
        }
        if ((run_end - run_start) >= 3) {
            /* Emit repeat run */
            if (dst + 2 > dst_end) return 0;
            *dst++ = (fi_u8)((run_end - run_start) - 1);
            *dst++ = *run_start;
            run_start = run_end;
        } else {
            /* Emit literal run */
            while (run_end < in_end &&
                   ((run_end + 1 >= in_end || *run_end != *(run_end + 1)) ||
                    (run_end + 2 >= in_end || *(run_end + 1) != *(run_end + 2))) &&
                   (run_end - run_start) < 127) {
                run_end++;
            }
            {
                size_t count = (size_t)(run_end - run_start);
                if (dst + 1 + count > dst_end) return 0;
                *dst++ = (fi_u8)(-(int)count);
                memcpy(dst, run_start, count);
                dst += count;
                run_start = run_end;
            }
        }
        run_end = run_start + 1;
    }

    return (size_t)(dst - out);
}

static int exr_rle_decompress(const fi_u8 *in, size_t in_len, fi_u8 *out, size_t out_len) {
    const fi_u8 *src = in;
    const fi_u8 *src_end = in + in_len;
    fi_u8 *dst = out;
    fi_u8 *dst_end = out + out_len;

    while (src < src_end) {
        fi_i8 count = (fi_i8)(*src++);
        if (count < 0) {
            size_t lit = (size_t)(-(int)count);
            if (src + lit > src_end || dst + lit > dst_end) return 0;
            memcpy(dst, src, lit);
            src += lit;
            dst += lit;
        } else {
            size_t rep = (size_t)count + 1;
            fi_u8 val;
            if (src >= src_end || dst + rep > dst_end) return 0;
            val = *src++;
            memset(dst, val, rep);
            dst += rep;
        }
    }

    return (dst == dst_end) ? 1 : 0;
}

/* =========================================================================
 * PXR24 Codec (24-bit float truncation + delta + byte transposition + ZLib)
 * ========================================================================= */

static fi_u32 exr_float_to_f24(fi_u32 f) {
    fi_u32 s = f & 0x80000000UL;
    fi_u32 e = f & 0x7F800000UL;
    fi_u32 m = f & 0x007FFFFFUL;
    fi_u32 r;

    if (e == 0x7F800000UL) {
        if (m != 0) {
            m >>= 8;
            r = (e >> 8) | m | (m == 0 ? 1UL : 0UL);
        } else {
            r = e >> 8;
        }
    } else {
        r = ((e | m) + (m & 0x80UL)) >> 8;
        if (r >= 0x7F8000UL) {
            r = (e | m) >> 8;
        }
    }
    return (s >> 8) | r;
}

static size_t exr_pxr24_compress(const exr_header *hdr, int chunk_w, int y_start, int n_lines,
                                 const fi_u8 *raw, size_t raw_size, fi_u8 *out, size_t out_cap) {
    fi_u8 *tmp = (fi_u8 *)g_freeimg_alloc.malloc_fn(raw_size);
    fi_u8 *dst;
    const fi_u8 *src = raw;
    int y, c, x;
    fi_u32 zlen;

    if (!tmp) return 0;
    dst = tmp;

    for (y = 0; y < n_lines; y++) {
        int abs_y = y_start + y;
        for (c = 0; c < hdr->num_channels; c++) {
            const exr_channel *ch = &hdr->channels[c];
            int nx;
            if ((abs_y % ch->y_sampling) != 0) continue;
            nx = chunk_w / ch->x_sampling;
            if (ch->pixel_type == EXR_PT_HALF) {
                fi_u8 *p0 = dst;
                fi_u8 *p1 = p0 + nx;
                fi_u32 prev = 0;
                for (x = 0; x < nx; x++) {
                    fi_u32 cur = fi_read_le16(src);
                    fi_u32 diff = (cur - prev) & 0xFFFFUL;
                    prev = cur;
                    src += 2;
                    p0[x] = (fi_u8)(diff >> 8);
                    p1[x] = (fi_u8)(diff & 0xFFUL);
                }
                dst += (size_t)nx * 2;
            } else if (ch->pixel_type == EXR_PT_FLOAT) {
                fi_u8 *p0 = dst;
                fi_u8 *p1 = p0 + nx;
                fi_u8 *p2 = p1 + nx;
                fi_u32 prev = 0;
                for (x = 0; x < nx; x++) {
                    fi_u32 cur = exr_float_to_f24(fi_read_le32(src));
                    fi_u32 diff = (cur - prev) & 0xFFFFFFUL;
                    prev = cur;
                    src += 4;
                    p0[x] = (fi_u8)(diff >> 16);
                    p1[x] = (fi_u8)((diff >> 8) & 0xFFUL);
                    p2[x] = (fi_u8)(diff & 0xFFUL);
                }
                dst += (size_t)nx * 3;
            } else {
                fi_u8 *p0 = dst;
                fi_u8 *p1 = p0 + nx;
                fi_u8 *p2 = p1 + nx;
                fi_u8 *p3 = p2 + nx;
                fi_u32 prev = 0;
                for (x = 0; x < nx; x++) {
                    fi_u32 cur = fi_read_le32(src);
                    fi_u32 diff = cur - prev;
                    prev = cur;
                    src += 4;
                    p0[x] = (fi_u8)(diff >> 24);
                    p1[x] = (fi_u8)((diff >> 16) & 0xFFUL);
                    p2[x] = (fi_u8)((diff >> 8) & 0xFFUL);
                    p3[x] = (fi_u8)(diff & 0xFFUL);
                }
                dst += (size_t)nx * 4;
            }
        }
    }

    zlen = freeimg_zlib_compress(out, (fi_u32)out_cap, tmp, (fi_u32)(dst - tmp));
    g_freeimg_alloc.free_fn(tmp);
    return (size_t)zlen;
}

static int exr_pxr24_decompress(const exr_header *hdr, int chunk_w, int y_start, int n_lines,
                                const fi_u8 *in, size_t in_len, fi_u8 *raw, size_t raw_size) {
    fi_u8 *tmp = (fi_u8 *)g_freeimg_alloc.malloc_fn(raw_size);
    fi_u32 ulen;
    const fi_u8 *src;
    fi_u8 *dst = raw;
    int y, c, x;

    if (!tmp) return 0;
    ulen = freeimg_zlib_uncompress(tmp, (fi_u32)raw_size, in, (fi_u32)in_len);
    if (ulen == 0) {
        g_freeimg_alloc.free_fn(tmp);
        return 0;
    }

    src = tmp;
    for (y = 0; y < n_lines; y++) {
        int abs_y = y_start + y;
        for (c = 0; c < hdr->num_channels; c++) {
            const exr_channel *ch = &hdr->channels[c];
            int nx;
            if ((abs_y % ch->y_sampling) != 0) continue;
            nx = chunk_w / ch->x_sampling;
            if (ch->pixel_type == EXR_PT_HALF) {
                const fi_u8 *p0 = src;
                const fi_u8 *p1 = p0 + nx;
                fi_u32 val = 0;
                if ((size_t)(src - tmp) + (size_t)nx * 2 > (size_t)ulen) {
                    g_freeimg_alloc.free_fn(tmp);
                    return 0;
                }
                for (x = 0; x < nx; x++) {
                    fi_u32 diff = ((fi_u32)p0[x] << 8) | (fi_u32)p1[x];
                    val = (val + diff) & 0xFFFFUL;
                    fi_write_le16(dst, (fi_u16)val);
                    dst += 2;
                }
                src += (size_t)nx * 2;
            } else if (ch->pixel_type == EXR_PT_FLOAT) {
                const fi_u8 *p0 = src;
                const fi_u8 *p1 = p0 + nx;
                const fi_u8 *p2 = p1 + nx;
                fi_u32 val = 0;
                if ((size_t)(src - tmp) + (size_t)nx * 3 > (size_t)ulen) {
                    g_freeimg_alloc.free_fn(tmp);
                    return 0;
                }
                for (x = 0; x < nx; x++) {
                    fi_u32 diff = ((fi_u32)p0[x] << 24) | ((fi_u32)p1[x] << 16) | ((fi_u32)p2[x] << 8);
                    val += diff;
                    fi_write_le32(dst, val);
                    dst += 4;
                }
                src += (size_t)nx * 3;
            } else {
                const fi_u8 *p0 = src;
                const fi_u8 *p1 = p0 + nx;
                const fi_u8 *p2 = p1 + nx;
                const fi_u8 *p3 = p2 + nx;
                fi_u32 val = 0;
                if ((size_t)(src - tmp) + (size_t)nx * 4 > (size_t)ulen) {
                    g_freeimg_alloc.free_fn(tmp);
                    return 0;
                }
                for (x = 0; x < nx; x++) {
                    fi_u32 diff = ((fi_u32)p0[x] << 24) | ((fi_u32)p1[x] << 16) |
                                  ((fi_u32)p2[x] << 8) | (fi_u32)p3[x];
                    val += diff;
                    fi_write_le32(dst, val);
                    dst += 4;
                }
                src += (size_t)nx * 4;
            }
        }
    }

    g_freeimg_alloc.free_fn(tmp);
    return 1;
}

/* =========================================================================
 * B44 / B44A Codec (4x4 Half-Float Block Compression)
 * ========================================================================= */

static fi_u16 exr_b44_half_to_linear(fi_u16 h) {
    if ((h & 0x7C00U) == 0x7C00U) return 0x8000U;
    if (h & 0x8000U) return (fi_u16)(~h);
    return (fi_u16)(h | 0x8000U);
}

static fi_u16 exr_b44_linear_to_half(fi_u16 t) {
    if (t & 0x8000U) return (fi_u16)(t & 0x7FFFU);
    return (fi_u16)(~t);
}

static int exr_b44_shift_and_round(int x, int shift) {
    int a, b;
    x <<= 1;
    a = (1 << shift) - 1;
    shift += 1;
    b = (x >> shift) & 1;
    return (x + a + b) >> shift;
}

static size_t exr_b44_pack_block(const fi_u16 s[16], fi_u8 *b, int flat_fields) {
    fi_u16 t[16];
    fi_u16 t_max = 0;
    int shift = -1;
    int d[16];
    int r[15];
    int i, r_min, r_max;

    for (i = 0; i < 16; i++) {
        t[i] = exr_b44_half_to_linear(s[i]);
        if (t[i] > t_max) t_max = t[i];
    }

    if (flat_fields) {
        int all_eq = 1;
        for (i = 1; i < 16; i++) {
            if (t[i] != t[0]) { all_eq = 0; break; }
        }
        if (all_eq) {
            b[0] = (fi_u8)(t[0] >> 8);
            b[1] = (fi_u8)(t[0] & 0xFFU);
            b[2] = 0xFCU;
            return 3;
        }
    }

    do {
        shift++;
        for (i = 0; i < 16; i++) {
            d[i] = exr_b44_shift_and_round((int)t_max - (int)t[i], shift);
        }
        r[0]  = d[0]  - d[4]  + 32;
        r[1]  = d[4]  - d[8]  + 32;
        r[2]  = d[8]  - d[12] + 32;
        r[3]  = d[0]  - d[1]  + 32;
        r[4]  = d[4]  - d[5]  + 32;
        r[5]  = d[8]  - d[9]  + 32;
        r[6]  = d[12] - d[13] + 32;
        r[7]  = d[1]  - d[2]  + 32;
        r[8]  = d[5]  - d[6]  + 32;
        r[9]  = d[9]  - d[10] + 32;
        r[10] = d[13] - d[14] + 32;
        r[11] = d[2]  - d[3]  + 32;
        r[12] = d[6]  - d[7]  + 32;
        r[13] = d[10] - d[11] + 32;
        r[14] = d[14] - d[15] + 32;

        r_min = r[0]; r_max = r[0];
        for (i = 1; i < 15; i++) {
            if (r[i] < r_min) r_min = r[i];
            if (r[i] > r_max) r_max = r[i];
        }
    } while ((r_min < 0 || r_max > 63) && shift < 13);

    t[0] = (fi_u16)(t_max - (fi_u16)(d[0] << shift));

    b[0]  = (fi_u8)(t[0] >> 8);
    b[1]  = (fi_u8)(t[0] & 0xFFU);
    b[2]  = (fi_u8)((shift << 2) | (r[0] >> 4));
    b[3]  = (fi_u8)((r[0] << 4)  | (r[1] >> 2));
    b[4]  = (fi_u8)((r[1] << 6)  | r[2]);
    b[5]  = (fi_u8)((r[3] << 2)  | (r[4] >> 4));
    b[6]  = (fi_u8)((r[4] << 4)  | (r[5] >> 2));
    b[7]  = (fi_u8)((r[5] << 6)  | r[6]);
    b[8]  = (fi_u8)((r[7] << 2)  | (r[8] >> 4));
    b[9]  = (fi_u8)((r[8] << 4)  | (r[9] >> 2));
    b[10] = (fi_u8)((r[9] << 6)  | r[10]);
    b[11] = (fi_u8)((r[11] << 2) | (r[12] >> 4));
    b[12] = (fi_u8)((r[12] << 4) | (r[13] >> 2));
    b[13] = (fi_u8)((r[13] << 6) | r[14]);
    return 14;
}

static void exr_b44_unpack14(const fi_u8 b[14], fi_u16 s[16]) {
    int shift = (int)(b[2] >> 2);
    int bias = 0x20 << shift;
    int i;

    s[0]  = (fi_u16)(((fi_u16)b[0] << 8) | (fi_u16)b[1]);
    s[4]  = (fi_u16)(s[0]  + (((((int)b[2]  << 4) | (b[3]  >> 4)) & 0x3F) << shift) - bias);
    s[8]  = (fi_u16)(s[4]  + (((((int)b[3]  << 2) | (b[4]  >> 6)) & 0x3F) << shift) - bias);
    s[12] = (fi_u16)(s[8]  + ((  (int)b[4]                        & 0x3F) << shift) - bias);

    s[1]  = (fi_u16)(s[0]  + ((  (int)(b[5] >> 2)                 & 0x3F) << shift) - bias);
    s[5]  = (fi_u16)(s[4]  + (((((int)b[5]  << 4) | (b[6]  >> 4)) & 0x3F) << shift) - bias);
    s[9]  = (fi_u16)(s[8]  + (((((int)b[6]  << 2) | (b[7]  >> 6)) & 0x3F) << shift) - bias);
    s[13] = (fi_u16)(s[12] + ((  (int)b[7]                        & 0x3F) << shift) - bias);

    s[2]  = (fi_u16)(s[1]  + ((  (int)(b[8] >> 2)                 & 0x3F) << shift) - bias);
    s[6]  = (fi_u16)(s[5]  + (((((int)b[8]  << 4) | (b[9]  >> 4)) & 0x3F) << shift) - bias);
    s[10] = (fi_u16)(s[9]  + (((((int)b[9]  << 2) | (b[10] >> 6)) & 0x3F) << shift) - bias);
    s[14] = (fi_u16)(s[13] + ((  (int)b[10]                       & 0x3F) << shift) - bias);

    s[3]  = (fi_u16)(s[2]  + ((  (int)(b[11] >> 2)                & 0x3F) << shift) - bias);
    s[7]  = (fi_u16)(s[6]  + (((((int)b[11] << 4) | (b[12] >> 4)) & 0x3F) << shift) - bias);
    s[11] = (fi_u16)(s[10] + (((((int)b[12] << 2) | (b[13] >> 6)) & 0x3F) << shift) - bias);
    s[15] = (fi_u16)(s[14] + ((  (int)b[13]                       & 0x3F) << shift) - bias);

    for (i = 0; i < 16; i++) {
        s[i] = exr_b44_linear_to_half(s[i]);
    }
}

static size_t exr_b44_compress(const exr_header *hdr, int chunk_w, int y_start, int n_lines,
                               const fi_u8 *raw, fi_u8 *out, size_t out_cap, int flat_fields) {
    /* First deinterleave raw scanlines into per-channel planar buffers */
    size_t ch_off[EXR_MAX_CHANNELS];
    int ch_nx[EXR_MAX_CHANNELS];
    int ch_ny[EXR_MAX_CHANNELS];
    size_t total_planar = 0;
    fi_u8 *planar;
    fi_u8 *dst = out;
    fi_u8 *dst_end = out + out_cap;
    const fi_u8 *src = raw;
    int c, y, bx, by, iy, ix;

    for (c = 0; c < hdr->num_channels; c++) {
        const exr_channel *ch = &hdr->channels[c];
        int ny = 0;
        for (y = 0; y < n_lines; y++) {
            if (((y_start + y) % ch->y_sampling) == 0) ny++;
        }
        ch_nx[c] = chunk_w / ch->x_sampling;
        ch_ny[c] = ny;
        ch_off[c] = total_planar;
        total_planar += (size_t)ch_nx[c] * (size_t)ny * exr_pt_size(ch->pixel_type);
    }

    planar = (fi_u8 *)g_freeimg_alloc.malloc_fn(total_planar > 0 ? total_planar : 1);
    if (!planar) return 0;

    /* Copy scanline-interleaved raw into per-channel planar */
    {
        int ch_row[EXR_MAX_CHANNELS];
        memset(ch_row, 0, sizeof(ch_row));
        for (y = 0; y < n_lines; y++) {
            int abs_y = y_start + y;
            for (c = 0; c < hdr->num_channels; c++) {
                const exr_channel *ch = &hdr->channels[c];
                size_t row_bytes;
                if ((abs_y % ch->y_sampling) != 0) continue;
                row_bytes = (size_t)ch_nx[c] * exr_pt_size(ch->pixel_type);
                memcpy(planar + ch_off[c] + (size_t)ch_row[c] * row_bytes, src, row_bytes);
                src += row_bytes;
                ch_row[c]++;
            }
        }
    }

    /* Encode each channel */
    for (c = 0; c < hdr->num_channels; c++) {
        const exr_channel *ch = &hdr->channels[c];
        int nx = ch_nx[c];
        int ny = ch_ny[c];
        const fi_u8 *plane = planar + ch_off[c];

        if (ch->pixel_type != EXR_PT_HALF) {
            size_t nbytes = (size_t)nx * (size_t)ny * exr_pt_size(ch->pixel_type);
            if (dst + nbytes > dst_end) { g_freeimg_alloc.free_fn(planar); return 0; }
            memcpy(dst, plane, nbytes);
            dst += nbytes;
        } else {
            for (by = 0; by < ny; by += 4) {
                for (bx = 0; bx < nx; bx += 4) {
                    fi_u16 block[16];
                    size_t packed;
                    for (iy = 0; iy < 4; iy++) {
                        int sy = (by + iy < ny) ? (by + iy) : (ny - 1);
                        for (ix = 0; ix < 4; ix++) {
                            int sx = (bx + ix < nx) ? (bx + ix) : (nx - 1);
                            block[iy * 4 + ix] = fi_read_le16(plane + ((size_t)sy * (size_t)nx + (size_t)sx) * 2);
                        }
                    }
                    if (dst + 14 > dst_end) { g_freeimg_alloc.free_fn(planar); return 0; }
                    packed = exr_b44_pack_block(block, dst, flat_fields);
                    dst += packed;
                }
            }
        }
    }

    g_freeimg_alloc.free_fn(planar);
    return (size_t)(dst - out);
}

static int exr_b44_decompress(const exr_header *hdr, int chunk_w, int y_start, int n_lines,
                              const fi_u8 *in, size_t in_len, fi_u8 *raw) {
    size_t ch_off[EXR_MAX_CHANNELS];
    int ch_nx[EXR_MAX_CHANNELS];
    int ch_ny[EXR_MAX_CHANNELS];
    size_t total_planar = 0;
    fi_u8 *planar;
    const fi_u8 *src = in;
    const fi_u8 *src_end = in + in_len;
    fi_u8 *dst = raw;
    int c, y, bx, by, iy, ix;

    for (c = 0; c < hdr->num_channels; c++) {
        const exr_channel *ch = &hdr->channels[c];
        int ny = 0;
        for (y = 0; y < n_lines; y++) {
            if (((y_start + y) % ch->y_sampling) == 0) ny++;
        }
        ch_nx[c] = chunk_w / ch->x_sampling;
        ch_ny[c] = ny;
        ch_off[c] = total_planar;
        total_planar += (size_t)ch_nx[c] * (size_t)ny * exr_pt_size(ch->pixel_type);
    }

    planar = (fi_u8 *)g_freeimg_alloc.malloc_fn(total_planar > 0 ? total_planar : 1);
    if (!planar) return 0;

    for (c = 0; c < hdr->num_channels; c++) {
        const exr_channel *ch = &hdr->channels[c];
        int nx = ch_nx[c];
        int ny = ch_ny[c];
        fi_u8 *plane = planar + ch_off[c];

        if (ch->pixel_type != EXR_PT_HALF) {
            size_t nbytes = (size_t)nx * (size_t)ny * exr_pt_size(ch->pixel_type);
            if (src + nbytes > src_end) { g_freeimg_alloc.free_fn(planar); return 0; }
            memcpy(plane, src, nbytes);
            src += nbytes;
        } else {
            for (by = 0; by < ny; by += 4) {
                for (bx = 0; bx < nx; bx += 4) {
                    fi_u16 block[16];
                    if (src + 3 <= src_end && src[2] == 0xFCU) {
                        fi_u16 v = exr_b44_linear_to_half((fi_u16)(((fi_u16)src[0] << 8) | (fi_u16)src[1]));
                        int k;
                        for (k = 0; k < 16; k++) block[k] = v;
                        src += 3;
                    } else if (src + 14 <= src_end) {
                        exr_b44_unpack14(src, block);
                        src += 14;
                    } else {
                        g_freeimg_alloc.free_fn(planar);
                        return 0;
                    }
                    for (iy = 0; iy < 4 && (by + iy) < ny; iy++) {
                        for (ix = 0; ix < 4 && (bx + ix) < nx; ix++) {
                            fi_write_le16(plane + ((size_t)(by + iy) * (size_t)nx + (size_t)(bx + ix)) * 2,
                                       block[iy * 4 + ix]);
                        }
                    }
                }
            }
        }
    }

    /* Scatter planar back to scanline-interleaved raw */
    {
        int ch_row[EXR_MAX_CHANNELS];
        memset(ch_row, 0, sizeof(ch_row));
        for (y = 0; y < n_lines; y++) {
            int abs_y = y_start + y;
            for (c = 0; c < hdr->num_channels; c++) {
                const exr_channel *ch = &hdr->channels[c];
                size_t row_bytes;
                if ((abs_y % ch->y_sampling) != 0) continue;
                row_bytes = (size_t)ch_nx[c] * exr_pt_size(ch->pixel_type);
                memcpy(dst, planar + ch_off[c] + (size_t)ch_row[c] * row_bytes, row_bytes);
                dst += row_bytes;
                ch_row[c]++;
            }
        }
    }

    g_freeimg_alloc.free_fn(planar);
    return 1;
}

/* =========================================================================
 * PIZ Codec (16-bit Bitmap + 2D Haar Wavelet + Canonical Huffman)
 * ========================================================================= */

#define PIZ_USIZE       65536
#define PIZ_BITMAP_SIZE 8192
#define PIZ_HUF_ENCBITS 16
#define PIZ_HUF_DECBITS 14
#define PIZ_HUF_ENCSIZE ((1 << PIZ_HUF_ENCBITS) + 1)
#define PIZ_HUF_DECSIZE (1 << PIZ_HUF_DECBITS)
#define PIZ_HUF_DECMASK (PIZ_HUF_DECSIZE - 1)
#define PIZ_SHORT_ZEROCODE_RUN 59
#define PIZ_LONG_ZEROCODE_RUN  63
#define PIZ_SHORTEST_LONG_RUN  (2 + PIZ_LONG_ZEROCODE_RUN - PIZ_SHORT_ZEROCODE_RUN)

static void piz_wenc14(fi_u16 a, fi_u16 b, fi_u16 *l, fi_u16 *h) {
    fi_i16 as = (fi_i16)a;
    fi_i16 bs = (fi_i16)b;
    fi_i16 ms = (fi_i16)((as + bs) >> 1);
    fi_i16 ds = (fi_i16)(as - bs);
    *l = (fi_u16)ms;
    *h = (fi_u16)ds;
}

static void piz_wdec14(fi_u16 l, fi_u16 h, fi_u16 *a, fi_u16 *b) {
    fi_i16 ls = (fi_i16)l;
    fi_i16 hs = (fi_i16)h;
    int hi = hs;
    int ai = ls + (hi & 1) + (hi >> 1);
    *a = (fi_u16)ai;
    *b = (fi_u16)(ai - hi);
}

static void piz_wenc16(fi_u16 a, fi_u16 b, fi_u16 *l, fi_u16 *h) {
    int ao = (int)a;
    int bo = (int)b;
    int m = (ao + bo) >> 1;
    int d = ao - bo;
    if (d < 0) m = (m + 0x8000) & 0xFFFF;
    d &= 0xFFFF;
    *l = (fi_u16)m;
    *h = (fi_u16)d;
}

static void piz_wdec16(fi_u16 l, fi_u16 h, fi_u16 *a, fi_u16 *b) {
    int m = (int)l;
    int d = (int)h;
    int bb = (m - (d >> 1)) & 0xFFFF;
    int aa = (d + bb - ((d & 0x8000) ? 0x10000 : 0)) & 0xFFFF;
    *b = (fi_u16)bb;
    *a = (fi_u16)aa;
}

static void piz_wav2d_encode(fi_u16 *in, int nx, int ox, int ny, int oy, fi_u16 mx) {
    int w14 = (mx < (1U << 14));
    int n = (nx > ny) ? ny : nx;
    int p = 1;
    int p2 = 2;

    while (p2 <= n) {
        fi_u16 *py = in;
        fi_u16 *ey = in + oy * (ny - p2);
        int oy1 = oy * p;
        int oy2 = oy * p2;
        int ox1 = ox * p;
        int ox2 = ox * p2;
        fi_u16 i00, i01, i10, i11;

        for (; py <= ey; py += oy2) {
            fi_u16 *px = py;
            fi_u16 *ex = py + ox * (nx - p2);
            for (; px <= ex; px += ox2) {
                fi_u16 *p01 = px + ox1;
                fi_u16 *p10 = px + oy1;
                fi_u16 *p11 = p10 + ox1;
                if (w14) {
                    piz_wenc14(*px, *p01, &i00, &i01);
                    piz_wenc14(*p10, *p11, &i10, &i11);
                    piz_wenc14(i00, i10, px, p10);
                    piz_wenc14(i01, i11, p01, p11);
                } else {
                    piz_wenc16(*px, *p01, &i00, &i01);
                    piz_wenc16(*p10, *p11, &i10, &i11);
                    piz_wenc16(i00, i10, px, p10);
                    piz_wenc16(i01, i11, p01, p11);
                }
            }
            if (nx & p) {
                fi_u16 *p10 = px + oy1;
                if (w14) piz_wenc14(*px, *p10, &i00, p10);
                else     piz_wenc16(*px, *p10, &i00, p10);
                *px = i00;
            }
        }
        if (ny & p) {
            fi_u16 *px = py;
            fi_u16 *ex = py + ox * (nx - p2);
            for (; px <= ex; px += ox2) {
                fi_u16 *p01 = px + ox1;
                if (w14) piz_wenc14(*px, *p01, &i00, p01);
                else     piz_wenc16(*px, *p01, &i00, p01);
                *px = i00;
            }
        }
        p = p2;
        p2 <<= 1;
    }
}

static void piz_wav2d_decode(fi_u16 *in, int nx, int ox, int ny, int oy, fi_u16 mx) {
    int w14 = (mx < (1U << 14));
    int n = (nx > ny) ? ny : nx;
    int p = 1;
    int p2;

    while (p <= n) p <<= 1;
    p >>= 1;
    p2 = p;
    p >>= 1;

    while (p >= 1) {
        fi_u16 *py = in;
        fi_u16 *ey = in + oy * (ny - p2);
        int oy1 = oy * p;
        int oy2 = oy * p2;
        int ox1 = ox * p;
        int ox2 = ox * p2;
        fi_u16 i00, i01, i10, i11;

        for (; py <= ey; py += oy2) {
            fi_u16 *px = py;
            fi_u16 *ex = py + ox * (nx - p2);
            for (; px <= ex; px += ox2) {
                fi_u16 *p01 = px + ox1;
                fi_u16 *p10 = px + oy1;
                fi_u16 *p11 = p10 + ox1;
                if (w14) {
                    piz_wdec14(*px, *p10, &i00, &i10);
                    piz_wdec14(*p01, *p11, &i01, &i11);
                    piz_wdec14(i00, i01, px, p01);
                    piz_wdec14(i10, i11, p10, p11);
                } else {
                    piz_wdec16(*px, *p10, &i00, &i10);
                    piz_wdec16(*p01, *p11, &i01, &i11);
                    piz_wdec16(i00, i01, px, p01);
                    piz_wdec16(i10, i11, p10, p11);
                }
            }
            if (nx & p) {
                fi_u16 *p10 = px + oy1;
                if (w14) piz_wdec14(*px, *p10, &i00, p10);
                else     piz_wdec16(*px, *p10, &i00, p10);
                *px = i00;
            }
        }
        if (ny & p) {
            fi_u16 *px = py;
            fi_u16 *ex = py + ox * (nx - p2);
            for (; px <= ex; px += ox2) {
                fi_u16 *p01 = px + ox1;
                if (w14) piz_wdec14(*px, *p01, &i00, p01);
                else     piz_wdec16(*px, *p01, &i00, p01);
                *px = i00;
            }
        }
        p2 = p;
        p >>= 1;
    }
}

/* PIZ Huffman structures */
typedef struct piz_hdec {
    int  len;
    int  lit;
    int *p;
} piz_hdec;

typedef struct piz_bit_writer {
    fi_u8 *buf;
    size_t cap;
    size_t pos;
    fi_u64 acc;
    int    bits;
} piz_bit_writer;

static int piz_bw_put(piz_bit_writer *bw, fi_u64 code, int nbits) {
    bw->acc = (bw->acc << nbits) | (code & ((((fi_u64)1) << nbits) - 1));
    bw->bits += nbits;
    while (bw->bits >= 8) {
        if (bw->pos >= bw->cap) return 0;
        bw->bits -= 8;
        bw->buf[bw->pos++] = (fi_u8)((bw->acc >> bw->bits) & 0xFFU);
    }
    return 1;
}

static int piz_bw_flush(piz_bit_writer *bw) {
    if (bw->bits > 0) {
        if (bw->pos >= bw->cap) return 0;
        bw->buf[bw->pos++] = (fi_u8)((bw->acc << (8 - bw->bits)) & 0xFFU);
        bw->bits = 0;
    }
    return 1;
}

typedef struct piz_bit_reader {
    const fi_u8 *buf;
    size_t       len;
    size_t       pos;
    fi_u64       acc;
    int          bits;
} piz_bit_reader;

static void piz_br_fill(piz_bit_reader *br) {
    while (br->bits <= 56 && br->pos < br->len) {
        br->acc = (br->acc << 8) | (fi_u64)br->buf[br->pos++];
        br->bits += 8;
    }
}

static fi_u64 piz_br_get(piz_bit_reader *br, int nbits) {
    fi_u64 v;
    if (br->bits < nbits) piz_br_fill(br);
    if (br->bits < nbits) return 0;
    br->bits -= nbits;
    v = (br->acc >> br->bits) & ((((fi_u64)1) << nbits) - 1);
    return v;
}

static int piz_canonical_codes(fi_u64 *hcode) {
    fi_u64 n[59];
    int i;
    fi_u64 c = 0;

    memset(n, 0, sizeof(n));
    for (i = 0; i < PIZ_HUF_ENCSIZE; i++) {
        if (hcode[i] > 58) return 0;
        n[hcode[i]]++;
    }
    for (i = 58; i > 0; i--) {
        fi_u64 nc = (c + n[i]) >> 1;
        n[i] = c;
        c = nc;
    }
    for (i = 0; i < PIZ_HUF_ENCSIZE; i++) {
        int l = (int)hcode[i];
        if (l > 0) {
            hcode[i] = (fi_u64)l | (n[l]++ << 6);
        }
    }
    return 1;
}

/* Min-heap for canonical Huffman length construction */
static void piz_heap_sift_down(int *heap, int n, int idx, const fi_u64 *freq) {
    int cur = idx;
    for (;;) {
        int l = cur * 2 + 1;
        int r = cur * 2 + 2;
        int best = cur;
        if (l < n && (freq[heap[l]] < freq[heap[best]] ||
                      (freq[heap[l]] == freq[heap[best]] && heap[l] < heap[best]))) {
            best = l;
        }
        if (r < n && (freq[heap[r]] < freq[heap[best]] ||
                      (freq[heap[r]] == freq[heap[best]] && heap[r] < heap[best]))) {
            best = r;
        }
        if (best == cur) break;
        {
            int tmp = heap[cur];
            heap[cur] = heap[best];
            heap[best] = tmp;
        }
        cur = best;
    }
}

static int piz_build_enc_table(fi_u64 *frq, int *im, int *iM) {
    int *hlink = (int *)g_freeimg_alloc.malloc_fn(PIZ_HUF_ENCSIZE * sizeof(int));
    int *fheap = (int *)g_freeimg_alloc.malloc_fn(PIZ_HUF_ENCSIZE * sizeof(int));
    fi_u64 *scode = (fi_u64 *)g_freeimg_alloc.calloc_fn(PIZ_HUF_ENCSIZE, sizeof(fi_u64));
    int nf = 0;
    int i, min_s = 0, max_s = 0;

    if (!hlink || !fheap || !scode) {
        g_freeimg_alloc.free_fn(hlink);
        g_freeimg_alloc.free_fn(fheap);
        g_freeimg_alloc.free_fn(scode);
        return 0;
    }

    while (min_s < PIZ_HUF_ENCSIZE && frq[min_s] == 0) min_s++;
    for (i = min_s; i < PIZ_HUF_ENCSIZE; i++) {
        hlink[i] = i;
        if (frq[i] > 0) {
            fheap[nf++] = i;
            max_s = i;
        }
    }
    max_s++;
    frq[max_s] = 1;
    hlink[max_s] = max_s;
    fheap[nf++] = max_s;

    *im = min_s;
    *iM = max_s;

    for (i = nf / 2 - 1; i >= 0; i--) {
        piz_heap_sift_down(fheap, nf, i, frq);
    }

    while (nf > 1) {
        int mm = fheap[0];
        int m;
        fheap[0] = fheap[--nf];
        piz_heap_sift_down(fheap, nf, 0, frq);
        m = fheap[0];
        frq[m] += frq[mm];
        piz_heap_sift_down(fheap, nf, 0, frq);

        for (i = m; ; i = hlink[i]) {
            scode[i]++;
            if (scode[i] > 58) {
                g_freeimg_alloc.free_fn(hlink);
                g_freeimg_alloc.free_fn(fheap);
                g_freeimg_alloc.free_fn(scode);
                return 0;
            }
            if (hlink[i] == i) {
                hlink[i] = mm;
                break;
            }
        }
        for (i = mm; ; i = hlink[i]) {
            scode[i]++;
            if (scode[i] > 58) {
                g_freeimg_alloc.free_fn(hlink);
                g_freeimg_alloc.free_fn(fheap);
                g_freeimg_alloc.free_fn(scode);
                return 0;
            }
            if (hlink[i] == i) break;
        }
    }

    if (!piz_canonical_codes(scode)) {
        g_freeimg_alloc.free_fn(hlink);
        g_freeimg_alloc.free_fn(fheap);
        g_freeimg_alloc.free_fn(scode);
        return 0;
    }

    memcpy(frq, scode, PIZ_HUF_ENCSIZE * sizeof(fi_u64));
    g_freeimg_alloc.free_fn(hlink);
    g_freeimg_alloc.free_fn(fheap);
    g_freeimg_alloc.free_fn(scode);
    return 1;
}

static size_t piz_huf_compress(const fi_u16 *raw, size_t n_raw, fi_u8 *out, size_t out_cap) {
    fi_u64 *freq;
    int im = 0, iM = 0;
    size_t i, table_start, table_len, data_start, n_bits;
    piz_bit_writer bw;

    if (n_raw == 0 || out_cap < 20) return 0;

    freq = (fi_u64 *)g_freeimg_alloc.calloc_fn(PIZ_HUF_ENCSIZE, sizeof(fi_u64));
    if (!freq) return 0;

    for (i = 0; i < n_raw; i++) freq[raw[i]]++;
    if (!piz_build_enc_table(freq, &im, &iM)) {
        g_freeimg_alloc.free_fn(freq);
        return 0;
    }

    /* Pack Huffman code length table starting at offset 20 */
    table_start = 20;
    memset(&bw, 0, sizeof(bw));
    bw.buf = out + table_start;
    bw.cap = out_cap - table_start;

    for (i = (size_t)im; i <= (size_t)iM; ) {
        int l = (int)(freq[i] & 63);
        if (l == 0) {
            size_t run = 1;
            while (i + run <= (size_t)iM && (freq[i + run] & 63) == 0 && run < 255 + PIZ_SHORTEST_LONG_RUN) {
                run++;
            }
            if (run >= 2) {
                if (run >= PIZ_SHORTEST_LONG_RUN) {
                    if (!piz_bw_put(&bw, PIZ_LONG_ZEROCODE_RUN, 6) ||
                        !piz_bw_put(&bw, (fi_u64)(run - PIZ_SHORTEST_LONG_RUN), 8)) {
                        g_freeimg_alloc.free_fn(freq);
                        return 0;
                    }
                } else {
                    if (!piz_bw_put(&bw, (fi_u64)(PIZ_SHORT_ZEROCODE_RUN + run - 2), 6)) {
                        g_freeimg_alloc.free_fn(freq);
                        return 0;
                    }
                }
                i += run;
                continue;
            }
        }
        if (!piz_bw_put(&bw, (fi_u64)l, 6)) {
            g_freeimg_alloc.free_fn(freq);
            return 0;
        }
        i++;
    }
    if (!piz_bw_flush(&bw)) {
        g_freeimg_alloc.free_fn(freq);
        return 0;
    }
    table_len = bw.pos;

    /* Encode symbol stream with RLE runs using symbol iM */
    data_start = table_start + table_len;
    memset(&bw, 0, sizeof(bw));
    bw.buf = out + data_start;
    bw.cap = out_cap - data_start;
    n_bits = 0;

    {
        fi_u16 s = raw[0];
        int cs = 0;
        fi_u64 rl_code = freq[iM] >> 6;
        int    rl_len  = (int)(freq[iM] & 63);

        for (i = 1; i < n_raw; i++) {
            fi_u16 ns = raw[i];
            if (s == ns && cs < 255) {
                cs++;
            } else {
                fi_u64 sc = freq[s] >> 6;
                int    sl = (int)(freq[s] & 63);
                if (sl + rl_len + 8 < sl * (cs + 1)) {
                    if (!piz_bw_put(&bw, sc, sl) ||
                        !piz_bw_put(&bw, rl_code, rl_len) ||
                        !piz_bw_put(&bw, (fi_u64)cs, 8)) {
                        g_freeimg_alloc.free_fn(freq);
                        return 0;
                    }
                    n_bits += (size_t)(sl + rl_len + 8);
                } else {
                    int k;
                    for (k = 0; k <= cs; k++) {
                        if (!piz_bw_put(&bw, sc, sl)) {
                            g_freeimg_alloc.free_fn(freq);
                            return 0;
                        }
                        n_bits += (size_t)sl;
                    }
                }
                s = ns;
                cs = 0;
            }
        }
        {
            fi_u64 sc = freq[s] >> 6;
            int    sl = (int)(freq[s] & 63);
            if (sl + rl_len + 8 < sl * (cs + 1)) {
                if (!piz_bw_put(&bw, sc, sl) ||
                    !piz_bw_put(&bw, rl_code, rl_len) ||
                    !piz_bw_put(&bw, (fi_u64)cs, 8)) {
                    g_freeimg_alloc.free_fn(freq);
                    return 0;
                }
                n_bits += (size_t)(sl + rl_len + 8);
            } else {
                int k;
                for (k = 0; k <= cs; k++) {
                    if (!piz_bw_put(&bw, sc, sl)) {
                        g_freeimg_alloc.free_fn(freq);
                        return 0;
                    }
                    n_bits += (size_t)sl;
                }
            }
        }
    }

    if (!piz_bw_flush(&bw)) {
        g_freeimg_alloc.free_fn(freq);
        return 0;
    }

    /* Write 20-byte Huffman header */
    fi_write_le32(out + 0,  (fi_u32)im);
    fi_write_le32(out + 4,  (fi_u32)iM);
    fi_write_le32(out + 8,  (fi_u32)table_len);
    fi_write_le32(out + 12, (fi_u32)n_bits);
    fi_write_le32(out + 16, 0);

    g_freeimg_alloc.free_fn(freq);
    return data_start + bw.pos;
}

static int piz_huf_decompress(const fi_u8 *in, size_t in_len, fi_u16 *out, size_t n_out) {
    fi_u32 im, iM, n_bits;
    fi_u64 *hcode;
    piz_hdec *hdec;
    piz_bit_reader br;
    size_t i, out_pos = 0;
    int ok = 1;

    if (n_out == 0) return 1;
    if (in_len < 20) return 0;

    im     = fi_read_le32(in + 0);
    iM     = fi_read_le32(in + 4);
    /* table_len at +8 is informational in OpenEXR; decoder advances naturally */
    n_bits = fi_read_le32(in + 12);

    if (im >= PIZ_HUF_ENCSIZE || iM >= PIZ_HUF_ENCSIZE || im > iM) return 0;

    hcode = (fi_u64 *)g_freeimg_alloc.calloc_fn(PIZ_HUF_ENCSIZE, sizeof(fi_u64));
    hdec  = (piz_hdec *)g_freeimg_alloc.calloc_fn(PIZ_HUF_DECSIZE, sizeof(piz_hdec));
    if (!hcode || !hdec) {
        g_freeimg_alloc.free_fn(hcode);
        g_freeimg_alloc.free_fn(hdec);
        return 0;
    }

    /* Unpack code lengths */
    memset(&br, 0, sizeof(br));
    br.buf = in + 20;
    br.len = in_len - 20;

    for (i = (size_t)im; i <= (size_t)iM; ) {
        fi_u64 l = piz_br_get(&br, 6);
        if (l == PIZ_LONG_ZEROCODE_RUN) {
            size_t run = (size_t)piz_br_get(&br, 8) + PIZ_SHORTEST_LONG_RUN;
            if (i + run > (size_t)iM + 1) { ok = 0; break; }
            i += run;
        } else if (l >= PIZ_SHORT_ZEROCODE_RUN) {
            size_t run = (size_t)(l - PIZ_SHORT_ZEROCODE_RUN + 2);
            if (i + run > (size_t)iM + 1) { ok = 0; break; }
            i += run;
        } else {
            hcode[i++] = l;
        }
    }

    if (ok && !piz_canonical_codes(hcode)) ok = 0;

    /* Build fast 14-bit lookup decode table + overflow buckets */
    if (ok) {
        for (i = (size_t)im; i <= (size_t)iM; i++) {
            fi_u64 c = hcode[i] >> 6;
            int    l = (int)(hcode[i] & 63);
            if (l == 0) continue;
            if (l > PIZ_HUF_DECBITS) {
                piz_hdec *pl = &hdec[(c >> (l - PIZ_HUF_DECBITS)) & PIZ_HUF_DECMASK];
                int *np;
                if (pl->len) { ok = 0; break; }
                np = (int *)g_freeimg_alloc.realloc_fn(pl->p, (size_t)(pl->lit + 1) * sizeof(int));
                if (!np) { ok = 0; break; }
                pl->p = np;
                pl->p[pl->lit++] = (int)i;
            } else {
                int shift = PIZ_HUF_DECBITS - l;
                size_t start = (size_t)(c << shift);
                size_t count = (size_t)1 << shift;
                size_t k;
                for (k = 0; k < count; k++) {
                    piz_hdec *pl = &hdec[start + k];
                    pl->len = l;
                    pl->lit = (int)i;
                }
            }
        }
    }

    /* Decode bitstream: data starts right after table_bytes consumed */
    if (ok) {
        size_t table_bytes = br.pos - (size_t)(br.bits / 8);
        if (20 + table_bytes > in_len) {
            ok = 0;
        } else {
            const fi_u8 *data_ptr = in + 20 + table_bytes;
            size_t data_len = in_len - (20 + table_bytes);
            size_t bits_left = (size_t)n_bits;
            fi_u64 acc = 0;
            int    lc = 0;
            size_t dpos = 0;

            while (bits_left > 0 || lc > 0) {
                piz_hdec *pl;
                int sym = -1;
                int clen = 0;

                while (lc < PIZ_HUF_DECBITS && dpos < data_len) {
                    acc = (acc << 8) | (fi_u64)data_ptr[dpos++];
                    lc += 8;
                }
                if (lc >= PIZ_HUF_DECBITS) {
                    pl = &hdec[(acc >> (lc - PIZ_HUF_DECBITS)) & PIZ_HUF_DECMASK];
                } else if (lc > 0) {
                    pl = &hdec[(acc << (PIZ_HUF_DECBITS - lc)) & PIZ_HUF_DECMASK];
                } else {
                    break;
                }

                if (pl->len > 0) {
                    clen = pl->len;
                    sym  = pl->lit;
                } else if (pl->p != NULL) {
                    int k;
                    for (k = 0; k < pl->lit; k++) {
                        int cand = pl->p[k];
                        int l = (int)(hcode[cand] & 63);
                        while (lc < l && dpos < data_len) {
                            acc = (acc << 8) | (fi_u64)data_ptr[dpos++];
                            lc += 8;
                        }
                        if (lc >= l) {
                            fi_u64 mask = (((fi_u64)1) << l) - 1;
                            if (((acc >> (lc - l)) & mask) == (hcode[cand] >> 6)) {
                                clen = l;
                                sym = cand;
                                break;
                            }
                        }
                    }
                }

                if (sym < 0 || clen <= 0 || clen > lc) {
                    ok = 0;
                    break;
                }
                lc -= clen;
                if ((size_t)clen > bits_left) {
                    bits_left = 0;
                } else {
                    bits_left -= (size_t)clen;
                }

                if ((fi_u32)sym == iM) {
                    int run, k;
                    fi_u16 prev;
                    while (lc < 8 && dpos < data_len) {
                        acc = (acc << 8) | (fi_u64)data_ptr[dpos++];
                        lc += 8;
                    }
                    if (lc < 8 || out_pos == 0) { ok = 0; break; }
                    lc -= 8;
                    run = (int)((acc >> lc) & 0xFFU);
                    if (bits_left >= 8) bits_left -= 8; else bits_left = 0;
                    if (out_pos + (size_t)run > n_out) { ok = 0; break; }
                    prev = out[out_pos - 1];
                    for (k = 0; k < run; k++) out[out_pos++] = prev;
                } else {
                    if (out_pos >= n_out) { ok = 0; break; }
                    out[out_pos++] = (fi_u16)sym;
                }
                if (out_pos == n_out) break;
            }
            if (out_pos != n_out) ok = 0;
        }
    }

    for (i = 0; i < PIZ_HUF_DECSIZE; i++) {
        if (hdec[i].p) g_freeimg_alloc.free_fn(hdec[i].p);
    }
    g_freeimg_alloc.free_fn(hdec);
    g_freeimg_alloc.free_fn(hcode);
    return ok;
}

static size_t exr_piz_compress(const exr_header *hdr, int chunk_w, int y_start, int n_lines,
                               const fi_u8 *raw, size_t raw_size, fi_u8 *out, size_t out_cap) {
    size_t n_u16 = raw_size / 2;
    fi_u16 *tmp;
    fi_u16 *lut;
    fi_u8  *bitmap;
    size_t ch_off[EXR_MAX_CHANNELS];
    int    ch_nx[EXR_MAX_CHANNELS];
    int    ch_ny[EXR_MAX_CHANNELS];
    int    ch_sz[EXR_MAX_CHANNELS];
    int    ch_row[EXR_MAX_CHANNELS];
    size_t pos = 0;
    int    c, y, x, j;
    fi_u16 min_nz = PIZ_BITMAP_SIZE - 1, max_nz = 0;
    fi_u16 max_val = 0;
    size_t hdr_len, huf_len;

    if (n_u16 == 0 || (raw_size & 1) != 0) return 0;

    tmp    = (fi_u16 *)g_freeimg_alloc.malloc_fn(n_u16 * sizeof(fi_u16));
    lut    = (fi_u16 *)g_freeimg_alloc.calloc_fn(PIZ_USIZE, sizeof(fi_u16));
    bitmap = (fi_u8  *)g_freeimg_alloc.calloc_fn(PIZ_BITMAP_SIZE, 1);
    if (!tmp || !lut || !bitmap) {
        g_freeimg_alloc.free_fn(tmp);
        g_freeimg_alloc.free_fn(lut);
        g_freeimg_alloc.free_fn(bitmap);
        return 0;
    }

    for (c = 0; c < hdr->num_channels; c++) {
        const exr_channel *ch = &hdr->channels[c];
        int ny = 0;
        for (y = 0; y < n_lines; y++) {
            if (((y_start + y) % ch->y_sampling) == 0) ny++;
        }
        ch_nx[c] = chunk_w / ch->x_sampling;
        ch_ny[c] = ny;
        ch_sz[c] = (ch->pixel_type == EXR_PT_HALF) ? 1 : 2;
        ch_off[c] = pos;
        pos += (size_t)ch_nx[c] * (size_t)ny * (size_t)ch_sz[c];
        ch_row[c] = 0;
    }

    /* Deinterleave scanlines into per-channel planar u16 arrays */
    {
        const fi_u8 *src = raw;
        for (y = 0; y < n_lines; y++) {
            int abs_y = y_start + y;
            for (c = 0; c < hdr->num_channels; c++) {
                const exr_channel *ch = &hdr->channels[c];
                size_t cnt;
                fi_u16 *dst_row;
                if ((abs_y % ch->y_sampling) != 0) continue;
                cnt = (size_t)ch_nx[c] * (size_t)ch_sz[c];
                dst_row = tmp + ch_off[c] + (size_t)ch_row[c] * cnt;
                for (x = 0; x < (int)cnt; x++) {
                    dst_row[x] = fi_read_le16(src);
                    src += 2;
                }
                ch_row[c]++;
            }
        }
    }

    /* Build bitmap of used u16 values */
    for (pos = 0; pos < n_u16; pos++) {
        fi_u16 v = tmp[pos];
        bitmap[v >> 3] |= (fi_u8)(1U << (v & 7));
    }
    bitmap[0] &= (fi_u8)~1U; /* value 0 is implicit */

    for (j = 0; j < PIZ_BITMAP_SIZE; j++) {
        if (bitmap[j] != 0) {
            if ((fi_u16)j < min_nz) min_nz = (fi_u16)j;
            if ((fi_u16)j > max_nz) max_nz = (fi_u16)j;
        }
    }

    /* Forward LUT mapping */
    {
        fi_u16 k = 0;
        for (j = 0; j < PIZ_USIZE; j++) {
            if (j == 0 || (bitmap[j >> 3] & (1U << (j & 7)))) {
                lut[j] = k++;
            }
        }
        max_val = (k > 0) ? (fi_u16)(k - 1) : 0;
    }

    for (pos = 0; pos < n_u16; pos++) {
        tmp[pos] = lut[tmp[pos]];
    }

    /* Apply 2D Haar wavelet per channel plane */
    for (c = 0; c < hdr->num_channels; c++) {
        for (j = 0; j < ch_sz[c]; j++) {
            piz_wav2d_encode(tmp + ch_off[c] + j, ch_nx[c], ch_sz[c],
                             ch_ny[c], ch_nx[c] * ch_sz[c], max_val);
        }
    }

    /* Write min_nz, max_nz, bitmap slice, huf_len, huf_bytes */
    hdr_len = 4 + ((min_nz <= max_nz) ? (size_t)(max_nz - min_nz + 1) : 0) + 4;
    if (hdr_len >= out_cap) {
        g_freeimg_alloc.free_fn(tmp);
        g_freeimg_alloc.free_fn(lut);
        g_freeimg_alloc.free_fn(bitmap);
        return 0;
    }

    fi_write_le16(out + 0, min_nz);
    fi_write_le16(out + 2, max_nz);
    if (min_nz <= max_nz) {
        memcpy(out + 4, bitmap + min_nz, (size_t)(max_nz - min_nz + 1));
    }

    huf_len = piz_huf_compress(tmp, n_u16, out + hdr_len, out_cap - hdr_len);
    if (huf_len == 0) {
        g_freeimg_alloc.free_fn(tmp);
        g_freeimg_alloc.free_fn(lut);
        g_freeimg_alloc.free_fn(bitmap);
        return 0;
    }
    fi_write_le32(out + hdr_len - 4, (fi_u32)huf_len);

    g_freeimg_alloc.free_fn(tmp);
    g_freeimg_alloc.free_fn(lut);
    g_freeimg_alloc.free_fn(bitmap);
    return hdr_len + huf_len;
}

static int exr_piz_decompress(const exr_header *hdr, int chunk_w, int y_start, int n_lines,
                              const fi_u8 *in, size_t in_len, fi_u8 *raw, size_t raw_size) {
    size_t n_u16 = raw_size / 2;
    fi_u16 min_nz, max_nz, max_val;
    fi_u32 huf_len;
    size_t bmap_len, hdr_len, pos = 0;
    fi_u8  *bitmap;
    fi_u16 *lut;
    fi_u16 *tmp;
    size_t ch_off[EXR_MAX_CHANNELS];
    int    ch_nx[EXR_MAX_CHANNELS];
    int    ch_ny[EXR_MAX_CHANNELS];
    int    ch_sz[EXR_MAX_CHANNELS];
    int    ch_row[EXR_MAX_CHANNELS];
    int    c, y, x, j;

    if (n_u16 == 0 || in_len < 8) return 0;

    min_nz = fi_read_le16(in + 0);
    max_nz = fi_read_le16(in + 2);
    if (max_nz >= PIZ_BITMAP_SIZE) return 0;

    bmap_len = (min_nz <= max_nz) ? (size_t)(max_nz - min_nz + 1) : 0;
    hdr_len  = 4 + bmap_len + 4;
    if (hdr_len > in_len) return 0;

    huf_len = fi_read_le32(in + 4 + bmap_len);
    if (hdr_len + (size_t)huf_len > in_len) return 0;

    bitmap = (fi_u8  *)g_freeimg_alloc.calloc_fn(PIZ_BITMAP_SIZE, 1);
    lut    = (fi_u16 *)g_freeimg_alloc.calloc_fn(PIZ_USIZE, sizeof(fi_u16));
    tmp    = (fi_u16 *)g_freeimg_alloc.malloc_fn(n_u16 * sizeof(fi_u16));
    if (!bitmap || !lut || !tmp) {
        g_freeimg_alloc.free_fn(bitmap);
        g_freeimg_alloc.free_fn(lut);
        g_freeimg_alloc.free_fn(tmp);
        return 0;
    }

    if (min_nz <= max_nz) {
        memcpy(bitmap + min_nz, in + 4, bmap_len);
    }

    /* Reverse LUT mapping */
    {
        fi_u16 k = 0;
        for (j = 0; j < PIZ_USIZE; j++) {
            if (j == 0 || (bitmap[j >> 3] & (1U << (j & 7)))) {
                lut[k++] = (fi_u16)j;
            }
        }
        max_val = (k > 0) ? (fi_u16)(k - 1) : 0;
    }

    if (!piz_huf_decompress(in + hdr_len, (size_t)huf_len, tmp, n_u16)) {
        g_freeimg_alloc.free_fn(bitmap);
        g_freeimg_alloc.free_fn(lut);
        g_freeimg_alloc.free_fn(tmp);
        return 0;
    }

    for (c = 0; c < hdr->num_channels; c++) {
        const exr_channel *ch = &hdr->channels[c];
        int ny = 0;
        for (y = 0; y < n_lines; y++) {
            if (((y_start + y) % ch->y_sampling) == 0) ny++;
        }
        ch_nx[c] = chunk_w / ch->x_sampling;
        ch_ny[c] = ny;
        ch_sz[c] = (ch->pixel_type == EXR_PT_HALF) ? 1 : 2;
        ch_off[c] = pos;
        pos += (size_t)ch_nx[c] * (size_t)ny * (size_t)ch_sz[c];
        ch_row[c] = 0;
    }

    /* Inverse 2D Haar wavelet */
    for (c = 0; c < hdr->num_channels; c++) {
        for (j = 0; j < ch_sz[c]; j++) {
            piz_wav2d_decode(tmp + ch_off[c] + j, ch_nx[c], ch_sz[c],
                             ch_ny[c], ch_nx[c] * ch_sz[c], max_val);
        }
    }

    for (pos = 0; pos < n_u16; pos++) {
        tmp[pos] = lut[tmp[pos]];
    }

    /* Scatter planar back to scanline-interleaved raw */
    {
        fi_u8 *dst = raw;
        for (y = 0; y < n_lines; y++) {
            int abs_y = y_start + y;
            for (c = 0; c < hdr->num_channels; c++) {
                const exr_channel *ch = &hdr->channels[c];
                size_t cnt;
                const fi_u16 *src_row;
                if ((abs_y % ch->y_sampling) != 0) continue;
                cnt = (size_t)ch_nx[c] * (size_t)ch_sz[c];
                src_row = tmp + ch_off[c] + (size_t)ch_row[c] * cnt;
                for (x = 0; x < (int)cnt; x++) {
                    fi_write_le16(dst, src_row[x]);
                    dst += 2;
                }
                ch_row[c]++;
            }
        }
    }

    g_freeimg_alloc.free_fn(bitmap);
    g_freeimg_alloc.free_fn(lut);
    g_freeimg_alloc.free_fn(tmp);
    return 1;
}

/* =========================================================================
 * Header Validation & Parsing
 * ========================================================================= */

int fi_exr_validate_stream(const freeimg_io *io, freeimg_handle handle) {
    fi_u8 sig[8];
    fi_u32 magic, ver;
    if (!io || !handle) return 0;
    if (io->read_proc(sig, 1, 8, handle) != 8) return 0;
    magic = fi_read_le32(sig);
    ver   = fi_read_le32(sig + 4);
    return (magic == EXR_MAGIC && (ver & EXR_VERSION_MASK) == 2UL) ? 1 : 0;
}

static int exr_read_header(const freeimg_io *io, freeimg_handle handle, exr_header *hdr) {
    fi_u8 sig[8];
    fi_u32 magic, ver;

    memset(hdr, 0, sizeof(*hdr));
    hdr->pixel_aspect = 1.0f;

    if (!exr_read_exact(io, handle, sig, 8)) return 0;
    magic = fi_read_le32(sig);
    ver   = fi_read_le32(sig + 4);
    if (magic != EXR_MAGIC || (ver & EXR_VERSION_MASK) != 2UL) return 0;
    if (ver & (EXR_FLAG_NON_IMAGE | EXR_FLAG_MULTIPART)) {
        freeimg_log_msg(FREEIMG_FIF_EXR, FREEIMG_LOG_ERROR,
                        "EXR: deep/multipart files are not supported");
        return 0;
    }
    hdr->is_tiled = (ver & EXR_FLAG_TILED) ? 1 : 0;

    for (;;) {
        char attr_name[EXR_MAX_NAME];
        char attr_type[EXR_MAX_NAME];
        fi_u8 sz_buf[4];
        fi_u32 attr_size;

        if (!exr_read_cstr(io, handle, attr_name, sizeof(attr_name))) return 0;
        if (attr_name[0] == '\0') break; /* End of header */

        if (!exr_read_cstr(io, handle, attr_type, sizeof(attr_type))) return 0;
        if (!exr_read_exact(io, handle, sz_buf, 4)) return 0;
        attr_size = fi_read_le32(sz_buf);

        if (strcmp(attr_name, "channels") == 0 && strcmp(attr_type, "chlist") == 0) {
            long start = io->tell_proc(handle);
            long end_pos = start + (long)attr_size;
            hdr->num_channels = 0;
            while (io->tell_proc(handle) < end_pos) {
                char cname[EXR_MAX_NAME];
                fi_u8 cinfo[16];
                if (!exr_read_cstr(io, handle, cname, sizeof(cname))) return 0;
                if (cname[0] == '\0') break;
                if (!exr_read_exact(io, handle, cinfo, 16)) return 0;
                if (hdr->num_channels < EXR_MAX_CHANNELS) {
                    exr_channel *ch = &hdr->channels[hdr->num_channels++];
                    fi_strlcpy(ch->name, cname, sizeof(ch->name));
                    ch->pixel_type = (int)fi_read_le32(cinfo + 0);
                    ch->p_linear   = cinfo[4];
                    ch->x_sampling = (int)fi_read_le32(cinfo + 8);
                    ch->y_sampling = (int)fi_read_le32(cinfo + 12);
                    if (ch->x_sampling <= 0) ch->x_sampling = 1;
                    if (ch->y_sampling <= 0) ch->y_sampling = 1;
                }
            }
            io->seek_proc(handle, end_pos, SEEK_SET);
        } else if (strcmp(attr_name, "compression") == 0 && attr_size == 1) {
            fi_u8 b;
            if (!exr_read_exact(io, handle, &b, 1)) return 0;
            hdr->compression = (int)b;
        } else if (strcmp(attr_name, "dataWindow") == 0 && attr_size == 16) {
            fi_u8 b[16];
            if (!exr_read_exact(io, handle, b, 16)) return 0;
            hdr->data_xmin = (fi_i32)fi_read_le32(b + 0);
            hdr->data_ymin = (fi_i32)fi_read_le32(b + 4);
            hdr->data_xmax = (fi_i32)fi_read_le32(b + 8);
            hdr->data_ymax = (fi_i32)fi_read_le32(b + 12);
        } else if (strcmp(attr_name, "displayWindow") == 0 && attr_size == 16) {
            fi_u8 b[16];
            if (!exr_read_exact(io, handle, b, 16)) return 0;
            hdr->disp_xmin = (fi_i32)fi_read_le32(b + 0);
            hdr->disp_ymin = (fi_i32)fi_read_le32(b + 4);
            hdr->disp_xmax = (fi_i32)fi_read_le32(b + 8);
            hdr->disp_ymax = (fi_i32)fi_read_le32(b + 12);
        } else if (strcmp(attr_name, "lineOrder") == 0 && attr_size == 1) {
            fi_u8 b;
            if (!exr_read_exact(io, handle, &b, 1)) return 0;
            hdr->line_order = (int)b;
        } else if (strcmp(attr_name, "pixelAspectRatio") == 0 && attr_size == 4) {
            fi_u8 b[4];
            if (!exr_read_exact(io, handle, b, 4)) return 0;
            hdr->pixel_aspect = exr_u32_to_float(fi_read_le32(b));
        } else if (strcmp(attr_name, "tiles") == 0 && attr_size == 9) {
            fi_u8 b[9];
            if (!exr_read_exact(io, handle, b, 9)) return 0;
            hdr->tile_x_size = fi_read_le32(b + 0);
            hdr->tile_y_size = fi_read_le32(b + 4);
            hdr->tile_mode   = b[8];
            hdr->is_tiled    = 1;
        } else {
            if (io->seek_proc(handle, (long)attr_size, SEEK_CUR) != 0) return 0;
        }
    }

    hdr->width  = (int)(hdr->data_xmax - hdr->data_xmin + 1);
    hdr->height = (int)(hdr->data_ymax - hdr->data_ymin + 1);

    if (hdr->width <= 0 || hdr->height <= 0 || hdr->num_channels <= 0) return 0;
    if (hdr->width > 65536 || hdr->height > 65536) return 0;
    return 1;
}

static size_t exr_chunk_raw_size(const exr_header *hdr, int chunk_w, int y_start, int n_lines) {
    size_t total = 0;
    int y, c;
    for (y = 0; y < n_lines; y++) {
        int abs_y = y_start + y;
        for (c = 0; c < hdr->num_channels; c++) {
            const exr_channel *ch = &hdr->channels[c];
            if ((abs_y % ch->y_sampling) == 0) {
                total += (size_t)(chunk_w / ch->x_sampling) * exr_pt_size(ch->pixel_type);
            }
        }
    }
    return total;
}

static int exr_decompress_chunk(const exr_header *hdr, int chunk_w, int y_start, int n_lines,
                                const fi_u8 *packed, size_t packed_size,
                                fi_u8 *raw, size_t raw_size) {
    if (packed_size == raw_size) {
        memcpy(raw, packed, raw_size);
        return 1;
    }

    switch (hdr->compression) {
        case EXR_COMP_NONE:
            if (packed_size != raw_size) return 0;
            memcpy(raw, packed, raw_size);
            return 1;

        case EXR_COMP_RLE: {
            fi_u8 *tmp = (fi_u8 *)g_freeimg_alloc.malloc_fn(raw_size);
            int ok;
            if (!tmp) return 0;
            ok = exr_rle_decompress(packed, packed_size, tmp, raw_size);
            if (ok) exr_unpredict_and_unreorder(tmp, raw, raw_size);
            g_freeimg_alloc.free_fn(tmp);
            return ok;
        }

        case EXR_COMP_ZIPS:
        case EXR_COMP_ZIP: {
            fi_u8 *tmp = (fi_u8 *)g_freeimg_alloc.malloc_fn(raw_size);
            fi_u32 ulen;
            if (!tmp) return 0;
            ulen = freeimg_zlib_uncompress(tmp, (fi_u32)raw_size, packed, (fi_u32)packed_size);
            if ((size_t)ulen != raw_size) {
                g_freeimg_alloc.free_fn(tmp);
                return 0;
            }
            exr_unpredict_and_unreorder(tmp, raw, raw_size);
            g_freeimg_alloc.free_fn(tmp);
            return 1;
        }

        case EXR_COMP_PXR24:
            return exr_pxr24_decompress(hdr, chunk_w, y_start, n_lines,
                                        packed, packed_size, raw, raw_size);

        case EXR_COMP_B44:
        case EXR_COMP_B44A:
            return exr_b44_decompress(hdr, chunk_w, y_start, n_lines,
                                      packed, packed_size, raw);

        case EXR_COMP_PIZ:
            return exr_piz_decompress(hdr, chunk_w, y_start, n_lines,
                                      packed, packed_size, raw, raw_size);

        default:
            return 0;
    }
}

static size_t exr_compress_chunk(const exr_header *hdr, int chunk_w, int y_start, int n_lines,
                                 const fi_u8 *raw, size_t raw_size,
                                 fi_u8 *out, size_t out_cap) {
    size_t packed = 0;

    switch (hdr->compression) {
        case EXR_COMP_NONE:
            if (raw_size > out_cap) return 0;
            memcpy(out, raw, raw_size);
            return raw_size;

        case EXR_COMP_RLE: {
            fi_u8 *tmp = (fi_u8 *)g_freeimg_alloc.malloc_fn(raw_size);
            if (!tmp) return 0;
            exr_reorder_and_predict(raw, tmp, raw_size);
            packed = exr_rle_compress(tmp, raw_size, out, out_cap);
            g_freeimg_alloc.free_fn(tmp);
            break;
        }

        case EXR_COMP_ZIPS:
        case EXR_COMP_ZIP: {
            fi_u8 *tmp = (fi_u8 *)g_freeimg_alloc.malloc_fn(raw_size);
            if (!tmp) return 0;
            exr_reorder_and_predict(raw, tmp, raw_size);
            packed = (size_t)freeimg_zlib_compress(out, (fi_u32)out_cap, tmp, (fi_u32)raw_size);
            g_freeimg_alloc.free_fn(tmp);
            break;
        }

        case EXR_COMP_PXR24:
            packed = exr_pxr24_compress(hdr, chunk_w, y_start, n_lines,
                                        raw, raw_size, out, out_cap);
            break;

        case EXR_COMP_B44:
            packed = exr_b44_compress(hdr, chunk_w, y_start, n_lines, raw, out, out_cap, 0);
            break;

        case EXR_COMP_B44A:
            packed = exr_b44_compress(hdr, chunk_w, y_start, n_lines, raw, out, out_cap, 1);
            break;

        case EXR_COMP_PIZ:
            packed = exr_piz_compress(hdr, chunk_w, y_start, n_lines,
                                      raw, raw_size, out, out_cap);
            break;

        default:
            return 0;
    }

    /* OpenEXR rule: store uncompressed if compression did not shrink data */
    if (packed == 0 || packed >= raw_size) {
        if (raw_size > out_cap) return 0;
        memcpy(out, raw, raw_size);
        return raw_size;
    }
    return packed;
}

/* =========================================================================
 * Decode Helpers & Parallel Scanline Worker
 * ========================================================================= */

typedef struct exr_channel_map {
    int idx_r;
    int idx_g;
    int idx_b;
    int idx_a;
    int idx_y;
    int idx_ry;
    int idx_by;
    freeimg_type out_type;
    int is_yc;
} exr_channel_map;

static int exr_find_channel(const exr_header *hdr, const char *name) {
    int i;
    for (i = 0; i < hdr->num_channels; i++) {
        if (strcmp(hdr->channels[i].name, name) == 0) return i;
    }
    return -1;
}

static void exr_map_channels(const exr_header *hdr, exr_channel_map *cm) {
    cm->idx_r  = exr_find_channel(hdr, "R");
    cm->idx_g  = exr_find_channel(hdr, "G");
    cm->idx_b  = exr_find_channel(hdr, "B");
    cm->idx_a  = exr_find_channel(hdr, "A");
    cm->idx_y  = exr_find_channel(hdr, "Y");
    cm->idx_ry = exr_find_channel(hdr, "RY");
    cm->idx_by = exr_find_channel(hdr, "BY");
    cm->is_yc  = 0;

    if (cm->idx_r >= 0 && cm->idx_g >= 0 && cm->idx_b >= 0) {
        cm->out_type = (cm->idx_a >= 0) ? FREEIMG_TYPE_RGBAF : FREEIMG_TYPE_RGBF;
    } else if (cm->idx_y >= 0 && cm->idx_ry >= 0 && cm->idx_by >= 0) {
        cm->is_yc = 1;
        cm->out_type = (cm->idx_a >= 0) ? FREEIMG_TYPE_RGBAF : FREEIMG_TYPE_RGBF;
    } else if (cm->idx_y >= 0) {
        cm->out_type = (hdr->channels[cm->idx_y].pixel_type == EXR_PT_UINT)
                       ? FREEIMG_TYPE_UINT32 : FREEIMG_TYPE_FLOAT;
    } else if (hdr->num_channels == 1) {
        cm->idx_y = 0;
        cm->out_type = (hdr->channels[0].pixel_type == EXR_PT_UINT)
                       ? FREEIMG_TYPE_UINT32 : FREEIMG_TYPE_FLOAT;
    } else {
        /* Fallback: map first 3/4 channels to RGB/RGBA */
        cm->idx_r = 0;
        cm->idx_g = (hdr->num_channels > 1) ? 1 : 0;
        cm->idx_b = (hdr->num_channels > 2) ? 2 : 0;
        cm->idx_a = (hdr->num_channels > 3) ? 3 : -1;
        cm->out_type = (cm->idx_a >= 0) ? FREEIMG_TYPE_RGBAF : FREEIMG_TYPE_RGBF;
    }
}

static float exr_read_sample_float(const fi_u8 *ptr, int pt) {
    if (pt == EXR_PT_HALF) {
        return freeimg_half_to_float(fi_read_le16(ptr));
    } else if (pt == EXR_PT_FLOAT) {
        return exr_u32_to_float(fi_read_le32(ptr));
    } else {
        return (float)fi_read_le32(ptr);
    }
}

static void exr_scatter_chunk_to_dib(const exr_header *hdr, const exr_channel_map *cm,
                                     freeimg_bitmap *dib,
                                     int x0, int y0, int cw, int ch_h,
                                     const fi_u8 *raw) {
    /* Maintain last seen chroma rows for ySampling==2 (RY/BY) */
    const fi_u8 *last_ry = NULL;
    const fi_u8 *last_by = NULL;
    const fi_u8 *src = raw;
    int ry, c, x;

    for (ry = 0; ry < ch_h; ry++) {
        int img_y = y0 + ry;
        int abs_y = (int)hdr->data_ymin + img_y;
        const fi_u8 *ch_ptrs[EXR_MAX_CHANNELS];
        int dib_row = hdr->height - 1 - img_y;

        for (c = 0; c < hdr->num_channels; c++) {
            const exr_channel *ch = &hdr->channels[c];
            if ((abs_y % ch->y_sampling) == 0) {
                ch_ptrs[c] = src;
                src += (size_t)(cw / ch->x_sampling) * exr_pt_size(ch->pixel_type);
            } else {
                ch_ptrs[c] = NULL;
            }
        }
        if (cm->idx_ry >= 0 && ch_ptrs[cm->idx_ry]) last_ry = ch_ptrs[cm->idx_ry];
        if (cm->idx_by >= 0 && ch_ptrs[cm->idx_by]) last_by = ch_ptrs[cm->idx_by];

        if (img_y < 0 || img_y >= hdr->height) continue;

        if (cm->out_type == FREEIMG_TYPE_RGBF || cm->out_type == FREEIMG_TYPE_RGBAF) {
            int has_a = (cm->out_type == FREEIMG_TYPE_RGBAF);
            float *dst = (float *)freeimg_get_scanline(dib, (unsigned)dib_row);
            int stride = has_a ? 4 : 3;
            dst += (size_t)x0 * (size_t)stride;

            if (cm->is_yc) {
                const exr_channel *cy  = &hdr->channels[cm->idx_y];
                const exr_channel *cry = &hdr->channels[cm->idx_ry];
                const exr_channel *cby = &hdr->channels[cm->idx_by];
                const fi_u8 *py  = ch_ptrs[cm->idx_y];
                const fi_u8 *pry = ch_ptrs[cm->idx_ry] ? ch_ptrs[cm->idx_ry] : last_ry;
                const fi_u8 *pby = ch_ptrs[cm->idx_by] ? ch_ptrs[cm->idx_by] : last_by;
                const fi_u8 *pa  = (has_a && cm->idx_a >= 0) ? ch_ptrs[cm->idx_a] : NULL;
                /* Rec.709 luminance weights */
                const float yw_r = 0.2126f, yw_g = 0.7152f, yw_b = 0.0722f;

                for (x = 0; x < cw; x++) {
                    float Y  = py ? exr_read_sample_float(py + (size_t)x * exr_pt_size(cy->pixel_type), cy->pixel_type) : 0.0f;
                    int   cx_ry = x / cry->x_sampling;
                    int   cx_by = x / cby->x_sampling;
                    float RY = pry ? exr_read_sample_float(pry + (size_t)cx_ry * exr_pt_size(cry->pixel_type), cry->pixel_type) : 0.0f;
                    float BY = pby ? exr_read_sample_float(pby + (size_t)cx_by * exr_pt_size(cby->pixel_type), cby->pixel_type) : 0.0f;
                    float R = (RY + 1.0f) * Y;
                    float B = (BY + 1.0f) * Y;
                    float G = (Y - R * yw_r - B * yw_b) / yw_g;
                    dst[0] = R; dst[1] = G; dst[2] = B;
                    if (has_a) {
                        const exr_channel *ca = &hdr->channels[cm->idx_a];
                        dst[3] = pa ? exr_read_sample_float(pa + (size_t)x * exr_pt_size(ca->pixel_type), ca->pixel_type) : 1.0f;
                    }
                    dst += stride;
                }
            } else {
                const exr_channel *cr = &hdr->channels[cm->idx_r];
                const exr_channel *cg = &hdr->channels[cm->idx_g];
                const exr_channel *cb = &hdr->channels[cm->idx_b];
                const fi_u8 *pr = ch_ptrs[cm->idx_r];
                const fi_u8 *pg = ch_ptrs[cm->idx_g];
                const fi_u8 *pb = ch_ptrs[cm->idx_b];
                const fi_u8 *pa = (has_a && cm->idx_a >= 0) ? ch_ptrs[cm->idx_a] : NULL;
                size_t sr = exr_pt_size(cr->pixel_type);
                size_t sg = exr_pt_size(cg->pixel_type);
                size_t sb = exr_pt_size(cb->pixel_type);
                size_t sa = (has_a && cm->idx_a >= 0) ? exr_pt_size(hdr->channels[cm->idx_a].pixel_type) : 0;

                for (x = 0; x < cw; x++) {
                    dst[0] = pr ? exr_read_sample_float(pr + (size_t)x * sr, cr->pixel_type) : 0.0f;
                    dst[1] = pg ? exr_read_sample_float(pg + (size_t)x * sg, cg->pixel_type) : 0.0f;
                    dst[2] = pb ? exr_read_sample_float(pb + (size_t)x * sb, cb->pixel_type) : 0.0f;
                    if (has_a) {
                        dst[3] = pa ? exr_read_sample_float(pa + (size_t)x * sa, hdr->channels[cm->idx_a].pixel_type) : 1.0f;
                    }
                    dst += stride;
                }
            }
        } else if (cm->out_type == FREEIMG_TYPE_FLOAT) {
            const exr_channel *cy = &hdr->channels[cm->idx_y];
            const fi_u8 *py = ch_ptrs[cm->idx_y];
            size_t sy = exr_pt_size(cy->pixel_type);
            float *dst = (float *)freeimg_get_scanline(dib, (unsigned)dib_row) + x0;
            for (x = 0; x < cw; x++) {
                dst[x] = py ? exr_read_sample_float(py + (size_t)x * sy, cy->pixel_type) : 0.0f;
            }
        } else if (cm->out_type == FREEIMG_TYPE_UINT32) {
            const fi_u8 *py = ch_ptrs[cm->idx_y];
            fi_u32 *dst = (fi_u32 *)freeimg_get_scanline(dib, (unsigned)dib_row) + x0;
            for (x = 0; x < cw; x++) {
                dst[x] = py ? fi_read_le32(py + (size_t)x * 4) : 0UL;
            }
        }
    }
}

typedef struct exr_scan_chunk {
    fi_i32  y;
    fi_u32  packed_size;
    fi_u8  *packed_data;
} exr_scan_chunk;

typedef struct exr_decode_ctx {
    const exr_header      *hdr;
    const exr_channel_map *cm;
    freeimg_bitmap        *dib;
    exr_scan_chunk        *chunks;
    int                    lpc;
    int                    failed;
} exr_decode_ctx;

static void exr_decode_range(size_t start, size_t end, void *user_ctx) {
    exr_decode_ctx *ctx = (exr_decode_ctx *)user_ctx;
    size_t i;

    for (i = start; i < end; i++) {
        exr_scan_chunk *ck = &ctx->chunks[i];
        int y0 = (int)(ck->y - ctx->hdr->data_ymin);
        int n_lines = ctx->lpc;
        size_t raw_size;
        fi_u8 *raw;

        if (y0 < 0 || y0 >= ctx->hdr->height) continue;
        if (y0 + n_lines > ctx->hdr->height) n_lines = ctx->hdr->height - y0;

        raw_size = exr_chunk_raw_size(ctx->hdr, ctx->hdr->width, (int)ck->y, n_lines);
        raw = (fi_u8 *)g_freeimg_alloc.malloc_fn(raw_size > 0 ? raw_size : 1);
        if (!raw) { ctx->failed = 1; return; }

        if (!exr_decompress_chunk(ctx->hdr, ctx->hdr->width, (int)ck->y, n_lines,
                                  ck->packed_data, ck->packed_size, raw, raw_size)) {
            g_freeimg_alloc.free_fn(raw);
            ctx->failed = 1;
            return;
        }

        exr_scatter_chunk_to_dib(ctx->hdr, ctx->cm, ctx->dib,
                                 0, y0, ctx->hdr->width, n_lines, raw);
        g_freeimg_alloc.free_fn(raw);
    }
}

freeimg_bitmap *fi_exr_decode_stream(const freeimg_io *io, freeimg_handle handle, int flags) {
    exr_header hdr;
    exr_channel_map cm;
    freeimg_bitmap *dib;
    int header_only = (flags & FREEIMG_LOAD_NOPIXELS) != 0;
    long base_pos;

    if (!io || !handle) return NULL;
    base_pos = io->tell_proc(handle);
    if (!exr_read_header(io, handle, &hdr)) return NULL;
    exr_map_channels(&hdr, &cm);

    dib = freeimg_allocate_header_t(header_only, cm.out_type, hdr.width, hdr.height, 0, 0, 0, 0);
    if (!dib) return NULL;
    if (header_only) return dib;

    if (!hdr.is_tiled) {
        int lpc = exr_lines_per_chunk(hdr.compression);
        int num_chunks = (hdr.height + lpc - 1) / lpc;
        fi_u64 *offsets = (fi_u64 *)g_freeimg_alloc.malloc_fn((size_t)num_chunks * sizeof(fi_u64));
        exr_scan_chunk *chunks = (exr_scan_chunk *)g_freeimg_alloc.calloc_fn((size_t)num_chunks, sizeof(exr_scan_chunk));
        int i, ok = 1;

        if (!offsets || !chunks) {
            g_freeimg_alloc.free_fn(offsets);
            g_freeimg_alloc.free_fn(chunks);
            freeimg_unload(dib);
            return NULL;
        }

        for (i = 0; i < num_chunks; i++) {
            fi_u8 b[8];
            if (!exr_read_exact(io, handle, b, 8)) { ok = 0; break; }
            offsets[i] = exr_read_le64(b);
        }

        /* Read all compressed chunks sequentially from I/O stream */
        for (i = 0; i < num_chunks && ok; i++) {
            fi_u8 ch_hdr[8];
            if (io->seek_proc(handle, base_pos + (long)offsets[i], SEEK_SET) != 0 ||
                !exr_read_exact(io, handle, ch_hdr, 8)) {
                ok = 0;
                break;
            }
            chunks[i].y           = (fi_i32)fi_read_le32(ch_hdr + 0);
            chunks[i].packed_size = fi_read_le32(ch_hdr + 4);
            chunks[i].packed_data = (fi_u8 *)g_freeimg_alloc.malloc_fn(
                chunks[i].packed_size > 0 ? chunks[i].packed_size : 1);
            if (!chunks[i].packed_data ||
                !exr_read_exact(io, handle, chunks[i].packed_data, chunks[i].packed_size)) {
                ok = 0;
                break;
            }
        }

        if (ok) {
            exr_decode_ctx ctx;
            ctx.hdr    = &hdr;
            ctx.cm     = &cm;
            ctx.dib    = dib;
            ctx.chunks = chunks;
            ctx.lpc    = lpc;
            ctx.failed = 0;

            freeimg_threadpool_parallel_for(freeimg_get_threadpool(),
                                            (size_t)num_chunks, 2,
                                            exr_decode_range, &ctx);
            if (ctx.failed) ok = 0;
        }

        for (i = 0; i < num_chunks; i++) {
            if (chunks[i].packed_data) g_freeimg_alloc.free_fn(chunks[i].packed_data);
        }
        g_freeimg_alloc.free_fn(chunks);
        g_freeimg_alloc.free_fn(offsets);

        if (!ok) {
            freeimg_unload(dib);
            return NULL;
        }
    } else {
        /* Tiled OpenEXR reader (reads level 0 tiles) */
        int tx_cnt, ty_cnt, total_l0, i, ok = 1;
        fi_u64 *offsets;

        if (hdr.tile_x_size == 0 || hdr.tile_y_size == 0) {
            freeimg_unload(dib);
            return NULL;
        }
        tx_cnt = (hdr.width  + (int)hdr.tile_x_size - 1) / (int)hdr.tile_x_size;
        ty_cnt = (hdr.height + (int)hdr.tile_y_size - 1) / (int)hdr.tile_y_size;
        total_l0 = tx_cnt * ty_cnt;

        offsets = (fi_u64 *)g_freeimg_alloc.malloc_fn((size_t)total_l0 * sizeof(fi_u64));
        if (!offsets) { freeimg_unload(dib); return NULL; }

        for (i = 0; i < total_l0; i++) {
            fi_u8 b[8];
            if (!exr_read_exact(io, handle, b, 8)) { ok = 0; break; }
            offsets[i] = exr_read_le64(b);
        }

        for (i = 0; i < total_l0 && ok; i++) {
            fi_u8 th[20];
            fi_i32 tx, ty, lx, ly;
            fi_u32 psize;
            int x0, y0, cw, ch_h;
            size_t raw_size;
            fi_u8 *packed, *raw;

            if (io->seek_proc(handle, base_pos + (long)offsets[i], SEEK_SET) != 0 ||
                !exr_read_exact(io, handle, th, 20)) {
                ok = 0;
                break;
            }
            tx    = (fi_i32)fi_read_le32(th + 0);
            ty    = (fi_i32)fi_read_le32(th + 4);
            lx    = (fi_i32)fi_read_le32(th + 8);
            ly    = (fi_i32)fi_read_le32(th + 12);
            psize = fi_read_le32(th + 16);

            if (lx != 0 || ly != 0) continue;

            x0 = (int)(tx * (fi_i32)hdr.tile_x_size);
            y0 = (int)(ty * (fi_i32)hdr.tile_y_size);
            cw = (int)hdr.tile_x_size;
            ch_h = (int)hdr.tile_y_size;
            if (x0 + cw > hdr.width)  cw = hdr.width - x0;
            if (y0 + ch_h > hdr.height) ch_h = hdr.height - y0;
            if (cw <= 0 || ch_h <= 0) continue;

            raw_size = exr_chunk_raw_size(&hdr, cw, (int)hdr.data_ymin + y0, ch_h);
            packed = (fi_u8 *)g_freeimg_alloc.malloc_fn(psize > 0 ? psize : 1);
            raw    = (fi_u8 *)g_freeimg_alloc.malloc_fn(raw_size > 0 ? raw_size : 1);
            if (!packed || !raw || !exr_read_exact(io, handle, packed, psize) ||
                !exr_decompress_chunk(&hdr, cw, (int)hdr.data_ymin + y0, ch_h,
                                      packed, psize, raw, raw_size)) {
                ok = 0;
            } else {
                exr_scatter_chunk_to_dib(&hdr, &cm, dib, x0, y0, cw, ch_h, raw);
            }
            g_freeimg_alloc.free_fn(packed);
            g_freeimg_alloc.free_fn(raw);
        }

        g_freeimg_alloc.free_fn(offsets);
        if (!ok) {
            freeimg_unload(dib);
            return NULL;
        }
    }

    return dib;
}

/* =========================================================================
 * OpenEXR Scanline Writer (Parallelized Chunk Compression)
 * ========================================================================= */

typedef struct exr_encode_ctx {
    const exr_header *hdr;
    freeimg_bitmap   *dib;
    freeimg_type      src_type;
    int               use_lc;
    int               lpc;
    exr_scan_chunk   *chunks;
    int               failed;
} exr_encode_ctx;

static void exr_encode_range(size_t start, size_t end, void *user_ctx) {
    exr_encode_ctx *ctx = (exr_encode_ctx *)user_ctx;
    const exr_header *hdr = ctx->hdr;
    size_t i;

    for (i = start; i < end; i++) {
        int y0 = (int)i * ctx->lpc;
        int n_lines = ctx->lpc;
        size_t raw_size, out_cap, packed_size;
        fi_u8 *raw, *out, *dst;
        int ry, c, x;

        if (y0 + n_lines > hdr->height) n_lines = hdr->height - y0;
        raw_size = exr_chunk_raw_size(hdr, hdr->width, y0, n_lines);
        out_cap  = raw_size + (raw_size >> 2) + 65536;

        raw = (fi_u8 *)g_freeimg_alloc.malloc_fn(raw_size > 0 ? raw_size : 1);
        out = (fi_u8 *)g_freeimg_alloc.malloc_fn(out_cap);
        if (!raw || !out) {
            g_freeimg_alloc.free_fn(raw);
            g_freeimg_alloc.free_fn(out);
            ctx->failed = 1;
            return;
        }

        dst = raw;
        for (ry = 0; ry < n_lines; ry++) {
            int img_y = y0 + ry;
            int dib_row = hdr->height - 1 - img_y;
            const fi_u8 *scan = freeimg_get_scanline(ctx->dib, (unsigned)dib_row);

            for (c = 0; c < hdr->num_channels; c++) {
                const exr_channel *ch = &hdr->channels[c];
                if ((img_y % ch->y_sampling) != 0) continue;

                if (ctx->use_lc && (strcmp(ch->name, "Y") == 0 ||
                                    strcmp(ch->name, "RY") == 0 ||
                                    strcmp(ch->name, "BY") == 0)) {
                    const float *fsrc = (const float *)scan;
                    int stride = (ctx->src_type == FREEIMG_TYPE_RGBAF) ? 4 : 3;
                    const float yw_r = 0.2126f, yw_g = 0.7152f, yw_b = 0.0722f;
                    int nx = hdr->width / ch->x_sampling;
                    for (x = 0; x < nx; x++) {
                        int sx = x * ch->x_sampling;
                        float r = fsrc[sx * stride + 0];
                        float g = fsrc[sx * stride + 1];
                        float b = fsrc[sx * stride + 2];
                        float Y = r * yw_r + g * yw_g + b * yw_b;
                        float val;
                        if (ch->name[0] == 'Y') {
                            val = Y;
                        } else if (ch->name[0] == 'R') {
                            val = (Y > 1e-6f) ? ((r - Y) / Y) : 0.0f;
                        } else {
                            val = (Y > 1e-6f) ? ((b - Y) / Y) : 0.0f;
                        }
                        if (ch->pixel_type == EXR_PT_HALF) {
                            fi_write_le16(dst, freeimg_float_to_half(val));
                            dst += 2;
                        } else {
                            fi_write_le32(dst, exr_float_to_u32(val));
                            dst += 4;
                        }
                    }
                } else if (ctx->src_type == FREEIMG_TYPE_UINT32) {
                    const fi_u32 *usrc = (const fi_u32 *)scan;
                    for (x = 0; x < hdr->width; x++) {
                        fi_write_le32(dst, usrc[x]);
                        dst += 4;
                    }
                } else {
                    const float *fsrc = (const float *)scan;
                    int stride = 1;
                    int comp_idx = 0;
                    if (ctx->src_type == FREEIMG_TYPE_RGBF) stride = 3;
                    else if (ctx->src_type == FREEIMG_TYPE_RGBAF) stride = 4;

                    if (strcmp(ch->name, "R") == 0) comp_idx = 0;
                    else if (strcmp(ch->name, "G") == 0) comp_idx = 1;
                    else if (strcmp(ch->name, "B") == 0) comp_idx = 2;
                    else if (strcmp(ch->name, "A") == 0) comp_idx = 3;
                    else comp_idx = 0;

                    if (ch->pixel_type == EXR_PT_HALF) {
                        for (x = 0; x < hdr->width; x++) {
                            fi_write_le16(dst, freeimg_float_to_half(fsrc[x * stride + comp_idx]));
                            dst += 2;
                        }
                    } else {
                        for (x = 0; x < hdr->width; x++) {
                            fi_write_le32(dst, exr_float_to_u32(fsrc[x * stride + comp_idx]));
                            dst += 4;
                        }
                    }
                }
            }
        }

        packed_size = exr_compress_chunk(hdr, hdr->width, y0, n_lines, raw, raw_size, out, out_cap);
        g_freeimg_alloc.free_fn(raw);

        if (packed_size == 0) {
            g_freeimg_alloc.free_fn(out);
            ctx->failed = 1;
            return;
        }

        ctx->chunks[i].y           = (fi_i32)y0;
        ctx->chunks[i].packed_size = (fi_u32)packed_size;
        ctx->chunks[i].packed_data = out;
    }
}

static int exr_write_attr(const freeimg_io *io, freeimg_handle h,
                          const char *name, const char *type,
                          const void *val, fi_u32 size) {
    fi_u8 sb[4];
    fi_write_le32(sb, size);
    if (!exr_write_cstr(io, h, name)) return 0;
    if (!exr_write_cstr(io, h, type)) return 0;
    if (!exr_write_exact(io, h, sb, 4)) return 0;
    return exr_write_exact(io, h, val, size);
}

int fi_exr_encode_stream(const freeimg_io *io, freeimg_bitmap *dib,
                         freeimg_handle handle, int flags) {
    exr_header hdr;
    freeimg_type img_type;
    int width, height;
    int pt, use_lc = 0;
    int lpc, num_chunks, i, ok = 1;
    long base_pos, off_table_pos;
    exr_scan_chunk *chunks;
    fi_u64 *offsets;

    if (!io || !dib || !handle) return 0;
    img_type = freeimg_get_image_type(dib);
    width  = (int)freeimg_get_width(dib);
    height = (int)freeimg_get_height(dib);

    if (img_type != FREEIMG_TYPE_FLOAT &&
        img_type != FREEIMG_TYPE_RGBF &&
        img_type != FREEIMG_TYPE_RGBAF &&
        img_type != FREEIMG_TYPE_UINT32) {
        freeimg_log_msg(FREEIMG_FIF_EXR, FREEIMG_LOG_ERROR,
                        "EXR: unsupported image type for saving (use FLOAT, RGBF, RGBAF, or UINT32)");
        return 0;
    }

    memset(&hdr, 0, sizeof(hdr));
    hdr.width  = width;
    hdr.height = height;
    hdr.data_xmax = (fi_i32)(width - 1);
    hdr.data_ymax = (fi_i32)(height - 1);
    hdr.disp_xmax = hdr.data_xmax;
    hdr.disp_ymax = hdr.data_ymax;
    hdr.pixel_aspect = 1.0f;

    /* Select compression */
    if (flags & FREEIMG_EXR_NONE)       hdr.compression = EXR_COMP_NONE;
    else if (flags & FREEIMG_EXR_ZIP)   hdr.compression = EXR_COMP_ZIP;
    else if (flags & FREEIMG_EXR_PIZ)   hdr.compression = EXR_COMP_PIZ;
    else if (flags & FREEIMG_EXR_PXR24) hdr.compression = EXR_COMP_PXR24;
    else if (flags & FREEIMG_EXR_B44)   hdr.compression = EXR_COMP_B44;
    else                                hdr.compression = EXR_COMP_PIZ; /* FreeImage default */

    pt = (flags & FREEIMG_EXR_FLOAT) ? EXR_PT_FLOAT : EXR_PT_HALF;
    if (hdr.compression == EXR_COMP_B44 || hdr.compression == EXR_COMP_B44A) {
        pt = EXR_PT_HALF;
    }
    if ((flags & FREEIMG_EXR_LC) &&
        (img_type == FREEIMG_TYPE_RGBF || img_type == FREEIMG_TYPE_RGBAF) &&
        (width & 1) == 0 && (height & 1) == 0) {
        use_lc = 1;
        pt = EXR_PT_HALF;
    }

    /* Populate channels in strict alphabetical order required by OpenEXR */
    if (img_type == FREEIMG_TYPE_UINT32) {
        hdr.num_channels = 1;
        fi_strlcpy(hdr.channels[0].name, "Y", EXR_MAX_NAME);
        hdr.channels[0].pixel_type = EXR_PT_UINT;
        hdr.channels[0].x_sampling = 1;
        hdr.channels[0].y_sampling = 1;
    } else if (img_type == FREEIMG_TYPE_FLOAT) {
        hdr.num_channels = 1;
        fi_strlcpy(hdr.channels[0].name, "Y", EXR_MAX_NAME);
        hdr.channels[0].pixel_type = pt;
        hdr.channels[0].x_sampling = 1;
        hdr.channels[0].y_sampling = 1;
    } else if (use_lc) {
        int idx = 0;
        if (img_type == FREEIMG_TYPE_RGBAF) {
            fi_strlcpy(hdr.channels[idx].name, "A", EXR_MAX_NAME);
            hdr.channels[idx].pixel_type = pt;
            hdr.channels[idx].x_sampling = 1;
            hdr.channels[idx].y_sampling = 1;
            idx++;
        }
        fi_strlcpy(hdr.channels[idx].name, "BY", EXR_MAX_NAME);
        hdr.channels[idx].pixel_type = pt;
        hdr.channels[idx].x_sampling = 2;
        hdr.channels[idx].y_sampling = 2;
        idx++;
        fi_strlcpy(hdr.channels[idx].name, "RY", EXR_MAX_NAME);
        hdr.channels[idx].pixel_type = pt;
        hdr.channels[idx].x_sampling = 2;
        hdr.channels[idx].y_sampling = 2;
        idx++;
        fi_strlcpy(hdr.channels[idx].name, "Y", EXR_MAX_NAME);
        hdr.channels[idx].pixel_type = pt;
        hdr.channels[idx].x_sampling = 1;
        hdr.channels[idx].y_sampling = 1;
        idx++;
        hdr.num_channels = idx;
    } else {
        int idx = 0;
        if (img_type == FREEIMG_TYPE_RGBAF) {
            fi_strlcpy(hdr.channels[idx].name, "A", EXR_MAX_NAME);
            hdr.channels[idx].pixel_type = pt;
            hdr.channels[idx].x_sampling = 1;
            hdr.channels[idx].y_sampling = 1;
            idx++;
        }
        fi_strlcpy(hdr.channels[idx].name, "B", EXR_MAX_NAME);
        hdr.channels[idx].pixel_type = pt;
        hdr.channels[idx].x_sampling = 1;
        hdr.channels[idx].y_sampling = 1;
        idx++;
        fi_strlcpy(hdr.channels[idx].name, "G", EXR_MAX_NAME);
        hdr.channels[idx].pixel_type = pt;
        hdr.channels[idx].x_sampling = 1;
        hdr.channels[idx].y_sampling = 1;
        idx++;
        fi_strlcpy(hdr.channels[idx].name, "R", EXR_MAX_NAME);
        hdr.channels[idx].pixel_type = pt;
        hdr.channels[idx].x_sampling = 1;
        hdr.channels[idx].y_sampling = 1;
        idx++;
        hdr.num_channels = idx;
    }

    base_pos = io->tell_proc(handle);

    /* Write magic + version 2 */
    {
        fi_u8 sig[8];
        fi_write_le32(sig + 0, EXR_MAGIC);
        fi_write_le32(sig + 4, 2UL);
        if (!exr_write_exact(io, handle, sig, 8)) return 0;
    }

    /* Write channels attribute */
    {
        fi_u8 chbuf[EXR_MAX_CHANNELS * 32];
        size_t p = 0;
        for (i = 0; i < hdr.num_channels; i++) {
            size_t nlen = strlen(hdr.channels[i].name) + 1;
            memcpy(chbuf + p, hdr.channels[i].name, nlen);
            p += nlen;
            fi_write_le32(chbuf + p + 0, (fi_u32)hdr.channels[i].pixel_type);
            chbuf[p + 4] = hdr.channels[i].p_linear;
            chbuf[p + 5] = 0; chbuf[p + 6] = 0; chbuf[p + 7] = 0;
            fi_write_le32(chbuf + p + 8, (fi_u32)hdr.channels[i].x_sampling);
            fi_write_le32(chbuf + p + 12, (fi_u32)hdr.channels[i].y_sampling);
            p += 16;
        }
        chbuf[p++] = 0;
        if (!exr_write_attr(io, handle, "channels", "chlist", chbuf, (fi_u32)p)) return 0;
    }

    /* Standard required attributes */
    {
        fi_u8 comp_b = (fi_u8)hdr.compression;
        fi_u8 box[16];
        fi_u8 lo = 0;
        fi_u8 par[4];
        fi_u8 swc[8];
        fi_u8 sww[4];
        fi_u8 zero = 0;

        fi_write_le32(box + 0, 0);
        fi_write_le32(box + 4, 0);
        fi_write_le32(box + 8, (fi_u32)(width - 1));
        fi_write_le32(box + 12, (fi_u32)(height - 1));
        fi_write_le32(par, exr_float_to_u32(1.0f));
        memset(swc, 0, 8);
        fi_write_le32(sww, exr_float_to_u32(1.0f));

        if (!exr_write_attr(io, handle, "compression", "compression", &comp_b, 1)) return 0;
        if (!exr_write_attr(io, handle, "dataWindow", "box2i", box, 16)) return 0;
        if (!exr_write_attr(io, handle, "displayWindow", "box2i", box, 16)) return 0;
        if (!exr_write_attr(io, handle, "lineOrder", "lineOrder", &lo, 1)) return 0;
        if (!exr_write_attr(io, handle, "pixelAspectRatio", "float", par, 4)) return 0;
        if (!exr_write_attr(io, handle, "screenWindowCenter", "v2f", swc, 8)) return 0;
        if (!exr_write_attr(io, handle, "screenWindowWidth", "float", sww, 4)) return 0;
        if (!exr_write_exact(io, handle, &zero, 1)) return 0; /* End of header */
    }

    /* Parallel chunk compression */
    lpc = exr_lines_per_chunk(hdr.compression);
    num_chunks = (height + lpc - 1) / lpc;

    chunks  = (exr_scan_chunk *)g_freeimg_alloc.calloc_fn((size_t)num_chunks, sizeof(exr_scan_chunk));
    offsets = (fi_u64 *)g_freeimg_alloc.calloc_fn((size_t)num_chunks, sizeof(fi_u64));
    if (!chunks || !offsets) {
        g_freeimg_alloc.free_fn(chunks);
        g_freeimg_alloc.free_fn(offsets);
        return 0;
    }

    {
        exr_encode_ctx ctx;
        ctx.hdr      = &hdr;
        ctx.dib      = dib;
        ctx.src_type = img_type;
        ctx.use_lc   = use_lc;
        ctx.lpc      = lpc;
        ctx.chunks   = chunks;
        ctx.failed   = 0;

        freeimg_threadpool_parallel_for(freeimg_get_threadpool(),
                                        (size_t)num_chunks, 2,
                                        exr_encode_range, &ctx);
        if (ctx.failed) ok = 0;
    }

    /* Compute chunk file offsets and write offset table + chunks */
    if (ok) {
        fi_u64 cur_off;
        off_table_pos = io->tell_proc(handle);
        cur_off = (fi_u64)(off_table_pos - base_pos) + (fi_u64)num_chunks * (fi_u64)8;

        for (i = 0; i < num_chunks; i++) {
            fi_u8 ob[8];
            offsets[i] = cur_off;
            exr_write_le64(ob, offsets[i]);
            if (!exr_write_exact(io, handle, ob, 8)) { ok = 0; break; }
            cur_off += (fi_u64)8 + (fi_u64)chunks[i].packed_size;
        }

        for (i = 0; i < num_chunks && ok; i++) {
            fi_u8 ch_hdr[8];
            fi_write_le32(ch_hdr + 0, (fi_u32)chunks[i].y);
            fi_write_le32(ch_hdr + 4, chunks[i].packed_size);
            if (!exr_write_exact(io, handle, ch_hdr, 8) ||
                !exr_write_exact(io, handle, chunks[i].packed_data, chunks[i].packed_size)) {
                ok = 0;
                break;
            }
        }
    }

    for (i = 0; i < num_chunks; i++) {
        if (chunks[i].packed_data) g_freeimg_alloc.free_fn(chunks[i].packed_data);
    }
    g_freeimg_alloc.free_fn(chunks);
    g_freeimg_alloc.free_fn(offsets);
    return ok;
}
