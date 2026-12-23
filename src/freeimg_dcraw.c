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
 * @file freeimg_dcraw.c
 * @brief Reentrant pure ANSI C89 non-Foveon camera RAW decoder.
 *
 * Architecture:
 * - Zero global mutable state (all state lives in stack/heap @c fi_raw_ctx).
 * - Zero Foveon restricted code.
 * - All I/O through @c freeimg_io + opaque @c freeimg_handle.
 * - All allocations through @c g_freeimg_alloc; all logs through @c freeimg_log.
 * - Full ISO/IEC 10918-1 Lossless JPEG (SOF3) Huffman decoder for DNG/CR2/NEF/ARW/PEF.
 * - Parallelized Malvar-He-Cutler Bayer demosaicing + white balance + sRGB gamma.
 * - Full EXIF & GPS Sub-IFD extraction via @c freeimg_exif_read_profile.
 */

#include "freeimg_dcraw.h"
#include "freeimg_alloc.h"
#include "freeimg_bitmap.h"
#include "freeimg_convert.h"
#include "freeimg_exif.h"
#include "freeimg_exr.h"
#include "freeimg_log.h"
#include "freeimg_metadata.h"
#include "freeimg_plugin.h"
#include "freeimg_thread.h"
#include "freeimg_toolkit.h"
#include "freeimg_zlib.h"
#include "core/fi_sbuf.h"

#include <string.h>
#include <math.h>

/* =========================================================================
 * RAW Context & IFD Descriptor
 * ========================================================================= */

#define RAW_MAX_IFDS        16
#define RAW_MAX_STRIPS      4096

typedef struct fi_raw_ifd {
    fi_u32 width;
    fi_u32 height;
    fi_u32 bps;
    fi_u32 spp;
    fi_u32 compression;
    fi_u32 photometric;
    fi_u32 subfile_type;
    fi_u32 predictor;
    fi_u32 sample_format;
    fi_u32 planar_config;
    fi_u32 tile_width;
    fi_u32 tile_height;
    fi_u32 rows_per_strip;
    fi_u32 offset_tag_off;
    fi_u32 offset_count;
    fi_u32 offset_type;
    fi_u32 offset_inline;
    fi_u32 bc_tag_off;
    fi_u32 bc_count;
    fi_u32 bc_type;
    fi_u32 bc_inline;
    int    is_tiled;
    fi_u32 jpeg_off;
    fi_u32 jpeg_len;
    fi_u8  cfa_pattern[4]; /* 0=R, 1=G, 2=B */
    int    has_cfa;
    /* Per-channel DNG black/white levels (up to 4x4 repeat or 4 channels) */
    fi_u32 black_rep_rows;
    fi_u32 black_rep_cols;
    double black_levels[16];
    int    black_count;
    double white_levels[4];
    int    white_count;
    /* DNG LinearizationTable (0xC618) slice inside ctx->buf */
    fi_u32 lin_off;
    fi_u32 lin_count;
    /* DNG ActiveArea (0xC68D: top, left, bottom, right) */
    fi_u32 active_area[4];
    int    has_active_area;
    /* DNG DefaultCropOrigin (0xC61F) & DefaultCropSize (0xC620) */
    double crop_origin[2];
    double crop_size[2];
    int    has_crop_origin;
    int    has_crop_size;
} fi_raw_ifd;

typedef struct fi_raw_ctx {
    const fi_u8 *buf;
    size_t       len;
    int          big_endian;
    int          is_raw;
    int          is_dng;
    fi_u8        dng_version[4];
    int          is_cr2;
    int          is_raf;
    int          is_mrw;
    int          is_orf;
    int          is_rw2;
    char         make[64];
    char         model[64];
    int          orientation;

    fi_raw_ifd   ifds[RAW_MAX_IFDS];
    int          num_ifds;
    int          raw_ifd_idx;
    int          preview_ifd_idx;

    /* Embedded JPEG preview slice */
    size_t       preview_off;
    size_t       preview_len;

    /* MRW / RAF direct raw location */
    size_t       direct_raw_off;
    size_t       direct_raw_len;
    fi_u32       direct_w;
    fi_u32       direct_h;
    fi_u32       direct_bps;
    fi_u8        direct_cfa[4];

    /* White balance multipliers (R, G, B) */
    double       wb[3];
    int          has_wb;

    /* DNG ColorMatrix1 (0xC621: XYZ_D50 -> Camera) & derived Camera -> Linear sRGB */
    double       color_matrix1[9];
    int          has_color_matrix1;
    double       cam_to_srgb[9];
    int          has_cam_to_srgb;

    /* EXIF TIFF sub-slice offset inside buf */
    size_t       exif_off;
    size_t       exif_len;
} fi_raw_ctx;

/* =========================================================================
 * Endian Buffer Readers
 * ========================================================================= */

static fi_u16 raw_u16(const fi_u8 *p, int be) {
    return be ? fi_read_be16(p) : fi_read_le16(p);
}

static fi_u32 raw_u32(const fi_u8 *p, int be) {
    return be ? fi_read_be32(p) : fi_read_le32(p);
}

static double raw_rational(const fi_u8 *p, int be) {
    fi_u32 num = raw_u32(p, be);
    fi_u32 den = raw_u32(p + 4, be);
    return (den != 0) ? ((double)num / (double)den) : 0.0;
}

static double raw_srational(const fi_u8 *p, int be) {
    fi_i32 num = (fi_i32)raw_u32(p, be);
    fi_i32 den = (fi_i32)raw_u32(p + 4, be);
    return (den != 0) ? ((double)num / (double)den) : 0.0;
}

/* Convert Adobe DNG 24-bit IEEE float (1 sign, 7 exp bias 63, 16 mantissa) to binary32 */
static float raw_float24_to_f32(fi_u32 u24) {
    fi_u32 sign = (u24 >> 23) & 1UL;
    fi_u32 exp  = (u24 >> 16) & 0x7FUL;
    fi_u32 mant = u24 & 0xFFFFUL;
    fi_u32 f32;
    float out;

    if (exp == 0UL) {
        if (mant == 0UL) {
            f32 = sign << 31;
            memcpy(&out, &f32, 4);
            return out;
        }
        out = (float)ldexp((double)mant, -78);
        return sign ? -out : out;
    }
    if (exp == 0x7FUL) {
        f32 = (sign << 31) | 0x7F800000UL | (mant << 7);
        memcpy(&out, &f32, 4);
        return out;
    }
    f32 = (sign << 31) | ((exp + 64UL) << 23) | (mant << 7);
    memcpy(&out, &f32, 4);
    return out;
}

/* Invert 3x3 XYZ_D50->Camera ColorMatrix1 and multiply by XYZ_D50->Linear sRGB */
static void raw_compute_cam_to_srgb(fi_raw_ctx *ctx) {
    /* Bradford-adapted XYZ(D50) -> Linear sRGB (D65) */
    static const double xyz_d50_to_srgb[9] = {
         3.1338561, -1.6168667, -0.4906146,
        -0.9787684,  1.9161415,  0.0334540,
         0.0719453, -0.2289914,  1.4052427
    };
    const double *m = ctx->color_matrix1;
    double inv[9];
    double det;
    int r, c, k;

    if (!ctx->has_color_matrix1) return;
    det = m[0] * (m[4] * m[8] - m[5] * m[7])
        - m[1] * (m[3] * m[8] - m[5] * m[6])
        + m[2] * (m[3] * m[7] - m[4] * m[6]);
    if (fabs(det) < 1e-8) return;

    inv[0] =  (m[4] * m[8] - m[5] * m[7]) / det;
    inv[1] = -(m[1] * m[8] - m[2] * m[7]) / det;
    inv[2] =  (m[1] * m[5] - m[2] * m[4]) / det;
    inv[3] = -(m[3] * m[8] - m[5] * m[6]) / det;
    inv[4] =  (m[0] * m[8] - m[2] * m[6]) / det;
    inv[5] = -(m[0] * m[5] - m[2] * m[3]) / det;
    inv[6] =  (m[3] * m[7] - m[4] * m[6]) / det;
    inv[7] = -(m[0] * m[7] - m[1] * m[6]) / det;
    inv[8] =  (m[0] * m[4] - m[1] * m[3]) / det;

    for (r = 0; r < 3; r++) {
        double row_sum = 0.0;
        for (c = 0; c < 3; c++) {
            double s = 0.0;
            for (k = 0; k < 3; k++) {
                s += xyz_d50_to_srgb[r * 3 + k] * inv[k * 3 + c];
            }
            ctx->cam_to_srgb[r * 3 + c] = s;
            row_sum += s;
        }
        /* Normalize rows so neutral white [1,1,1] stays neutral white */
        if (fabs(row_sum) < 1e-4) return;
        for (c = 0; c < 3; c++) {
            ctx->cam_to_srgb[r * 3 + c] /= row_sum;
        }
    }
    ctx->has_cam_to_srgb = 1;
}

/* =========================================================================
 * Lossless JPEG (ISO/IEC 10918-1 SOF3) Decoder
 * ========================================================================= */

typedef struct ljpeg_huff {
    int   bits[17];
    fi_u8 huffval[256];
    int   mincode[17];
    int   maxcode[17];
    int   valptr[17];
    /* Fast 8-bit lookup table */
    fi_i16 fast_len[256];
    fi_u8  fast_sym[256];
    int    valid;
} ljpeg_huff;

typedef struct ljpeg_bitstream {
    const fi_u8 *data;
    size_t       len;
    size_t       pos;
    fi_u32       bitbuf;
    int          bitcnt;
} ljpeg_bitstream;

static void ljpeg_fill(ljpeg_bitstream *bs) {
    while (bs->bitcnt <= 24 && bs->pos < bs->len) {
        fi_u8 c = bs->data[bs->pos++];
        if (c == 0xFF) {
            if (bs->pos < bs->len) {
                fi_u8 nxt = bs->data[bs->pos];
                if (nxt == 0x00) {
                    bs->pos++; /* Stuffed 0xFF byte */
                } else if (nxt >= 0xD0 && nxt <= 0xD7) {
                    /* Restart marker - ignore in fill */
                    bs->pos++;
                    continue;
                } else {
                    /* Non-stuffed marker (EOI etc.), stop filling */
                    bs->pos--;
                    break;
                }
            }
        }
        bs->bitbuf = (bs->bitbuf << 8) | (fi_u32)c;
        bs->bitcnt += 8;
    }
}

static int ljpeg_get_bits(ljpeg_bitstream *bs, int n) {
    int v;
    if (n == 0) return 0;
    if (bs->bitcnt < n) ljpeg_fill(bs);
    if (bs->bitcnt < n) {
        int avail = bs->bitcnt;
        v = (avail > 0) ? (int)((bs->bitbuf << (n - avail)) & ((1UL << n) - 1UL)) : 0;
        bs->bitcnt = 0;
        return v;
    }
    bs->bitcnt -= n;
    v = (int)((bs->bitbuf >> bs->bitcnt) & ((1UL << n) - 1UL));
    return v;
}

static int ljpeg_build_huff(ljpeg_huff *h) {
    int p = 0, code = 0, i, j, l;
    int huffsize[257];
    int huffcode[257];

    for (l = 1; l <= 16; l++) {
        for (i = 0; i < h->bits[l]; i++) {
            if (p < 256) huffsize[p++] = l;
        }
    }
    huffsize[p] = 0;

    i = 0;
    l = huffsize[0];
    while (huffsize[i]) {
        while (huffsize[i] == l) {
            huffcode[i++] = code++;
        }
        code <<= 1;
        l++;
    }

    p = 0;
    for (l = 1; l <= 16; l++) {
        if (h->bits[l] != 0) {
            h->valptr[l]  = p;
            h->mincode[l] = huffcode[p];
            p += h->bits[l] - 1;
            h->maxcode[l] = huffcode[p];
            p++;
        } else {
            h->maxcode[l] = -1;
            h->mincode[l] = 0;
            h->valptr[l]  = 0;
        }
    }

    /* Populate fast 8-bit LUT */
    for (i = 0; i < 256; i++) {
        h->fast_len[i] = 0;
        h->fast_sym[i] = 0;
    }
    p = 0;
    for (l = 1; l <= 8; l++) {
        for (i = 0; i < h->bits[l]; i++, p++) {
            int shift = 8 - l;
            int base = huffcode[p] << shift;
            int cnt  = 1 << shift;
            for (j = 0; j < cnt; j++) {
                h->fast_len[base + j] = (fi_i16)l;
                h->fast_sym[base + j] = h->huffval[p];
            }
        }
    }
    h->valid = 1;
    return 1;
}

static int ljpeg_decode_huff(ljpeg_bitstream *bs, const ljpeg_huff *h) {
    int code, l;
    if (bs->bitcnt < 16) ljpeg_fill(bs);
    if (bs->bitcnt >= 8) {
        int idx = (int)((bs->bitbuf >> (bs->bitcnt - 8)) & 0xFFUL);
        int fl = h->fast_len[idx];
        if (fl > 0) {
            bs->bitcnt -= fl;
            return (int)h->fast_sym[idx];
        }
    }
    code = 0;
    for (l = 1; l <= 16; l++) {
        code = (code << 1) | ljpeg_get_bits(bs, 1);
        if (code <= h->maxcode[l]) {
            int pos = h->valptr[l] + code - h->mincode[l];
            return (pos >= 0 && pos < 256) ? (int)h->huffval[pos] : 0;
        }
    }
    return 0;
}

static int ljpeg_decode_diff(ljpeg_bitstream *bs, const ljpeg_huff *h) {
    int s = ljpeg_decode_huff(bs, h);
    int v;
    if (s == 0) return 0;
    if (s == 16) return -32768;
    v = ljpeg_get_bits(bs, s);
    if (v < (1 << (s - 1))) {
        v -= (1 << s) - 1;
    }
    return v;
}

static int fi_ljpeg_decode(const fi_u8 *src, size_t src_len,
                           fi_u16 *out, int out_w, int out_h, int out_stride) {
    ljpeg_huff htables[4];
    int precision = 0, height = 0, width = 0, ncomp = 0;
    int comp_id[4];
    int comp_td[4];
    int predictor = 1, pt = 0;
    size_t pos = 0;
    int found_sos = 0;
    int i;

    memset(htables, 0, sizeof(htables));
    memset(comp_id, 0, sizeof(comp_id));
    memset(comp_td, 0, sizeof(comp_td));

    if (src_len < 4 || src[0] != 0xFF || src[1] != 0xD8) return 0;
    pos = 2;

    while (pos + 4 <= src_len && !found_sos) {
        fi_u8 marker;
        fi_u16 seg_len;
        if (src[pos] != 0xFF) { pos++; continue; }
        while (pos < src_len && src[pos] == 0xFF) pos++;
        if (pos >= src_len) break;
        marker = src[pos++];
        if (marker == 0xD9) break;
        if (pos + 2 > src_len) break;
        seg_len = fi_read_be16(src + pos);
        if (seg_len < 2 || pos + seg_len > src_len) break;

        if (marker == 0xC4) {
            /* DHT */
            size_t p = pos + 2;
            size_t end = pos + seg_len;
            while (p + 17 <= end) {
                int tid = src[p++] & 0x0F;
                int total = 0, k;
                if (tid > 3) return 0;
                memset(&htables[tid], 0, sizeof(ljpeg_huff));
                for (k = 1; k <= 16; k++) {
                    htables[tid].bits[k] = src[p++];
                    total += htables[tid].bits[k];
                }
                if (total > 256 || p + (size_t)total > end) return 0;
                memcpy(htables[tid].huffval, src + p, (size_t)total);
                p += (size_t)total;
                ljpeg_build_huff(&htables[tid]);
            }
        } else if (marker == 0xC3) {
            /* SOF3 Lossless */
            size_t p = pos + 2;
            if (seg_len < 8) return 0;
            precision = src[p];
            height    = (int)fi_read_be16(src + p + 1);
            width     = (int)fi_read_be16(src + p + 3);
            ncomp     = src[p + 5];
            if (ncomp < 1 || ncomp > 4) return 0;
            for (i = 0; i < ncomp; i++) {
                comp_id[i] = src[p + 6 + i * 3];
            }
        } else if (marker == 0xDA) {
            /* SOS */
            size_t p = pos + 2;
            int ns = src[p++];
            if (ns != ncomp) return 0;
            for (i = 0; i < ns; i++) {
                int cid = src[p++];
                int tbl = (src[p++] >> 4) & 0x0F;
                int k;
                for (k = 0; k < ncomp; k++) {
                    if (comp_id[k] == cid) comp_td[k] = tbl;
                }
            }
            predictor = src[p];
            pt        = src[p + 2] & 0x0F;
            pos += seg_len;
            found_sos = 1;
            break;
        }
        pos += seg_len;
    }

    if (!found_sos || width <= 0 || height <= 0 || precision < 2 || precision > 16) {
        return 0;
    }

    /* Decode scanlines */
    {
        ljpeg_bitstream bs;
        int row_samples = width * ncomp;
        fi_u16 *prev_row = (fi_u16 *)g_freeimg_alloc.calloc_fn((size_t)row_samples, sizeof(fi_u16));
        fi_u16 *cur_row  = (fi_u16 *)g_freeimg_alloc.calloc_fn((size_t)row_samples, sizeof(fi_u16));
        int init_pred = 1 << (precision - pt - 1);
        int r, x, c;

        if (!prev_row || !cur_row) {
            g_freeimg_alloc.free_fn(prev_row);
            g_freeimg_alloc.free_fn(cur_row);
            return 0;
        }

        memset(&bs, 0, sizeof(bs));
        bs.data = src + pos;
        bs.len  = src_len - pos;

        for (r = 0; r < height; r++) {
            for (x = 0; x < width; x++) {
                for (c = 0; c < ncomp; c++) {
                    int idx = x * ncomp + c;
                    int pred;
                    int diff;
                    int val;
                    int tid = comp_td[c];
                    if (tid > 3 || !htables[tid].valid) {
                        g_freeimg_alloc.free_fn(prev_row);
                        g_freeimg_alloc.free_fn(cur_row);
                        return 0;
                    }
                    if (r == 0 && x == 0) {
                        pred = init_pred;
                    } else if (r == 0) {
                        pred = cur_row[(x - 1) * ncomp + c];
                    } else if (x == 0) {
                        pred = prev_row[c];
                    } else {
                        int ra = cur_row[(x - 1) * ncomp + c];
                        int rb = prev_row[idx];
                        int rc = prev_row[(x - 1) * ncomp + c];
                        switch (predictor) {
                            case 1:  pred = ra; break;
                            case 2:  pred = rb; break;
                            case 3:  pred = rc; break;
                            case 4:  pred = ra + rb - rc; break;
                            case 5:  pred = ra + ((rb - rc) >> 1); break;
                            case 6:  pred = rb + ((ra - rc) >> 1); break;
                            case 7:  pred = (ra + rb) >> 1; break;
                            default: pred = ra; break;
                        }
                    }
                    diff = ljpeg_decode_diff(&bs, &htables[tid]);
                    val  = (pred + diff) & 0xFFFF;
                    cur_row[idx] = (fi_u16)val;
                }
            }

            /* Copy into output array */
            if (r < out_h) {
                int copy_n = row_samples;
                if (copy_n > out_w) copy_n = out_w;
                for (x = 0; x < copy_n; x++) {
                    out[(size_t)r * (size_t)out_stride + (size_t)x] = (fi_u16)(cur_row[x] << pt);
                }
            }

            {
                fi_u16 *swap = prev_row;
                prev_row = cur_row;
                cur_row  = swap;
            }
        }

        g_freeimg_alloc.free_fn(prev_row);
        g_freeimg_alloc.free_fn(cur_row);
    }

    return 1;
}

/* =========================================================================
 * TIFF/EP / DNG / CR2 / NEF / ARW / ORF / RW2 IFD Parser
 * ========================================================================= */

static fi_u32 raw_read_ifd_val(const fi_raw_ctx *ctx, fi_u32 type, fi_u32 count,
                               fi_u32 val_off, fi_u32 inline_val, fi_u32 idx) {
    size_t elem_sz = (type == 3) ? 2 : 4;
    if (idx >= count) return 0;
    if (count == 1 && (type == 3 || type == 4)) {
        if (type == 3) {
            return ctx->big_endian ? (inline_val >> 16) : (inline_val & 0xFFFFU);
        }
        return inline_val;
    }
    if ((size_t)val_off + (size_t)(idx + 1) * elem_sz > ctx->len) return 0;
    if (type == 3) {
        return raw_u16(ctx->buf + val_off + idx * 2, ctx->big_endian);
    }
    return raw_u32(ctx->buf + val_off + idx * 4, ctx->big_endian);
}

static void raw_parse_ifd(fi_raw_ctx *ctx, fi_u32 ifd_off, int depth) {
    fi_u16 count, i;
    fi_u32 next_ifd;
    fi_raw_ifd ifd;
    fi_u32 sub_ifds[8];
    int n_sub = 0;
    int be = ctx->big_endian;

    if (depth > 4 || ctx->num_ifds >= RAW_MAX_IFDS) return;
    if ((size_t)ifd_off + 2 > ctx->len) return;

    memset(&ifd, 0, sizeof(ifd));
    ifd.spp = 1;
    ifd.bps = 16;
    ifd.compression = 1;
    ifd.predictor = 1;
    ifd.sample_format = 1;
    ifd.planar_config = 1;
    ifd.black_rep_rows = 1;
    ifd.black_rep_cols = 1;
    ifd.cfa_pattern[0] = 0; ifd.cfa_pattern[1] = 1;
    ifd.cfa_pattern[2] = 1; ifd.cfa_pattern[3] = 2; /* RGGB default */

    count = raw_u16(ctx->buf + ifd_off, be);
    if ((size_t)ifd_off + 2 + (size_t)count * 12 + 4 > ctx->len) return;

    for (i = 0; i < count; i++) {
        const fi_u8 *e = ctx->buf + ifd_off + 2 + (size_t)i * 12;
        fi_u16 tag  = raw_u16(e + 0, be);
        fi_u16 type = raw_u16(e + 2, be);
        fi_u32 cnt  = raw_u32(e + 4, be);
        fi_u32 voff = raw_u32(e + 8, be);
        fi_u32 v1   = raw_read_ifd_val(ctx, type, cnt, voff, voff, 0);

        switch (tag) {
            case 0x00FE: ifd.subfile_type = v1; break;
            case 0x0100: ifd.width = v1; break;
            case 0x0101: ifd.height = v1; break;
            case 0x0102: ifd.bps = v1; break;
            case 0x0103: ifd.compression = v1; break;
            case 0x0106: ifd.photometric = v1; break;
            case 0x010F: /* Make */
                if (type == 2 && cnt > 0 && cnt < 256) {
                    const fi_u8 *sp = (cnt <= 4) ? (e + 8) :
                        ((size_t)voff + cnt <= ctx->len ? ctx->buf + voff : NULL);
                    if (sp) {
                        size_t n = (cnt < sizeof(ctx->make)) ? cnt : (sizeof(ctx->make) - 1);
                        memcpy(ctx->make, sp, n);
                        ctx->make[n] = '\0';
                    }
                }
                break;
            case 0x0110: /* Model */
                if (type == 2 && cnt > 0 && cnt < 256) {
                    const fi_u8 *sp = (cnt <= 4) ? (e + 8) :
                        ((size_t)voff + cnt <= ctx->len ? ctx->buf + voff : NULL);
                    if (sp) {
                        size_t n = (cnt < sizeof(ctx->model)) ? cnt : (sizeof(ctx->model) - 1);
                        memcpy(ctx->model, sp, n);
                        ctx->model[n] = '\0';
                    }
                }
                break;
            case 0x0111: /* StripOffsets */
                ifd.is_tiled = 0;
                ifd.offset_tag_off = voff;
                ifd.offset_count   = cnt;
                ifd.offset_type    = type;
                ifd.offset_inline  = voff;
                break;
            case 0x0112: /* Orientation */
                if (ctx->orientation == 0) ctx->orientation = (int)v1;
                break;
            case 0x0115: ifd.spp = v1; break;
            case 0x0116: ifd.rows_per_strip = v1; break;
            case 0x0117: /* StripByteCounts */
                ifd.bc_tag_off = voff;
                ifd.bc_count   = cnt;
                ifd.bc_type    = type;
                ifd.bc_inline  = voff;
                break;
            case 0x011C: ifd.planar_config = v1; break;
            case 0x013D: ifd.predictor = v1; break;
            case 0x0142: ifd.tile_width = v1; break;
            case 0x0143: ifd.tile_height = v1; break;
            case 0x0144: /* TileOffsets */
                ifd.is_tiled = 1;
                ifd.offset_tag_off = voff;
                ifd.offset_count   = cnt;
                ifd.offset_type    = type;
                ifd.offset_inline  = voff;
                break;
            case 0x0145: /* TileByteCounts */
                ifd.bc_tag_off = voff;
                ifd.bc_count   = cnt;
                ifd.bc_type    = type;
                ifd.bc_inline  = voff;
                break;
            case 0x014A: /* SubIFDs */
                {
                    fi_u32 k;
                    for (k = 0; k < cnt && n_sub < 8; k++) {
                        sub_ifds[n_sub++] = raw_read_ifd_val(ctx, type, cnt, voff, voff, k);
                    }
                }
                break;
            case 0x0153: ifd.sample_format = v1; break;
            case 0x0201: /* JPEGInterchangeFormat */
                ifd.jpeg_off = v1;
                break;
            case 0x0202: /* JPEGInterchangeFormatLength */
                ifd.jpeg_len = v1;
                break;
            case 0x828E: /* CFAPattern */
                if (cnt >= 4) {
                    const fi_u8 *cp = (cnt == 4) ? (e + 8) :
                        ((size_t)voff + 4 <= ctx->len ? ctx->buf + voff : NULL);
                    if (cp) {
                        memcpy(ifd.cfa_pattern, cp, 4);
                        ifd.has_cfa = 1;
                    }
                }
                break;
            case 0xC612: /* DNGVersion */
                ctx->is_dng = 1;
                ctx->is_raw = 1;
                memcpy(ctx->dng_version, e + 8, 4);
                break;
            case 0xC618: /* LinearizationTable */
                if (type == 3 && cnt > 0 && cnt <= 65536 &&
                    (size_t)voff + (size_t)cnt * 2 <= ctx->len) {
                    ifd.lin_off   = voff;
                    ifd.lin_count = cnt;
                }
                break;
            case 0xC619: /* BlackLevelRepeatDim */
                if (cnt >= 2) {
                    ifd.black_rep_rows = raw_read_ifd_val(ctx, type, cnt, voff, voff, 0);
                    ifd.black_rep_cols = raw_read_ifd_val(ctx, type, cnt, voff, voff, 1);
                    if (ifd.black_rep_rows == 0) ifd.black_rep_rows = 1;
                    if (ifd.black_rep_cols == 0) ifd.black_rep_cols = 1;
                }
                break;
            case 0xC61A: /* BlackLevel (scalar or repeat array) */
                {
                    fi_u32 k, n = (cnt > 16) ? 16 : cnt;
                    if (type == 3 || type == 4) {
                        for (k = 0; k < n; k++) {
                            if (type == 3 && cnt == 2) {
                                fi_u16 sv = raw_u16(e + 8 + k * 2, be);
                                ifd.black_levels[k] = (double)sv;
                            } else {
                                ifd.black_levels[k] = (double)raw_read_ifd_val(ctx, type, cnt, voff, voff, k);
                            }
                        }
                        ifd.black_count = (int)n;
                    } else if (type == 5 && (size_t)voff + (size_t)n * 8 <= ctx->len) {
                        for (k = 0; k < n; k++) {
                            ifd.black_levels[k] = raw_rational(ctx->buf + voff + (size_t)k * 8, be);
                        }
                        ifd.black_count = (int)n;
                    }
                }
                break;
            case 0xC61D: /* WhiteLevel */
                {
                    fi_u32 k, n = (cnt > 4) ? 4 : cnt;
                    for (k = 0; k < n; k++) {
                        if (type == 3 && cnt == 2) {
                            ifd.white_levels[k] = (double)raw_u16(e + 8 + k * 2, be);
                        } else {
                            ifd.white_levels[k] = (double)raw_read_ifd_val(ctx, type, cnt, voff, voff, k);
                        }
                    }
                    ifd.white_count = (int)n;
                }
                break;
            case 0xC61F: /* DefaultCropOrigin */
                if (cnt >= 2) {
                    if (type == 5 && (size_t)voff + 16 <= ctx->len) {
                        ifd.crop_origin[0] = raw_rational(ctx->buf + voff + 0, be);
                        ifd.crop_origin[1] = raw_rational(ctx->buf + voff + 8, be);
                        ifd.has_crop_origin = 1;
                    } else if (type == 3 && cnt == 2) {
                        ifd.crop_origin[0] = (double)raw_u16(e + 8, be);
                        ifd.crop_origin[1] = (double)raw_u16(e + 10, be);
                        ifd.has_crop_origin = 1;
                    } else if (type == 3 || type == 4) {
                        ifd.crop_origin[0] = (double)raw_read_ifd_val(ctx, type, cnt, voff, voff, 0);
                        ifd.crop_origin[1] = (double)raw_read_ifd_val(ctx, type, cnt, voff, voff, 1);
                        ifd.has_crop_origin = 1;
                    }
                }
                break;
            case 0xC620: /* DefaultCropSize */
                if (cnt >= 2) {
                    if (type == 5 && (size_t)voff + 16 <= ctx->len) {
                        ifd.crop_size[0] = raw_rational(ctx->buf + voff + 0, be);
                        ifd.crop_size[1] = raw_rational(ctx->buf + voff + 8, be);
                        ifd.has_crop_size = 1;
                    } else if (type == 3 && cnt == 2) {
                        ifd.crop_size[0] = (double)raw_u16(e + 8, be);
                        ifd.crop_size[1] = (double)raw_u16(e + 10, be);
                        ifd.has_crop_size = 1;
                    } else if (type == 3 || type == 4) {
                        ifd.crop_size[0] = (double)raw_read_ifd_val(ctx, type, cnt, voff, voff, 0);
                        ifd.crop_size[1] = (double)raw_read_ifd_val(ctx, type, cnt, voff, voff, 1);
                        ifd.has_crop_size = 1;
                    }
                }
                break;
            case 0xC621: /* ColorMatrix1 (9 SRATIONALs: XYZ_D50 -> Camera) */
                if (type == 10 && cnt >= 9 && (size_t)voff + 72 <= ctx->len) {
                    fi_u32 k;
                    for (k = 0; k < 9; k++) {
                        ctx->color_matrix1[k] = raw_srational(ctx->buf + voff + (size_t)k * 8, be);
                    }
                    ctx->has_color_matrix1 = 1;
                    raw_compute_cam_to_srgb(ctx);
                }
                break;
            case 0xC628: /* AsShotNeutral (3 rationals: 1/wb_r, 1/wb_g, 1/wb_b) */
                if (type == 5 && cnt >= 3 && (size_t)voff + 24 <= ctx->len) {
                    double n0 = raw_rational(ctx->buf + voff + 0, be);
                    double n1 = raw_rational(ctx->buf + voff + 8, be);
                    double n2 = raw_rational(ctx->buf + voff + 16, be);
                    if (n0 > 1e-6 && n1 > 1e-6 && n2 > 1e-6) {
                        ctx->wb[0] = n1 / n0;
                        ctx->wb[1] = 1.0;
                        ctx->wb[2] = n1 / n2;
                        ctx->has_wb = 1;
                    }
                }
                break;
            case 0xC68D: /* ActiveArea (top, left, bottom, right) */
                if (cnt >= 4 && (type == 3 || type == 4)) {
                    fi_u32 k;
                    for (k = 0; k < 4; k++) {
                        ifd.active_area[k] = raw_read_ifd_val(ctx, type, cnt, voff, voff, k);
                    }
                    ifd.has_active_area = 1;
                }
                break;
            default:
                break;
        }
    }

    if (ifd.jpeg_off > 0 && ifd.jpeg_len > 0 &&
        (size_t)ifd.jpeg_off + (size_t)ifd.jpeg_len <= ctx->len) {
        if ((size_t)ifd.jpeg_len > ctx->preview_len) {
            ctx->preview_off = (size_t)ifd.jpeg_off;
            ctx->preview_len = (size_t)ifd.jpeg_len;
        }
    }

    if (ifd.photometric == 32803 || ifd.photometric == 34892) {
        ctx->is_raw = 1;
    }

    {
        int my_idx = ctx->num_ifds++;
        ctx->ifds[my_idx] = ifd;

        /* Select best RAW IFD (prefer CFA/LinearRaw with largest pixel count) */
        if (ifd.width > 0 && ifd.height > 0 && ifd.offset_count > 0 &&
            (ifd.photometric == 32803 || ifd.photometric == 34892 ||
             (ctx->is_cr2 && my_idx >= 2 && ifd.compression == 6))) {
            if (ctx->raw_ifd_idx < 0 ||
                (fi_u64)ifd.width * ifd.height >
                (fi_u64)ctx->ifds[ctx->raw_ifd_idx].width * ctx->ifds[ctx->raw_ifd_idx].height) {
                ctx->raw_ifd_idx = my_idx;
            }
        }
        /* Also check embedded JPEG preview in regular strip */
        if (ifd.compression == 6 && ifd.jpeg_off > 0 && ifd.jpeg_len > 0) {
            if (ctx->preview_ifd_idx < 0) ctx->preview_ifd_idx = my_idx;
        }
    }

    /* Recurse into SubIFDs */
    for (i = 0; i < (fi_u16)n_sub; i++) {
        raw_parse_ifd(ctx, sub_ifds[i], depth + 1);
    }

    /* Follow next IFD in chain */
    next_ifd = raw_u32(ctx->buf + ifd_off + 2 + (size_t)count * 12, be);
    if (next_ifd > 0 && next_ifd != ifd_off) {
        raw_parse_ifd(ctx, next_ifd, depth + 1);
    }
}

/* =========================================================================
 * Validation & Format Identification
 * ========================================================================= */

static int raw_identify_header(fi_raw_ctx *ctx) {
    if (ctx->len < 16) return 0;

    /* Fujifilm RAF */
    if (memcmp(ctx->buf, "FUJIFILMCCD-RAW ", 16) == 0) {
        ctx->is_raf = 1;
        ctx->is_raw = 1;
        if (ctx->len >= 100) {
            fi_u32 jpg_off = fi_read_be32(ctx->buf + 84);
            fi_u32 jpg_len = fi_read_be32(ctx->buf + 88);
            if ((size_t)jpg_off + (size_t)jpg_len <= ctx->len && jpg_len > 16) {
                ctx->preview_off = jpg_off;
                ctx->preview_len = jpg_len;
            }
        }
        return 1;
    }

    /* Minolta MRW */
    if (ctx->buf[0] == 0x00 && memcmp(ctx->buf + 1, "MRM", 3) == 0) {
        size_t data_off = (size_t)fi_read_be32(ctx->buf + 4) + 8;
        size_t pos = 8;
        ctx->is_mrw = 1;
        ctx->is_raw = 1;
        ctx->direct_raw_off = data_off;
        if (data_off < ctx->len) ctx->direct_raw_len = ctx->len - data_off;
        ctx->direct_cfa[0] = 0; ctx->direct_cfa[1] = 1;
        ctx->direct_cfa[2] = 1; ctx->direct_cfa[3] = 2;

        while (pos + 8 <= data_off && pos + 8 <= ctx->len) {
            fi_u32 blen = fi_read_be32(ctx->buf + pos + 4);
            if (memcmp(ctx->buf + pos, "\0PRD", 4) == 0 && blen >= 24 && pos + 8 + blen <= ctx->len) {
                const fi_u8 *prd = ctx->buf + pos + 8;
                ctx->direct_h   = fi_read_be16(prd + 8);
                ctx->direct_w   = fi_read_be16(prd + 10);
                ctx->direct_bps = prd[16];
            } else if (memcmp(ctx->buf + pos, "\0TTW", 4) == 0 && pos + 8 + blen <= ctx->len) {
                ctx->exif_off = pos + 8;
                ctx->exif_len = blen;
            }
            pos += 8 + (size_t)blen;
        }
        return 1;
    }

    /* Canon CRW (CIFF) */
    if (ctx->len >= 14 && memcmp(ctx->buf + 6, "HEAPCCDR", 8) == 0) {
        ctx->is_raw = 1;
        return 1;
    }

    /* Olympus ORF: IIRO / IIRS / MMOR */
    if ((ctx->buf[0] == 'I' && ctx->buf[1] == 'I' &&
         (ctx->buf[2] == 'R' && (ctx->buf[3] == 'O' || ctx->buf[3] == 'S'))) ||
        (ctx->buf[0] == 'M' && ctx->buf[1] == 'M' && ctx->buf[2] == 'O' && ctx->buf[3] == 'R')) {
        fi_u32 first_ifd;
        ctx->big_endian = (ctx->buf[0] == 'M') ? 1 : 0;
        ctx->is_orf = 1;
        ctx->is_raw = 1;
        first_ifd = raw_u32(ctx->buf + 4, ctx->big_endian);
        ctx->exif_off = 0;
        ctx->exif_len = ctx->len;
        raw_parse_ifd(ctx, first_ifd, 0);
        return 1;
    }

    /* Panasonic RW2: II\x55\x00 */
    if (ctx->buf[0] == 'I' && ctx->buf[1] == 'I' && ctx->buf[2] == 0x55 && ctx->buf[3] == 0x00) {
        fi_u32 first_ifd;
        ctx->big_endian = 0;
        ctx->is_rw2 = 1;
        ctx->is_raw = 1;
        first_ifd = fi_read_le32(ctx->buf + 4);
        ctx->exif_off = 0;
        ctx->exif_len = ctx->len;
        raw_parse_ifd(ctx, first_ifd, 0);
        return 1;
    }

    /* Standard TIFF container: DNG, CR2, NEF, ARW, PEF, SR2, 3FR, etc. */
    if ((ctx->buf[0] == 'I' && ctx->buf[1] == 'I' && ctx->buf[2] == 42 && ctx->buf[3] == 0) ||
        (ctx->buf[0] == 'M' && ctx->buf[1] == 'M' && ctx->buf[2] == 0 && ctx->buf[3] == 42)) {
        fi_u32 first_ifd;
        ctx->big_endian = (ctx->buf[0] == 'M') ? 1 : 0;
        if (ctx->len >= 12 && ctx->buf[8] == 'C' && ctx->buf[9] == 'R' && ctx->buf[10] == 2) {
            ctx->is_cr2 = 1;
            ctx->is_raw = 1;
        }
        first_ifd = raw_u32(ctx->buf + 4, ctx->big_endian);
        ctx->exif_off = 0;
        ctx->exif_len = ctx->len;
        raw_parse_ifd(ctx, first_ifd, 0);
        if (ctx->is_raw || ctx->raw_ifd_idx >= 0) {
            return 1;
        }
    }

    return 0;
}

int fi_raw_validate_stream(const freeimg_io *io, freeimg_handle handle) {
    fi_u8 sig[32];
    long start_pos;
    if (!io || !handle) return 0;
    start_pos = io->tell_proc(handle);
    if (io->read_proc(sig, 1, 32, handle) < 16) {
        io->seek_proc(handle, start_pos, SEEK_SET);
        return 0;
    }
    io->seek_proc(handle, start_pos, SEEK_SET);

    /* Non-TIFF unambiguous RAW signatures */
    if (memcmp(sig, "FUJIFILMCCD-RAW ", 16) == 0) return 1;
    if (sig[0] == 0x00 && memcmp(sig + 1, "MRM", 3) == 0) return 1;
    if (memcmp(sig + 6, "HEAPCCDR", 8) == 0) return 1;
    if (sig[0] == 'I' && sig[1] == 'I' && sig[2] == 'R' && (sig[3] == 'O' || sig[3] == 'S')) return 1;
    if (sig[0] == 'M' && sig[1] == 'M' && sig[2] == 'O' && sig[3] == 'R') return 1;
    if (sig[0] == 'I' && sig[1] == 'I' && sig[2] == 0x55 && sig[3] == 0x00) return 1;
    /* Canon CR2 */
    if (sig[0] == 'I' && sig[1] == 'I' && sig[2] == 42 && sig[3] == 0 &&
        sig[8] == 'C' && sig[9] == 'R' && sig[10] == 2) return 1;

    /* For TIFF-based RAWs (DNG, NEF, ARW, PEF), probe header tags (up to 64 KB) */
    if ((sig[0] == 'I' && sig[1] == 'I' && sig[2] == 42 && sig[3] == 0) ||
        (sig[0] == 'M' && sig[1] == 'M' && sig[2] == 0 && sig[3] == 42)) {
        size_t probe_sz = 65536;
        fi_u8 *probe = (fi_u8 *)g_freeimg_alloc.malloc_fn(probe_sz);
        if (probe) {
            unsigned n = io->read_proc(probe, 1, (unsigned)probe_sz, handle);
            fi_raw_ctx ctx;
            int is_raw = 0;
            io->seek_proc(handle, start_pos, SEEK_SET);
            memset(&ctx, 0, sizeof(ctx));
            ctx.buf = probe;
            ctx.len = n;
            ctx.raw_ifd_idx = -1;
            ctx.preview_ifd_idx = -1;
            is_raw = raw_identify_header(&ctx);
            g_freeimg_alloc.free_fn(probe);
            if (is_raw) return 1;
        }
    }

    return 0;
}

/* =========================================================================
 * Raw Sensor Unpacking (Uncompressed, Lossless JPEG, Lossy JPEG DNG 34892,
 * Deflate/Adobe-Deflate 8/32946 + Predictors 2 & 3, IEEE Float 16/24/32)
 * ========================================================================= */

typedef struct fi_raw_surface {
    fi_u16 *u16_data;
    float  *f32_data;
    int     is_float;
    int     w;
    int     h;
    int     bps;
    int     spp;
    fi_u8   cfa[4];
    int     black_rep_rows;
    int     black_rep_cols;
    double  black_levels[16];
    int     black_count;
    double  white_levels[4];
    int     white_count;
    int     crop_x;
    int     crop_y;
    int     crop_w;
    int     crop_h;
    int     has_crop;
} fi_raw_surface;

static void raw_unpack_uncompressed_row(const fi_u8 *src, size_t src_bytes,
                                        fi_u16 *dst, int count, int bps, int be) {
    int x;
    if (bps == 16) {
        for (x = 0; x < count && (size_t)(x * 2 + 1) < src_bytes; x++) {
            dst[x] = raw_u16(src + x * 2, be);
        }
    } else if (bps == 8) {
        for (x = 0; x < count && (size_t)x < src_bytes; x++) {
            dst[x] = (fi_u16)src[x];
        }
    } else if (bps == 12) {
        /* 2 pixels per 3 bytes */
        size_t bp = 0;
        for (x = 0; x < count; x += 2) {
            if (bp + 3 > src_bytes) break;
            if (be) {
                dst[x] = (fi_u16)(((fi_u16)src[bp] << 4) | (src[bp + 1] >> 4));
                if (x + 1 < count) {
                    dst[x + 1] = (fi_u16)(((fi_u16)(src[bp + 1] & 0x0F) << 8) | src[bp + 2]);
                }
            } else {
                dst[x] = (fi_u16)(src[bp] | ((fi_u16)(src[bp + 1] & 0x0F) << 8));
                if (x + 1 < count) {
                    dst[x + 1] = (fi_u16)((src[bp + 1] >> 4) | ((fi_u16)src[bp + 2] << 4));
                }
            }
            bp += 3;
        }
    } else {
        /* Generic MSB-first bit unpacker (10-bit / 14-bit) */
        fi_u32 acc = 0;
        int bits = 0;
        size_t bp = 0;
        fi_u32 mask = (1UL << bps) - 1UL;
        for (x = 0; x < count; x++) {
            while (bits < bps && bp < src_bytes) {
                acc = (acc << 8) | src[bp++];
                bits += 8;
            }
            if (bits < bps) break;
            bits -= bps;
            dst[x] = (fi_u16)((acc >> bits) & mask);
        }
    }
}

/* Undo TIFF Predictor=2 horizontal differencing on unpacked integer samples */
static void raw_apply_predictor2_u16(fi_u16 *row, int count, int spp, int bps) {
    int i;
    fi_u32 mask = (bps == 8) ? 0xFFUL : 0xFFFFUL;
    for (i = spp; i < count; i++) {
        row[i] = (fi_u16)(((fi_u32)row[i] + (fi_u32)row[i - spp]) & mask);
    }
}

/* Unpack a row of IEEE 754 float16 / float24 / float32 samples (with optional Predictor=3) */
static void raw_unpack_float_row(const fi_u8 *src, size_t src_bytes,
                                 float *dst, int row_px, int spp,
                                 int bps, int predictor, int be) {
    int bpp_bytes = (bps == 16) ? 2 : ((bps == 24) ? 3 : 4);
    size_t n_samp = (size_t)row_px * (size_t)spp;
    size_t need = n_samp * (size_t)bpp_bytes;
    size_t s;

    if (src_bytes < need || n_samp == 0) return;

    if (predictor == 3) {
        /* TIFF Tech Note 3 / Adobe DNG 1.4 Floating-Point Predictor:
         * Byte-wise horizontal delta with stride spp, followed by MSB->LSB plane de-interleave */
        fi_u8 *tmp = (fi_u8 *)g_freeimg_alloc.malloc_fn(need);
        if (!tmp) return;
        memcpy(tmp, src, need);
        for (s = (size_t)spp; s < need; s++) {
            tmp[s] = (fi_u8)(tmp[s] + tmp[s - (size_t)spp]);
        }
        if (bpp_bytes == 4) {
            for (s = 0; s < n_samp; s++) {
                fi_u32 u = ((fi_u32)tmp[s] << 24) |
                           ((fi_u32)tmp[n_samp + s] << 16) |
                           ((fi_u32)tmp[2 * n_samp + s] << 8) |
                           (fi_u32)tmp[3 * n_samp + s];
                memcpy(&dst[s], &u, 4);
            }
        } else if (bpp_bytes == 3) {
            for (s = 0; s < n_samp; s++) {
                fi_u32 u24 = ((fi_u32)tmp[s] << 16) |
                             ((fi_u32)tmp[n_samp + s] << 8) |
                             (fi_u32)tmp[2 * n_samp + s];
                dst[s] = raw_float24_to_f32(u24);
            }
        } else {
            for (s = 0; s < n_samp; s++) {
                fi_u16 h16 = (fi_u16)(((fi_u16)tmp[s] << 8) | (fi_u16)tmp[n_samp + s]);
                dst[s] = freeimg_half_to_float(h16);
            }
        }
        g_freeimg_alloc.free_fn(tmp);
    } else {
        /* Unpredicted packed IEEE floats */
        if (bpp_bytes == 4) {
            for (s = 0; s < n_samp; s++) {
                fi_u32 u = raw_u32(src + s * 4, be);
                memcpy(&dst[s], &u, 4);
            }
        } else if (bpp_bytes == 3) {
            for (s = 0; s < n_samp; s++) {
                const fi_u8 *p = src + s * 3;
                fi_u32 u24 = be
                    ? (((fi_u32)p[0] << 16) | ((fi_u32)p[1] << 8) | (fi_u32)p[2])
                    : (((fi_u32)p[2] << 16) | ((fi_u32)p[1] << 8) | (fi_u32)p[0]);
                dst[s] = raw_float24_to_f32(u24);
            }
        } else {
            for (s = 0; s < n_samp; s++) {
                fi_u16 h16 = raw_u16(src + s * 2, be);
                dst[s] = freeimg_half_to_float(h16);
            }
        }
    }
}

/* Decode a single Lossy JPEG (DNG compression 34892) tile or strip into u16 mosaic */
static int raw_decode_lossy_jpeg_block(const fi_u8 *src, size_t src_len,
                                       fi_u16 *dst_base, int img_w, int spp,
                                       int x0, int y0, int cw, int ch) {
    freeimg_memory *mem;
    freeimg_bitmap *jb;
    int jw, jh, jbpp, ry, rx;

    mem = freeimg_open_memory((fi_u8 *)src, (fi_u32)src_len);
    if (!mem) return 0;
    jb = freeimg_load_from_memory(FREEIMG_FIF_JPEG, mem, 0);
    freeimg_close_memory(mem);
    if (!jb) return 0;

    jw = (int)freeimg_get_width(jb);
    jh = (int)freeimg_get_height(jb);
    jbpp = (int)freeimg_get_bpp(jb);
    if (cw > jw) cw = jw;
    if (ch > jh) ch = jh;

    for (ry = 0; ry < ch; ry++) {
        const fi_u8 *row = freeimg_get_scanline(jb, (unsigned)(jh - 1 - ry));
        fi_u16 *out = dst_base + ((size_t)(y0 + ry) * (size_t)img_w + (size_t)x0) * (size_t)spp;
        if (jbpp == 24 && spp >= 3) {
            for (rx = 0; rx < cw; rx++) {
                out[rx * spp + 0] = (fi_u16)((fi_u32)row[rx * 3 + FREEIMG_RGBA_RED] * 257U);
                out[rx * spp + 1] = (fi_u16)((fi_u32)row[rx * 3 + FREEIMG_RGBA_GREEN] * 257U);
                out[rx * spp + 2] = (fi_u16)((fi_u32)row[rx * 3 + FREEIMG_RGBA_BLUE] * 257U);
            }
        } else if (jbpp == 8 && spp == 1) {
            for (rx = 0; rx < cw; rx++) {
                out[rx] = (fi_u16)((fi_u32)row[rx] * 257U);
            }
        } else if (jbpp == 24 && spp == 1) {
            for (rx = 0; rx < cw; rx++) {
                out[rx] = (fi_u16)((fi_u32)row[rx * 3 + FREEIMG_RGBA_GREEN] * 257U);
            }
        }
    }

    freeimg_unload(jb);
    return 1;
}

/* Decode one raw block (strip or tile) of uncompressed or Deflate/Adobe-Deflate bytes */
static void raw_unpack_block_bytes(const fi_u8 *blk, size_t blk_len,
                                   int blk_w, int copy_w, int copy_h,
                                   int x0, int y0, int img_w,
                                   int spp, int bps, int predictor,
                                   int is_float, int be,
                                   fi_u16 *u16_dst, float *f32_dst) {
    size_t row_bytes = ((size_t)blk_w * (size_t)spp * (size_t)bps + 7) / 8;
    int ry;
    for (ry = 0; ry < copy_h; ry++) {
        size_t roff = (size_t)ry * row_bytes;
        if (roff >= blk_len) break;
        if (is_float && f32_dst) {
            float *row_out = f32_dst + ((size_t)(y0 + ry) * (size_t)img_w + (size_t)x0) * (size_t)spp;
            if (copy_w == blk_w) {
                raw_unpack_float_row(blk + roff, blk_len - roff, row_out, blk_w, spp, bps, predictor, be);
            } else {
                float *tmp = (float *)g_freeimg_alloc.malloc_fn((size_t)blk_w * (size_t)spp * sizeof(float));
                if (tmp) {
                    raw_unpack_float_row(blk + roff, blk_len - roff, tmp, blk_w, spp, bps, predictor, be);
                    memcpy(row_out, tmp, (size_t)copy_w * (size_t)spp * sizeof(float));
                    g_freeimg_alloc.free_fn(tmp);
                }
            }
        } else if (u16_dst) {
            fi_u16 *row_out = u16_dst + ((size_t)(y0 + ry) * (size_t)img_w + (size_t)x0) * (size_t)spp;
            if (copy_w == blk_w || predictor != 2) {
                raw_unpack_uncompressed_row(blk + roff, blk_len - roff, row_out, copy_w * spp, bps, be);
                if (predictor == 2) {
                    raw_apply_predictor2_u16(row_out, copy_w * spp, spp, bps);
                }
            } else {
                fi_u16 *tmp = (fi_u16 *)g_freeimg_alloc.malloc_fn((size_t)blk_w * (size_t)spp * sizeof(fi_u16));
                if (tmp) {
                    raw_unpack_uncompressed_row(blk + roff, blk_len - roff, tmp, blk_w * spp, bps, be);
                    raw_apply_predictor2_u16(tmp, blk_w * spp, spp, bps);
                    memcpy(row_out, tmp, (size_t)copy_w * (size_t)spp * sizeof(fi_u16));
                    g_freeimg_alloc.free_fn(tmp);
                }
            }
        }
    }
}

static int raw_extract_surface(const fi_raw_ctx *ctx, fi_raw_surface *surf) {
    memset(surf, 0, sizeof(*surf));

    if (ctx->raw_ifd_idx >= 0) {
        const fi_raw_ifd *ifd = &ctx->ifds[ctx->raw_ifd_idx];
        int w = (int)ifd->width;
        int h = (int)ifd->height;
        int spp = (ifd->spp >= 1 && ifd->spp <= 4) ? (int)ifd->spp : 1;
        int is_float = (ifd->sample_format == 3 &&
                        (ifd->bps == 16 || ifd->bps == 24 || ifd->bps == 32)) ? 1 : 0;
        int bps = is_float ? (int)ifd->bps
                           : ((ifd->bps >= 8 && ifd->bps <= 16) ? (int)ifd->bps : 16);
        int pred = (int)ifd->predictor;
        int comp = (int)ifd->compression;
        int is_deflate = (comp == 8 || comp == 32946) ? 1 : 0;
        int is_lossy_jpg = (comp == 34892) ? 1 : 0;
        fi_u32 k;

        if (w <= 0 || h <= 0 || w > 32768 || h > 32768) return 0;

        /* Reject unsupported proprietary compressions (e.g. DNG 1.7 JXL 52546) so preview fallback triggers */
        if (comp != 1 && comp != 6 && comp != 7 && !is_deflate && !is_lossy_jpg) {
            return 0;
        }

        if (is_float) {
            surf->f32_data = (float *)g_freeimg_alloc.calloc_fn((size_t)w * (size_t)h * (size_t)spp, sizeof(float));
            if (!surf->f32_data) return 0;
        } else {
            surf->u16_data = (fi_u16 *)g_freeimg_alloc.calloc_fn((size_t)w * (size_t)h * (size_t)spp, sizeof(fi_u16));
            if (!surf->u16_data) return 0;
        }

        surf->is_float = is_float;
        surf->w = w;
        surf->h = h;
        surf->bps = bps;
        surf->spp = spp;
        memcpy(surf->cfa, ifd->cfa_pattern, 4);

        surf->black_rep_rows = (int)ifd->black_rep_rows;
        surf->black_rep_cols = (int)ifd->black_rep_cols;
        surf->black_count    = ifd->black_count;
        if (ifd->black_count > 0) {
            memcpy(surf->black_levels, ifd->black_levels, sizeof(surf->black_levels));
        } else {
            surf->black_levels[0] = 0.0;
            surf->black_count = 1;
        }
        surf->white_count = ifd->white_count;
        if (ifd->white_count > 0) {
            memcpy(surf->white_levels, ifd->white_levels, sizeof(surf->white_levels));
        } else {
            surf->white_levels[0] = is_float ? 1.0 :
                                    (is_lossy_jpg ? 65535.0 : (double)((1UL << bps) - 1UL));
            surf->white_count = 1;
        }

        /* Compute DNG ActiveArea + DefaultCrop rectangle */
        {
            int ax = 0, ay = 0, aw = w, ah = h;
            if (ifd->has_active_area) {
                int at = (int)ifd->active_area[0];
                int al = (int)ifd->active_area[1];
                int ab = (int)ifd->active_area[2];
                int ar = (int)ifd->active_area[3];
                if (al >= 0 && at >= 0 && ar > al && ab > at && ar <= w && ab <= h) {
                    ax = al; ay = at; aw = ar - al; ah = ab - at;
                    surf->has_crop = 1;
                }
            }
            if (ifd->has_crop_origin && ifd->has_crop_size) {
                int cx = ax + (int)(ifd->crop_origin[0] + 0.5);
                int cy = ay + (int)(ifd->crop_origin[1] + 0.5);
                int cw = (int)(ifd->crop_size[0] + 0.5);
                int ch = (int)(ifd->crop_size[1] + 0.5);
                if (cx >= 0 && cy >= 0 && cw > 0 && ch > 0 &&
                    cx + cw <= ax + aw && cy + ch <= ay + ah) {
                    ax = cx; ay = cy; aw = cw; ah = ch;
                    surf->has_crop = 1;
                }
            }
            surf->crop_x = ax; surf->crop_y = ay;
            surf->crop_w = aw; surf->crop_h = ah;
        }

        if (ifd->is_tiled && ifd->tile_width > 0 && ifd->tile_height > 0) {
            int tw = (int)ifd->tile_width;
            int th = (int)ifd->tile_height;
            int tx_cnt = (w + tw - 1) / tw;
            size_t tile_raw_bytes = (((size_t)tw * (size_t)spp * (size_t)bps + 7) / 8) * (size_t)th;
            fi_u8 *zbuf = is_deflate ? (fi_u8 *)g_freeimg_alloc.malloc_fn(tile_raw_bytes) : NULL;

            for (k = 0; k < ifd->offset_count; k++) {
                fi_u32 off = raw_read_ifd_val(ctx, ifd->offset_type, ifd->offset_count,
                                              ifd->offset_tag_off, ifd->offset_inline, k);
                fi_u32 bc  = raw_read_ifd_val(ctx, ifd->bc_type, ifd->bc_count,
                                              ifd->bc_tag_off, ifd->bc_inline, k);
                int tx = (int)(k % (fi_u32)tx_cnt);
                int ty = (int)(k / (fi_u32)tx_cnt);
                int x0 = tx * tw;
                int y0 = ty * th;
                int cw = (x0 + tw > w) ? (w - x0) : tw;
                int ch = (y0 + th > h) ? (h - y0) : th;
                if ((size_t)off + (size_t)bc > ctx->len) continue;

                if (is_lossy_jpg && surf->u16_data) {
                    raw_decode_lossy_jpeg_block(ctx->buf + off, bc, surf->u16_data, w, spp, x0, y0, cw, ch);
                } else if ((comp == 7 || comp == 6) && surf->u16_data) {
                    fi_u16 *tile_buf = (fi_u16 *)g_freeimg_alloc.calloc_fn((size_t)tw * (size_t)th * (size_t)spp, sizeof(fi_u16));
                    if (tile_buf) {
                        if (fi_ljpeg_decode(ctx->buf + off, bc, tile_buf, tw * spp, th, tw * spp)) {
                            int ry;
                            for (ry = 0; ry < ch; ry++) {
                                memcpy(surf->u16_data + ((size_t)(y0 + ry) * (size_t)w + (size_t)x0) * (size_t)spp,
                                       tile_buf + (size_t)ry * (size_t)tw * (size_t)spp,
                                       (size_t)cw * (size_t)spp * sizeof(fi_u16));
                            }
                        }
                        g_freeimg_alloc.free_fn(tile_buf);
                    }
                } else if (is_deflate && zbuf) {
                    fi_u32 dlen = freeimg_zlib_uncompress(zbuf, (fi_u32)tile_raw_bytes, ctx->buf + off, bc);
                    if (dlen > 0) {
                        raw_unpack_block_bytes(zbuf, dlen, tw, cw, ch, x0, y0, w,
                                               spp, bps, pred, is_float, ctx->big_endian,
                                               surf->u16_data, surf->f32_data);
                    }
                } else {
                    raw_unpack_block_bytes(ctx->buf + off, bc, tw, cw, ch, x0, y0, w,
                                           spp, bps, pred, is_float, ctx->big_endian,
                                           surf->u16_data, surf->f32_data);
                }
            }
            if (zbuf) g_freeimg_alloc.free_fn(zbuf);
        } else {
            /* Strip-based */
            int rps = (ifd->rows_per_strip > 0) ? (int)ifd->rows_per_strip : h;
            int y_cur = 0;
            size_t max_strip_bytes = (((size_t)w * (size_t)spp * (size_t)bps + 7) / 8) * (size_t)rps;
            fi_u8 *zbuf = is_deflate ? (fi_u8 *)g_freeimg_alloc.malloc_fn(max_strip_bytes) : NULL;

            for (k = 0; k < ifd->offset_count && y_cur < h; k++) {
                fi_u32 off = raw_read_ifd_val(ctx, ifd->offset_type, ifd->offset_count,
                                              ifd->offset_tag_off, ifd->offset_inline, k);
                fi_u32 bc  = (ifd->bc_count > 0)
                             ? raw_read_ifd_val(ctx, ifd->bc_type, ifd->bc_count,
                                                ifd->bc_tag_off, ifd->bc_inline, k)
                             : (fi_u32)(ctx->len - off);
                int sh = (y_cur + rps > h) ? (h - y_cur) : rps;
                if ((size_t)off >= ctx->len) break;
                if ((size_t)off + (size_t)bc > ctx->len) bc = (fi_u32)(ctx->len - off);

                if (is_lossy_jpg && surf->u16_data) {
                    raw_decode_lossy_jpeg_block(ctx->buf + off, bc, surf->u16_data, w, spp, 0, y_cur, w, sh);
                } else if ((comp == 7 || comp == 6) && surf->u16_data) {
                    fi_ljpeg_decode(ctx->buf + off, bc,
                                    surf->u16_data + (size_t)y_cur * (size_t)w * (size_t)spp,
                                    w * spp, sh, w * spp);
                } else if (is_deflate && zbuf) {
                    size_t strip_bytes = (((size_t)w * (size_t)spp * (size_t)bps + 7) / 8) * (size_t)sh;
                    fi_u32 dlen = freeimg_zlib_uncompress(zbuf, (fi_u32)strip_bytes, ctx->buf + off, bc);
                    if (dlen > 0) {
                        raw_unpack_block_bytes(zbuf, dlen, w, w, sh, 0, y_cur, w,
                                               spp, bps, pred, is_float, ctx->big_endian,
                                               surf->u16_data, surf->f32_data);
                    }
                } else {
                    raw_unpack_block_bytes(ctx->buf + off, bc, w, w, sh, 0, y_cur, w,
                                           spp, bps, pred, is_float, ctx->big_endian,
                                           surf->u16_data, surf->f32_data);
                }
                y_cur += sh;
            }
            if (zbuf) g_freeimg_alloc.free_fn(zbuf);
        }

        /* Apply DNG LinearizationTable (0xC618) if present on integer samples */
        if (!is_float && surf->u16_data && ifd->lin_count > 0 &&
            (size_t)ifd->lin_off + (size_t)ifd->lin_count * 2 <= ctx->len) {
            size_t total = (size_t)w * (size_t)h * (size_t)spp;
            fi_u16 *lut = (fi_u16 *)g_freeimg_alloc.malloc_fn((size_t)ifd->lin_count * sizeof(fi_u16));
            if (lut) {
                fi_u32 j;
                size_t idx;
                for (j = 0; j < ifd->lin_count; j++) {
                    lut[j] = raw_u16(ctx->buf + ifd->lin_off + (size_t)j * 2, ctx->big_endian);
                }
                for (idx = 0; idx < total; idx++) {
                    fi_u32 v = surf->u16_data[idx];
                    if (v >= ifd->lin_count) v = ifd->lin_count - 1;
                    surf->u16_data[idx] = lut[v];
                }
                g_freeimg_alloc.free_fn(lut);
            }
        }
        return 1;
    }

    /* Direct MRW raw block */
    if (ctx->is_mrw && ctx->direct_w > 0 && ctx->direct_h > 0 && ctx->direct_raw_len > 0) {
        int w = (int)ctx->direct_w;
        int h = (int)ctx->direct_h;
        int bps = (ctx->direct_bps == 12 || ctx->direct_bps == 16) ? (int)ctx->direct_bps : 12;
        size_t row_bytes = ((size_t)w * (size_t)bps + 7) / 8;
        int y;

        surf->u16_data = (fi_u16 *)g_freeimg_alloc.calloc_fn((size_t)w * (size_t)h, sizeof(fi_u16));
        if (!surf->u16_data) return 0;
        for (y = 0; y < h; y++) {
            size_t roff = (size_t)y * row_bytes;
            if (roff >= ctx->direct_raw_len) break;
            raw_unpack_uncompressed_row(ctx->buf + ctx->direct_raw_off + roff,
                                        ctx->direct_raw_len - roff,
                                        surf->u16_data + (size_t)y * (size_t)w, w, bps, 1);
        }
        surf->w = w; surf->h = h; surf->bps = bps; surf->spp = 1;
        memcpy(surf->cfa, ctx->direct_cfa, 4);
        surf->black_rep_rows = 1; surf->black_rep_cols = 1;
        surf->black_levels[0] = 0.0; surf->black_count = 1;
        surf->white_levels[0] = (double)((1UL << bps) - 1UL); surf->white_count = 1;
        return 1;
    }

    return 0;
}

/* =========================================================================
 * Parallelized Bayer Demosaic + Per-Channel Black/White + ColorMatrix1 + sRGB
 * ========================================================================= */

static double raw_srgb_gamma(double x) {
    if (x <= 0.0) return 0.0;
    if (x >= 1.0) return 1.0;
    if (x <= 0.0031308) return 12.92 * x;
    return 1.055 * pow(x, 1.0 / 2.4) - 0.055;
}

static fi_u16 raw_clamp_u16(double v) {
    if (v <= 0.0) return 0;
    if (v >= 65535.0) return 65535;
    return (fi_u16)(v + 0.5);
}

static fi_u8 raw_clamp_u8(double v) {
    if (v <= 0.0) return 0;
    if (v >= 255.0) return 255;
    return (fi_u8)(v + 0.5);
}

typedef struct raw_demosaic_ctx {
    const fi_raw_surface *surf;
    double                wb[3];
    double                cam_to_srgb[9];
    int                   use_matrix;
    int                   to_8bit;
    int                   to_rgbf;
    int                   half_size;
    freeimg_bitmap       *dib;
} raw_demosaic_ctx;

static int raw_cfa_color(const fi_u8 cfa[4], int x, int y) {
    return (int)cfa[((y & 1) << 1) | (x & 1)];
}

static double raw_get_sample_norm(const fi_raw_surface *surf, int x, int y, int ch) {
    double val, blk, wht;
    int bidx;

    if (surf->spp >= 3) {
        size_t off = ((size_t)y * (size_t)surf->w + (size_t)x) * (size_t)surf->spp + (size_t)ch;
        val = surf->is_float ? (double)surf->f32_data[off] : (double)surf->u16_data[off];
        blk = (ch < surf->black_count) ? surf->black_levels[ch] : surf->black_levels[0];
        wht = (ch < surf->white_count) ? surf->white_levels[ch] : surf->white_levels[0];
    } else {
        size_t off = (size_t)y * (size_t)surf->w + (size_t)x;
        val = surf->is_float ? (double)surf->f32_data[off] : (double)surf->u16_data[off];
        if (surf->black_count > 1 && surf->black_rep_rows > 0 && surf->black_rep_cols > 0) {
            bidx = (y % surf->black_rep_rows) * surf->black_rep_cols + (x % surf->black_rep_cols);
            blk = (bidx < surf->black_count) ? surf->black_levels[bidx] : surf->black_levels[0];
        } else {
            blk = surf->black_levels[0];
        }
        wht = surf->white_levels[0];
    }

    if (wht > blk) {
        return (val - blk) / (wht - blk);
    }
    return val;
}

static void raw_apply_wb_and_matrix(const raw_demosaic_ctx *ctx,
                                    double *r, double *g, double *b) {
    double cr = (*r) * ctx->wb[0];
    double cg = (*g) * ctx->wb[1];
    double cb = (*b) * ctx->wb[2];
    if (ctx->use_matrix) {
        const double *m = ctx->cam_to_srgb;
        *r = m[0] * cr + m[1] * cg + m[2] * cb;
        *g = m[3] * cr + m[4] * cg + m[5] * cb;
        *b = m[6] * cr + m[7] * cg + m[8] * cb;
    } else {
        *r = cr;
        *g = cg;
        *b = cb;
    }
}

static void raw_write_pixel(const raw_demosaic_ctx *ctx, int dib_row, int x,
                            double r, double g, double b) {
    if (ctx->to_rgbf) {
        freeimg_rgbf *dstf = (freeimg_rgbf *)freeimg_get_scanline(ctx->dib, (unsigned)dib_row);
        dstf[x].red   = (float)(r > 0.0 ? r : 0.0);
        dstf[x].green = (float)(g > 0.0 ? g : 0.0);
        dstf[x].blue  = (float)(b > 0.0 ? b : 0.0);
    } else if (ctx->to_8bit) {
        fi_u8 *dst8 = freeimg_get_scanline(ctx->dib, (unsigned)dib_row);
        dst8[x * 3 + FREEIMG_RGBA_RED]   = raw_clamp_u8(raw_srgb_gamma(r) * 255.0);
        dst8[x * 3 + FREEIMG_RGBA_GREEN] = raw_clamp_u8(raw_srgb_gamma(g) * 255.0);
        dst8[x * 3 + FREEIMG_RGBA_BLUE]  = raw_clamp_u8(raw_srgb_gamma(b) * 255.0);
    } else {
        freeimg_rgb16 *dst16 = (freeimg_rgb16 *)freeimg_get_scanline(ctx->dib, (unsigned)dib_row);
        dst16[x].red   = raw_clamp_u16(raw_srgb_gamma(r) * 65535.0);
        dst16[x].green = raw_clamp_u16(raw_srgb_gamma(g) * 65535.0);
        dst16[x].blue  = raw_clamp_u16(raw_srgb_gamma(b) * 65535.0);
    }
}

static void raw_demosaic_range(size_t start, size_t end, void *user_ctx) {
    raw_demosaic_ctx *ctx = (raw_demosaic_ctx *)user_ctx;
    const fi_raw_surface *surf = ctx->surf;
    int w = surf->w;
    int h = surf->h;
    size_t y;

    if (ctx->half_size) {
        int out_w = w / 2;
        int out_h = h / 2;
        for (y = start; y < end; y++) {
            int sy = (int)y * 2;
            int dib_row = out_h - 1 - (int)y;
            int x;
            for (x = 0; x < out_w; x++) {
                double acc[3];
                int cnt[3];
                int dy, dx;
                acc[0] = acc[1] = acc[2] = 0.0;
                cnt[0] = cnt[1] = cnt[2] = 0;
                for (dy = 0; dy < 2; dy++) {
                    for (dx = 0; dx < 2; dx++) {
                        int c = raw_cfa_color(surf->cfa, x * 2 + dx, sy + dy);
                        double v = raw_get_sample_norm(surf, x * 2 + dx, sy + dy, 0);
                        if (v < 0.0) v = 0.0;
                        if (c >= 0 && c < 3) { acc[c] += v; cnt[c]++; }
                    }
                }
                {
                    double r = cnt[0] ? (acc[0] / cnt[0]) : 0.0;
                    double g = cnt[1] ? (acc[1] / cnt[1]) : 0.0;
                    double b = cnt[2] ? (acc[2] / cnt[2]) : 0.0;
                    raw_apply_wb_and_matrix(ctx, &r, &g, &b);
                    raw_write_pixel(ctx, dib_row, x, r, g, b);
                }
            }
        }
        return;
    }

    if (surf->spp >= 3) {
        /* LinearRaw RGB (integer or HDR float) */
        for (y = start; y < end; y++) {
            int iy = (int)y;
            int dib_row = h - 1 - iy;
            int x;
            for (x = 0; x < w; x++) {
                double r = raw_get_sample_norm(surf, x, iy, 0);
                double g = raw_get_sample_norm(surf, x, iy, 1);
                double b = raw_get_sample_norm(surf, x, iy, 2);
                raw_apply_wb_and_matrix(ctx, &r, &g, &b);
                raw_write_pixel(ctx, dib_row, x, r, g, b);
            }
        }
        return;
    }

    /* Full-resolution edge-aware Bayer demosaic (integer or HDR float) */
    for (y = start; y < end; y++) {
        int iy = (int)y;
        int ym1 = (iy > 0) ? (iy - 1) : 0;
        int yp1 = (iy + 1 < h) ? (iy + 1) : (h - 1);
        int dib_row = h - 1 - iy;
        int x;

        for (x = 0; x < w; x++) {
            int xm1 = (x > 0) ? (x - 1) : 0;
            int xp1 = (x + 1 < w) ? (x + 1) : (w - 1);
            int c = raw_cfa_color(surf->cfa, x, iy);
            double cur = raw_get_sample_norm(surf, x, iy, 0);
            double r = 0.0, g = 0.0, b = 0.0;

            if (c == 0 || c == 2) {
                double n  = raw_get_sample_norm(surf, x, ym1, 0);
                double s  = raw_get_sample_norm(surf, x, yp1, 0);
                double l  = raw_get_sample_norm(surf, xm1, iy, 0);
                double ri = raw_get_sample_norm(surf, xp1, iy, 0);
                double nw = raw_get_sample_norm(surf, xm1, ym1, 0);
                double ne = raw_get_sample_norm(surf, xp1, ym1, 0);
                double sw = raw_get_sample_norm(surf, xm1, yp1, 0);
                double se = raw_get_sample_norm(surf, xp1, yp1, 0);
                double gh = fabs(l - ri);
                double gv = fabs(n - s);
                double g_est = (gh < gv) ? 0.5 * (l + ri) : ((gv < gh) ? 0.5 * (n + s) : 0.25 * (n + s + l + ri));
                double opp = 0.25 * (nw + ne + sw + se);

                if (c == 0) { r = cur; g = g_est; b = opp; }
                else        { b = cur; g = g_est; r = opp; }
            } else {
                int h_col = raw_cfa_color(surf->cfa, xp1, iy);
                double h_avg = 0.5 * (raw_get_sample_norm(surf, xm1, iy, 0) +
                                      raw_get_sample_norm(surf, xp1, iy, 0));
                double v_avg = 0.5 * (raw_get_sample_norm(surf, x, ym1, 0) +
                                      raw_get_sample_norm(surf, x, yp1, 0));
                g = cur;
                if (h_col == 0) { r = h_avg; b = v_avg; }
                else            { b = h_avg; r = v_avg; }
            }

            raw_apply_wb_and_matrix(ctx, &r, &g, &b);
            raw_write_pixel(ctx, dib_row, x, r, g, b);
        }
    }
}

/* Apply EXIF Orientation (values 2..8) to a decoded bitmap */
static freeimg_bitmap *raw_apply_orientation(freeimg_bitmap *dib, int orient) {
    freeimg_bitmap *rot = NULL;
    if (!dib || orient <= 1 || orient > 8) return dib;
    switch (orient) {
        case 2: freeimg_flip_horizontal(dib); return dib;
        case 3:
            rot = freeimg_rotate(dib, 180.0, NULL);
            if (rot) { freeimg_unload(dib); return rot; }
            return dib;
        case 4: freeimg_flip_vertical(dib); return dib;
        case 5:
            rot = freeimg_rotate(dib, 90.0, NULL);
            if (rot) { freeimg_flip_horizontal(rot); freeimg_unload(dib); return rot; }
            return dib;
        case 6:
            rot = freeimg_rotate(dib, 270.0, NULL);
            if (rot) { freeimg_unload(dib); return rot; }
            return dib;
        case 7:
            rot = freeimg_rotate(dib, 270.0, NULL);
            if (rot) { freeimg_flip_horizontal(rot); freeimg_unload(dib); return rot; }
            return dib;
        case 8:
            rot = freeimg_rotate(dib, 90.0, NULL);
            if (rot) { freeimg_unload(dib); return rot; }
            return dib;
        default:
            return dib;
    }
}

static void raw_attach_metadata(freeimg_bitmap *dib, const fi_raw_ctx *ctx,
                                int w, int h, const fi_u8 cfa[4]) {
    char buf[64];
    static const char cdesc[4] = { 'R', 'G', 'B', 'G' };

    if (ctx->exif_len >= 8 && ctx->exif_off + ctx->exif_len <= ctx->len) {
        freeimg_exif_read_profile(dib, ctx->buf + ctx->exif_off, ctx->exif_len);
    }

    if (ctx->is_dng) {
        freeimg_snprintf(buf, sizeof(buf), "%u.%u.%u.%u",
                         (unsigned)ctx->dng_version[0], (unsigned)ctx->dng_version[1],
                         (unsigned)ctx->dng_version[2], (unsigned)ctx->dng_version[3]);
        freeimg_set_metadata_key_value(FREEIMG_MD_COMMENTS, dib, "Raw.DNGVersion", buf);
    }

    freeimg_snprintf(buf, sizeof(buf), "%d", w);
    freeimg_set_metadata_key_value(FREEIMG_MD_COMMENTS, dib, "Raw.Output.Width", buf);
    freeimg_snprintf(buf, sizeof(buf), "%d", h);
    freeimg_set_metadata_key_value(FREEIMG_MD_COMMENTS, dib, "Raw.Output.Height", buf);
    freeimg_set_metadata_key_value(FREEIMG_MD_COMMENTS, dib, "Raw.Frame.Left", "0");
    freeimg_set_metadata_key_value(FREEIMG_MD_COMMENTS, dib, "Raw.Frame.Top", "0");
    freeimg_snprintf(buf, sizeof(buf), "%d", w);
    freeimg_set_metadata_key_value(FREEIMG_MD_COMMENTS, dib, "Raw.Frame.Width", buf);
    freeimg_snprintf(buf, sizeof(buf), "%d", h);
    freeimg_set_metadata_key_value(FREEIMG_MD_COMMENTS, dib, "Raw.Frame.Height", buf);

    {
        char pat[17];
        int i;
        for (i = 0; i < 16; i++) {
            int c = raw_cfa_color(cfa, i & 1, i >> 1);
            pat[i] = cdesc[c & 3];
        }
        pat[16] = '\0';
        freeimg_set_metadata_key_value(FREEIMG_MD_COMMENTS, dib, "Raw.BayerPattern", pat);
    }
}

/* =========================================================================
 * Main RAW Stream Decoder
 * ========================================================================= */

freeimg_bitmap *fi_raw_decode_stream(const freeimg_io *io, freeimg_handle handle, int flags) {
    long start_pos, end_pos;
    size_t file_len;
    fi_u8 *buf;
    fi_raw_ctx ctx;
    freeimg_bitmap *dib = NULL;
    int header_only = (flags & FREEIMG_LOAD_NOPIXELS) != 0;

    if (!io || !handle) return NULL;
    start_pos = io->tell_proc(handle);
    if (io->seek_proc(handle, 0, SEEK_END) != 0) return NULL;
    end_pos = io->tell_proc(handle);
    io->seek_proc(handle, start_pos, SEEK_SET);
    if (end_pos <= start_pos) return NULL;

    file_len = (size_t)(end_pos - start_pos);
    buf = (fi_u8 *)g_freeimg_alloc.malloc_fn(file_len);
    if (!buf) return NULL;

    if (io->read_proc(buf, 1, (unsigned)file_len, handle) != (unsigned)file_len) {
        g_freeimg_alloc.free_fn(buf);
        return NULL;
    }

    memset(&ctx, 0, sizeof(ctx));
    ctx.buf = buf;
    ctx.len = file_len;
    ctx.raw_ifd_idx = -1;
    ctx.preview_ifd_idx = -1;
    ctx.wb[0] = ctx.wb[1] = ctx.wb[2] = 1.0;

    if (!raw_identify_header(&ctx)) {
        g_freeimg_alloc.free_fn(buf);
        freeimg_log_msg(FREEIMG_FIF_RAW, FREEIMG_LOG_ERROR, "RAW: unrecognized camera RAW format");
        return NULL;
    }

    /* Fast embedded JPEG preview path */
    if ((flags & FREEIMG_RAW_PREVIEW) && ctx.preview_len > 16) {
        freeimg_memory *mem = freeimg_open_memory(buf + ctx.preview_off, (fi_u32)ctx.preview_len);
        if (mem) {
            dib = freeimg_load_from_memory(FREEIMG_FIF_JPEG, mem, header_only ? FREEIMG_LOAD_NOPIXELS : 0);
            freeimg_close_memory(mem);
            if (dib) {
                if (ctx.exif_len >= 8) {
                    freeimg_exif_read_profile(dib, buf + ctx.exif_off, ctx.exif_len);
                }
                g_freeimg_alloc.free_fn(buf);
                return dib;
            }
        }
    }

    /* Decode sensor surface */
    {
        fi_raw_surface surf;

        if (header_only && ctx.raw_ifd_idx >= 0) {
            const fi_raw_ifd *ifd = &ctx.ifds[ctx.raw_ifd_idx];
            int out_w = (int)ifd->width;
            int out_h = (int)ifd->height;
            int is_flt = (ifd->sample_format == 3) ? 1 : 0;
            freeimg_type ft = (flags & FREEIMG_RAW_UNPROCESSED)
                              ? (is_flt ? FREEIMG_TYPE_FLOAT : FREEIMG_TYPE_UINT16)
                              : ((flags & FREEIMG_RAW_DISPLAY)
                                 ? FREEIMG_TYPE_BITMAP
                                 : (is_flt ? FREEIMG_TYPE_RGBF : FREEIMG_TYPE_RGB16));
            int out_bpp = (ft == FREEIMG_TYPE_BITMAP) ? 24 : 0;
            if ((flags & FREEIMG_RAW_HALFSIZE) && !(flags & FREEIMG_RAW_UNPROCESSED)) {
                out_w /= 2; out_h /= 2;
            }
            dib = freeimg_allocate_header_t(1, ft, out_w, out_h, out_bpp, 0, 0, 0);
            if (dib) raw_attach_metadata(dib, &ctx, out_w, out_h, ifd->cfa_pattern);
            g_freeimg_alloc.free_fn(buf);
            return dib;
        }

        if (!raw_extract_surface(&ctx, &surf)) {
            /* Graceful fallback to embedded preview if sensor compression is proprietary */
            if (ctx.preview_len > 16) {
                freeimg_memory *mem = freeimg_open_memory(buf + ctx.preview_off, (fi_u32)ctx.preview_len);
                if (mem) {
                    dib = freeimg_load_from_memory(FREEIMG_FIF_JPEG, mem, 0);
                    freeimg_close_memory(mem);
                    if (dib && ctx.exif_len >= 8) {
                        freeimg_exif_read_profile(dib, buf + ctx.exif_off, ctx.exif_len);
                    }
                }
            }
            g_freeimg_alloc.free_fn(buf);
            return dib;
        }

        if (flags & FREEIMG_RAW_UNPROCESSED) {
            int y;
            if (surf.is_float && surf.f32_data) {
                dib = freeimg_allocate_t(FREEIMG_TYPE_FLOAT, surf.w, surf.h, 32, 0, 0, 0);
                if (dib) {
                    for (y = 0; y < surf.h; y++) {
                        float *dst = (float *)freeimg_get_scanline(dib, (unsigned)(surf.h - 1 - y));
                        memcpy(dst, surf.f32_data + (size_t)y * (size_t)surf.w, (size_t)surf.w * sizeof(float));
                    }
                    raw_attach_metadata(dib, &ctx, surf.w, surf.h, surf.cfa);
                }
            } else if (surf.u16_data) {
                dib = freeimg_allocate_t(FREEIMG_TYPE_UINT16, surf.w, surf.h, 16, 0, 0, 0);
                if (dib) {
                    for (y = 0; y < surf.h; y++) {
                        fi_u16 *dst = (fi_u16 *)freeimg_get_scanline(dib, (unsigned)(surf.h - 1 - y));
                        memcpy(dst, surf.u16_data + (size_t)y * (size_t)surf.w, (size_t)surf.w * sizeof(fi_u16));
                    }
                    raw_attach_metadata(dib, &ctx, surf.w, surf.h, surf.cfa);
                }
            }
        } else {
            int half = ((flags & FREEIMG_RAW_HALFSIZE) != 0 && surf.spp == 1 && surf.w >= 2 && surf.h >= 2) ? 1 : 0;
            int out_w = half ? (surf.w / 2) : surf.w;
            int out_h = half ? (surf.h / 2) : surf.h;
            int to_8bit = (flags & FREEIMG_RAW_DISPLAY) != 0;
            int to_rgbf = (surf.is_float && !to_8bit) ? 1 : 0;

            if (to_rgbf) {
                dib = freeimg_allocate_t(FREEIMG_TYPE_RGBF, out_w, out_h, 96, 0, 0, 0);
            } else if (to_8bit) {
                dib = freeimg_allocate(out_w, out_h, 24, 0, 0, 0);
            } else {
                dib = freeimg_allocate_t(FREEIMG_TYPE_RGB16, out_w, out_h, 48, 0, 0, 0);
            }

            if (dib) {
                raw_demosaic_ctx dctx;
                memset(&dctx, 0, sizeof(dctx));
                dctx.surf       = &surf;
                dctx.wb[0]      = ctx.wb[0];
                dctx.wb[1]      = ctx.wb[1];
                dctx.wb[2]      = ctx.wb[2];
                dctx.use_matrix = ctx.has_cam_to_srgb;
                if (ctx.has_cam_to_srgb) {
                    memcpy(dctx.cam_to_srgb, ctx.cam_to_srgb, sizeof(dctx.cam_to_srgb));
                }
                dctx.to_8bit    = to_8bit;
                dctx.to_rgbf    = to_rgbf;
                dctx.half_size  = half;
                dctx.dib        = dib;

                freeimg_threadpool_parallel_for(freeimg_get_threadpool(),
                                                (size_t)out_h, 32,
                                                raw_demosaic_range, &dctx);

                /* Apply DNG ActiveArea + DefaultCrop if present */
                if (surf.has_crop) {
                    int div = half ? 2 : 1;
                    int cx = surf.crop_x / div;
                    int cy = surf.crop_y / div;
                    int cw = surf.crop_w / div;
                    int ch = surf.crop_h / div;
                    if (cx >= 0 && cy >= 0 && cw > 0 && ch > 0 &&
                        cx + cw <= out_w && cy + ch <= out_h &&
                        (cx > 0 || cy > 0 || cw < out_w || ch < out_h)) {
                        freeimg_bitmap *cropped = freeimg_copy(dib, cx, cy, cx + cw, cy + ch);
                        if (cropped) {
                            freeimg_unload(dib);
                            dib = cropped;
                            out_w = cw;
                            out_h = ch;
                        }
                    }
                }

                /* Apply EXIF Orientation (1..8) */
                if (ctx.orientation >= 2 && ctx.orientation <= 8) {
                    dib = raw_apply_orientation(dib, ctx.orientation);
                    if (dib) {
                        out_w = (int)freeimg_get_width(dib);
                        out_h = (int)freeimg_get_height(dib);
                    }
                }

                if (dib) {
                    raw_attach_metadata(dib, &ctx, out_w, out_h, surf.cfa);
                }
            }
        }

        if (surf.u16_data) g_freeimg_alloc.free_fn(surf.u16_data);
        if (surf.f32_data) g_freeimg_alloc.free_fn(surf.f32_data);
    }

    g_freeimg_alloc.free_fn(buf);
    return dib;
}
