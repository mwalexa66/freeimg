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
 * @file fi_avif.c
 * @brief AVIF (AV1 Image File Format) plugin combining:
 *        - Full spec-compliant AV1 decoding via vendored pure-C dav1d 1.6.0
 *          (8/10/12-bit, 4:0:0/4:2:0/4:2:2/4:4:4, single & tiled grids, alpha,
 *           clap/irot/imir, ICC, EXIF 2.32 + GPS, XMP).
 *        - Pure-C AV1 still-image intra encoder (exact lossless 4x4 WHT and
 *          closed-loop lossy 8x8/4x4 DCT with DC/V/H/Paeth prediction and
 *          adaptive Daala/MSAC entropy coding sharing dav1d's exact spec CDFs).
 */

#include "config.h"

#include "../freeimg_plugin.h"
#include "../freeimg_avif.h"
#include "../freeimg_alloc.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_exif.h"
#include "../freeimg_log.h"
#include "../freeimg_metadata.h"
#include "../freeimg_toolkit.h"

#include "dav1d/dav1d.h"
#include "src/cdf.h"
#include "src/dequant_tables.h"
#include "src/env.h"
#include "src/itx_1d.h"
#include "src/levels.h"
#include "src/scan.h"
#include "src/tables.h"

#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * Plugin Metadata Callbacks
 * ========================================================================= */

static const char *fi_avif_format(void) { return "AVIF"; }
static const char *fi_avif_desc(void)   { return "AV1 Image File Format"; }
static const char *fi_avif_ext(void)    { return "avif"; }
static const char *fi_avif_mime(void)   { return "image/avif"; }

static int fi_avif_supports_bpp(int bpp) {
    return (bpp == 8 || bpp == 24 || bpp == 32);
}

static int fi_avif_supports_type(freeimg_type t) {
    return (t == FREEIMG_TYPE_BITMAP || t == FREEIMG_TYPE_UINT16 ||
            t == FREEIMG_TYPE_RGB16  || t == FREEIMG_TYPE_RGBA16);
}

static int fi_avif_supports_icc(void)   { return 1; }
static int fi_avif_supports_nopix(void) { return 1; }

static int fi_avif_validate(const freeimg_io *io, freeimg_handle handle) {
    return fi_avif_validate_stream(io, handle);
}

/* =========================================================================
 * dav1d AV1 Decoder Integration (Zero stderr, 100% g_freeimg_alloc)
 * ========================================================================= */

static void fi_dav1d_log_cb(void *cookie, const char *fmt, va_list ap) {
    (void)cookie;
    freeimg_log_vmsg(FREEIMG_FIF_AVIF, FREEIMG_LOG_WARNING, fmt, ap);
}

static void fi_dav1d_noop_free(const uint8_t *buf, void *cookie) {
    (void)buf;
    (void)cookie;
}

static int fi_dav1d_decode_obu(const fi_u8 *obu, size_t obu_len, Dav1dPicture *out_pic) {
    Dav1dSettings settings;
    Dav1dContext *ctx = NULL;
    Dav1dData data;
    int rc, got = 0;

    memset(out_pic, 0, sizeof(*out_pic));
    dav1d_default_settings(&settings);
    settings.n_threads       = 1;
    settings.max_frame_delay = 1;
    settings.apply_grain     = 1;
    settings.logger.callback = fi_dav1d_log_cb;
    settings.logger.cookie   = NULL;

    if (dav1d_open(&ctx, &settings) < 0 || !ctx) {
        return 0;
    }

    memset(&data, 0, sizeof(data));
    if (dav1d_data_wrap(&data, obu, obu_len, fi_dav1d_noop_free, NULL) < 0) {
        dav1d_close(&ctx);
        return 0;
    }

    while (data.sz > 0) {
        rc = dav1d_send_data(ctx, &data);
        if (rc < 0 && rc != DAV1D_ERR(EAGAIN)) {
            dav1d_data_unref(&data);
            dav1d_close(&ctx);
            return 0;
        }
        rc = dav1d_get_picture(ctx, out_pic);
        if (rc == 0) {
            got = 1;
            break;
        }
        if (rc != DAV1D_ERR(EAGAIN)) {
            dav1d_data_unref(&data);
            dav1d_close(&ctx);
            return 0;
        }
    }

    if (data.sz > 0) dav1d_data_unref(&data);

    /* Drain final frame from dav1d */
    if (!got) {
        for (;;) {
            rc = dav1d_get_picture(ctx, out_pic);
            if (rc == 0) { got = 1; break; }
            if (rc != DAV1D_ERR(EAGAIN)) break;
            break;
        }
    }

    dav1d_close(&ctx);
    return got;
}

typedef struct avif_decoded_plane {
    fi_u8 *p[3];
    size_t stride[2];
    int    w;
    int    h;
    int    bpc;
    int    layout;     /* 0=400, 1=420, 2=422, 3=444 */
    int    matrix;
    int    full_range;
} avif_decoded_plane;

static void avif_free_decoded_plane(avif_decoded_plane *dp) {
    int i;
    for (i = 0; i < 3; i++) {
        if (dp->p[i]) {
            g_freeimg_alloc.free_fn(dp->p[i]);
            dp->p[i] = NULL;
        }
    }
}

static int avif_dav1d_layout_to_int(enum Dav1dPixelLayout l) {
    switch (l) {
        case DAV1D_PIXEL_LAYOUT_I400: return 0;
        case DAV1D_PIXEL_LAYOUT_I420: return 1;
        case DAV1D_PIXEL_LAYOUT_I422: return 2;
        case DAV1D_PIXEL_LAYOUT_I444: return 3;
        default: return 1;
    }
}

static int avif_decode_plane_item(const fi_avif_plane_item *item, avif_decoded_plane *out) {
    Dav1dPicture pic;
    int bpp_bytes, ss_x, ss_y, c;
    int out_w, out_h, uv_w, uv_h;

    memset(out, 0, sizeof(*out));
    if (!item || !item->present || item->tile_count == 0) return 0;

    if (!item->is_grid) {
        int y;
        if (!fi_dav1d_decode_obu(item->tiles[0].data, item->tiles[0].size, &pic)) {
            return 0;
        }
        out->w          = pic.p.w;
        out->h          = pic.p.h;
        out->bpc        = pic.p.bpc;
        out->layout     = avif_dav1d_layout_to_int(pic.p.layout);
        out->matrix     = (int)pic.seq_hdr->mtrx;
        out->full_range = pic.seq_hdr->color_range ? 1 : 0;

        bpp_bytes = (out->bpc > 8) ? 2 : 1;
        ss_x = (out->layout == 1 || out->layout == 2) ? 1 : 0;
        ss_y = (out->layout == 1) ? 1 : 0;
        uv_w = (out->w + ss_x) >> ss_x;
        uv_h = (out->h + ss_y) >> ss_y;

        out->stride[0] = (size_t)out->w * (size_t)bpp_bytes;
        out->stride[1] = (size_t)uv_w * (size_t)bpp_bytes;
        out->p[0] = (fi_u8 *)g_freeimg_alloc.malloc_fn(out->stride[0] * (size_t)out->h);
        if (!out->p[0]) { dav1d_picture_unref(&pic); return 0; }
        for (y = 0; y < out->h; y++) {
            memcpy(out->p[0] + (size_t)y * out->stride[0],
                   (const fi_u8 *)pic.data[0] + (ptrdiff_t)y * pic.stride[0],
                   out->stride[0]);
        }
        if (out->layout != 0 && pic.data[1] && pic.data[2]) {
            out->p[1] = (fi_u8 *)g_freeimg_alloc.malloc_fn(out->stride[1] * (size_t)uv_h);
            out->p[2] = (fi_u8 *)g_freeimg_alloc.malloc_fn(out->stride[1] * (size_t)uv_h);
            if (!out->p[1] || !out->p[2]) {
                dav1d_picture_unref(&pic);
                avif_free_decoded_plane(out);
                return 0;
            }
            for (y = 0; y < uv_h; y++) {
                memcpy(out->p[1] + (size_t)y * out->stride[1],
                       (const fi_u8 *)pic.data[1] + (ptrdiff_t)y * pic.stride[1],
                       out->stride[1]);
                memcpy(out->p[2] + (size_t)y * out->stride[1],
                       (const fi_u8 *)pic.data[2] + (ptrdiff_t)y * pic.stride[1],
                       out->stride[1]);
            }
        }
        dav1d_picture_unref(&pic);
        return 1;
    }

    /* Tiled grid AVIF: decode all rows * cols tiles and stitch into canvas */
    {
        fi_u32 r, col;
        int tile_w = 0, tile_h = 0;

        for (r = 0; r < item->grid_rows; r++) {
            for (col = 0; col < item->grid_cols; col++) {
                size_t tidx = (size_t)r * (size_t)item->grid_cols + (size_t)col;
                int x0, y0, cw, ch, y;

                if (!fi_dav1d_decode_obu(item->tiles[tidx].data, item->tiles[tidx].size, &pic)) {
                    avif_free_decoded_plane(out);
                    return 0;
                }
                if (r == 0 && col == 0) {
                    tile_w = pic.p.w;
                    tile_h = pic.p.h;
                    out_w  = (item->output_w > 0) ? (int)item->output_w : (tile_w * (int)item->grid_cols);
                    out_h  = (item->output_h > 0) ? (int)item->output_h : (tile_h * (int)item->grid_rows);
                    out->w = out_w;
                    out->h = out_h;
                    out->bpc = pic.p.bpc;
                    out->layout = avif_dav1d_layout_to_int(pic.p.layout);
                    out->matrix = (int)pic.seq_hdr->mtrx;
                    out->full_range = pic.seq_hdr->color_range ? 1 : 0;

                    bpp_bytes = (out->bpc > 8) ? 2 : 1;
                    ss_x = (out->layout == 1 || out->layout == 2) ? 1 : 0;
                    ss_y = (out->layout == 1) ? 1 : 0;
                    uv_w = (out_w + ss_x) >> ss_x;
                    uv_h = (out_h + ss_y) >> ss_y;
                    out->stride[0] = (size_t)out_w * (size_t)bpp_bytes;
                    out->stride[1] = (size_t)uv_w * (size_t)bpp_bytes;
                    out->p[0] = (fi_u8 *)g_freeimg_alloc.calloc_fn((size_t)out_h, out->stride[0]);
                    if (!out->p[0]) { dav1d_picture_unref(&pic); return 0; }
                    if (out->layout != 0) {
                        out->p[1] = (fi_u8 *)g_freeimg_alloc.calloc_fn((size_t)uv_h, out->stride[1]);
                        out->p[2] = (fi_u8 *)g_freeimg_alloc.calloc_fn((size_t)uv_h, out->stride[1]);
                        if (!out->p[1] || !out->p[2]) {
                            dav1d_picture_unref(&pic);
                            avif_free_decoded_plane(out);
                            return 0;
                        }
                    }
                } else {
                    bpp_bytes = (out->bpc > 8) ? 2 : 1;
                    ss_x = (out->layout == 1 || out->layout == 2) ? 1 : 0;
                    ss_y = (out->layout == 1) ? 1 : 0;
                    uv_w = (out->w + ss_x) >> ss_x;
                    uv_h = (out->h + ss_y) >> ss_y;
                }

                x0 = (int)col * tile_w;
                y0 = (int)r * tile_h;
                cw = (x0 + pic.p.w > out->w) ? (out->w - x0) : pic.p.w;
                ch = (y0 + pic.p.h > out->h) ? (out->h - y0) : pic.p.h;
                if (cw > 0 && ch > 0 && pic.p.bpc == out->bpc) {
                    for (y = 0; y < ch; y++) {
                        memcpy(out->p[0] + (size_t)(y0 + y) * out->stride[0] + (size_t)x0 * (size_t)bpp_bytes,
                               (const fi_u8 *)pic.data[0] + (ptrdiff_t)y * pic.stride[0],
                               (size_t)cw * (size_t)bpp_bytes);
                    }
                    if (out->layout != 0 && pic.data[1] && pic.data[2]) {
                        int cx0 = x0 >> ss_x;
                        int cy0 = y0 >> ss_y;
                        int t_cw = (pic.p.w + ss_x) >> ss_x;
                        int t_ch = (pic.p.h + ss_y) >> ss_y;
                        int ccw = (cx0 + t_cw > uv_w) ? (uv_w - cx0) : t_cw;
                        int cch = (cy0 + t_ch > uv_h) ? (uv_h - cy0) : t_ch;
                        for (c = 1; c <= 2; c++) {
                            for (y = 0; y < cch; y++) {
                                memcpy(out->p[c] + (size_t)(cy0 + y) * out->stride[1] + (size_t)cx0 * (size_t)bpp_bytes,
                                       (const fi_u8 *)pic.data[c] + (ptrdiff_t)y * pic.stride[1],
                                       (size_t)ccw * (size_t)bpp_bytes);
                            }
                        }
                    }
                }
                dav1d_picture_unref(&pic);
            }
        }
    }
    return 1;
}

static void fi_avif_attach_metadata(freeimg_bitmap *dib, const fi_avif_container *c) {
    if (c->icc.data && c->icc.size > 0) {
        freeimg_create_icc_profile(dib, c->icc.data, (fi_u32)c->icc.size);
    }
    if (c->exif.data && c->exif.size >= 8) {
        freeimg_exif_read_profile(dib, c->exif.data, c->exif.size);
    }
    if (c->xmp.data && c->xmp.size > 0) {
        freeimg_tag *tag = freeimg_create_tag();
        if (tag) {
            freeimg_set_tag_key(tag, "XMLPacket");
            freeimg_set_tag_id(tag, 0);
            freeimg_set_tag_type(tag, FREEIMG_MDT_BYTE);
            freeimg_set_tag_count(tag, (fi_u32)c->xmp.size);
            freeimg_set_tag_length(tag, (fi_u32)c->xmp.size);
            freeimg_set_tag_value(tag, c->xmp.data);
            freeimg_set_metadata(FREEIMG_MD_XMP, dib, "XMLPacket", tag);
            freeimg_delete_tag(tag);
        }
    }
}

static freeimg_bitmap *fi_avif_load(const freeimg_io *io, freeimg_handle handle,
                                    int page, int flags, void *data) {
    long start_pos, end_pos;
    size_t file_len;
    fi_u8 *buf;
    fi_avif_container cont;
    avif_decoded_plane col_pl, alp_pl;
    freeimg_bitmap *dib = NULL;
    int matrix, full_range;

    (void)page;
    (void)data;
    if (!io || !handle) return NULL;

    start_pos = io->tell_proc(handle);
    if (io->seek_proc(handle, 0L, SEEK_END) != 0) return NULL;
    end_pos = io->tell_proc(handle);
    io->seek_proc(handle, start_pos, SEEK_SET);
    if (end_pos <= start_pos) return NULL;

    file_len = (size_t)(end_pos - start_pos);
    buf = (fi_u8 *)g_freeimg_alloc.malloc_fn(file_len);
    if (!buf) return NULL;
    if (io->read_proc(buf, 1U, (unsigned int)file_len, handle) != (unsigned int)file_len) {
        g_freeimg_alloc.free_fn(buf);
        return NULL;
    }

    if (!fi_avif_demux(buf, file_len, &cont)) {
        g_freeimg_alloc.free_fn(buf);
        freeimg_log_msg(FREEIMG_FIF_AVIF, FREEIMG_LOG_ERROR, "AVIF: invalid ISOBMFF container");
        return NULL;
    }
    g_freeimg_alloc.free_fn(buf);

    if (flags & FREEIMG_LOAD_NOPIXELS) {
        int w = (int)cont.width;
        int h = (int)cont.height;
        freeimg_type ft = FREEIMG_TYPE_BITMAP;
        int bpp = cont.has_alpha ? 32 : (cont.is_monochrome ? 8 : 24);
        if (cont.bit_depth > 8) {
            ft = cont.has_alpha ? FREEIMG_TYPE_RGBA16
                                : (cont.is_monochrome ? FREEIMG_TYPE_UINT16 : FREEIMG_TYPE_RGB16);
            bpp = 0;
        }
        if (w > 0 && h > 0) {
            dib = freeimg_allocate_header_t(1, ft, w, h, bpp, 0, 0, 0);
            if (dib) fi_avif_attach_metadata(dib, &cont);
        }
        fi_avif_container_free(&cont);
        return dib;
    }

    memset(&col_pl, 0, sizeof(col_pl));
    memset(&alp_pl, 0, sizeof(alp_pl));
    if (!avif_decode_plane_item(&cont.color, &col_pl)) {
        fi_avif_container_free(&cont);
        freeimg_log_msg(FREEIMG_FIF_AVIF, FREEIMG_LOG_ERROR, "AVIF: dav1d failed to decode primary AV1 image");
        return NULL;
    }

    if (cont.has_alpha) {
        if (!avif_decode_plane_item(&cont.alpha, &alp_pl) ||
            alp_pl.w != col_pl.w || alp_pl.h != col_pl.h) {
            avif_free_decoded_plane(&alp_pl);
            cont.has_alpha = 0;
        }
    }

    /* Prefer container nclx if explicit, otherwise AV1 sequence header color config */
    matrix     = (cont.has_nclx && cont.matrix_coeffs != 2) ? (int)cont.matrix_coeffs : col_pl.matrix;
    full_range = cont.has_nclx ? cont.full_range : col_pl.full_range;
    if (matrix == 2) matrix = 1; /* Default unspecified to BT.709 */

    dib = fi_avif_planes_to_bitmap(col_pl.p[0], col_pl.p[1], col_pl.p[2],
                                   col_pl.stride[0], col_pl.stride[1],
                                   cont.has_alpha ? alp_pl.p[0] : NULL,
                                   cont.has_alpha ? alp_pl.stride[0] : 0,
                                   cont.has_alpha ? alp_pl.bpc : 8,
                                   col_pl.w, col_pl.h, col_pl.bpc, col_pl.layout,
                                   matrix, full_range, cont.alpha_premultiplied);

    avif_free_decoded_plane(&col_pl);
    avif_free_decoded_plane(&alp_pl);

    if (dib) {
        /* Apply MIAF transforms in spec order: clap -> irot -> imir */
        if (cont.clap.present) {
            int x0 = cont.clap.x_off;
            int y0 = cont.clap.y_off;
            int w0 = (int)freeimg_get_width(dib);
            int h0 = (int)freeimg_get_height(dib);
            if (x0 >= 0 && y0 >= 0 && cont.clap.width > 0 && cont.clap.height > 0 &&
                x0 + cont.clap.width <= w0 && y0 + cont.clap.height <= h0) {
                freeimg_bitmap *cropped = freeimg_copy(dib, x0, y0, x0 + cont.clap.width, y0 + cont.clap.height);
                if (cropped) {
                    freeimg_unload(dib);
                    dib = cropped;
                }
            }
        }
        if (cont.irot_angle == 90 || cont.irot_angle == 180 || cont.irot_angle == 270) {
            freeimg_bitmap *rot = freeimg_rotate(dib, (double)cont.irot_angle, NULL);
            if (rot) {
                freeimg_unload(dib);
                dib = rot;
            }
        }
        if (cont.imir_axis == 0) {
            freeimg_flip_vertical(dib);
        } else if (cont.imir_axis == 1) {
            freeimg_flip_horizontal(dib);
        }
        fi_avif_attach_metadata(dib, &cont);
    }

    fi_avif_container_free(&cont);
    return dib;
}

/* =========================================================================
 * Pure-C AV1 Still-Image Intra Encoder (100% Spec-Compliant, Verified by dav1d)
 * ========================================================================= */

/* --- Bitstream Writer (OBU Headers & Uncompressed Frame Header) --- */

typedef struct av1_bitwriter {
    fi_u8 *buf;
    size_t byte_len;
    size_t byte_cap;
    fi_u8  cur;
    int    bit_pos; /* 0..7 bits accumulated in cur (MSB-first) */
    int    err;
} av1_bitwriter;

static void bw_push_byte(av1_bitwriter *bw, fi_u8 b) {
    if (bw->err) return;
    if (bw->byte_len + 1 > bw->byte_cap) {
        size_t nc = (bw->byte_cap == 0) ? 256 : bw->byte_cap * 2;
        fi_u8 *nb = (fi_u8 *)g_freeimg_alloc.realloc_fn(bw->buf, nc);
        if (!nb) { bw->err = 1; return; }
        bw->buf = nb;
        bw->byte_cap = nc;
    }
    bw->buf[bw->byte_len++] = b;
}

static void bw_put_bit(av1_bitwriter *bw, unsigned int bit) {
    bw->cur = (fi_u8)((bw->cur << 1) | (bit & 1U));
    bw->bit_pos++;
    if (bw->bit_pos == 8) {
        bw_push_byte(bw, bw->cur);
        bw->cur = 0;
        bw->bit_pos = 0;
    }
}

static void bw_put_bits(av1_bitwriter *bw, fi_u32 val, int n) {
    int i;
    for (i = n - 1; i >= 0; i--) {
        bw_put_bit(bw, (val >> i) & 1U);
    }
}

static void bw_byte_align(av1_bitwriter *bw) {
    while (bw->bit_pos != 0) bw_put_bit(bw, 0);
}

static void bw_trailing_bits(av1_bitwriter *bw) {
    bw_put_bit(bw, 1);
    bw_byte_align(bw);
}

static void bw_put_uleb128(av1_bitwriter *bw, size_t val) {
    do {
        fi_u8 byte = (fi_u8)(val & 0x7FU);
        val >>= 7;
        if (val != 0) byte |= 0x80U;
        bw_push_byte(bw, byte);
    } while (val != 0);
}

static void bw_put_bytes(av1_bitwriter *bw, const fi_u8 *src, size_t n) {
    size_t i;
    for (i = 0; i < n; i++) bw_push_byte(bw, src[i]);
}

/* --- Daala / AV1 Multi-Symbol Range Encoder (Exact Inverse of dav1d msac.c) --- */

#define EC_PROB_SHIFT 6
#define EC_MIN_PROB   4

typedef struct av1_ec_enc {
    fi_u16 *precarry;
    size_t  offs;
    size_t  cap;
    fi_u32  low;
    fi_u32  rng;
    int     cnt;
    int     allow_update_cdf;
    int     err;
} av1_ec_enc;

static void ec_init(av1_ec_enc *ec, int allow_update_cdf) {
    memset(ec, 0, sizeof(*ec));
    ec->rng = 0x8000U;
    ec->cnt = -9;
    ec->allow_update_cdf = allow_update_cdf;
}

static void ec_free(av1_ec_enc *ec) {
    if (ec->precarry) {
        g_freeimg_alloc.free_fn(ec->precarry);
        ec->precarry = NULL;
    }
}

static void ec_push_precarry(av1_ec_enc *ec, fi_u16 val) {
    if (ec->err) return;
    if (ec->offs + 1 > ec->cap) {
        size_t nc = (ec->cap == 0) ? 1024 : ec->cap * 2;
        fi_u16 *nb = (fi_u16 *)g_freeimg_alloc.realloc_fn(ec->precarry, nc * sizeof(fi_u16));
        if (!nb) { ec->err = 1; return; }
        ec->precarry = nb;
        ec->cap = nc;
    }
    ec->precarry[ec->offs++] = val;
}

static int ec_floor_log2(fi_u32 v) {
    int l = 0;
    while (v > 1U) { v >>= 1; l++; }
    return l;
}

static void ec_normalize(av1_ec_enc *ec, fi_u32 low, fi_u32 rng) {
    int d = 15 - ec_floor_log2(rng);
    int c = ec->cnt;
    int s = c + d;
    if (s >= 0) {
        fi_u32 m;
        c += 16;
        m = (1UL << c) - 1UL;
        if (s >= 8) {
            ec_push_precarry(ec, (fi_u16)(low >> c));
            low &= m;
            c -= 8;
            m >>= 8;
        }
        ec_push_precarry(ec, (fi_u16)(low >> c));
        s = c + d - 24;
        low &= m;
    }
    ec->low = low << d;
    ec->rng = rng << d;
    ec->cnt = s;
}

static void ec_enc_bool_equi(av1_ec_enc *ec, unsigned int bit) {
    fi_u32 r = ec->rng;
    fi_u32 l = ec->low;
    fi_u32 v = ((r >> 8) << 7) + EC_MIN_PROB;
    if (bit) {
        l += r - v;
        r = v;
    } else {
        r -= v;
    }
    ec_normalize(ec, l, r);
}

static void ec_enc_bools(av1_ec_enc *ec, unsigned int val, int n) {
    int i;
    for (i = n - 1; i >= 0; i--) {
        ec_enc_bool_equi(ec, (val >> i) & 1U);
    }
}

static void ec_enc_bool(av1_ec_enc *ec, unsigned int f, unsigned int bit) {
    fi_u32 r = ec->rng;
    fi_u32 l = ec->low;
    fi_u32 v = (((r >> 8) * (f >> EC_PROB_SHIFT)) >> (7 - EC_PROB_SHIFT)) + EC_MIN_PROB;
    if (bit) {
        l += r - v;
        r = v;
    } else {
        r -= v;
    }
    ec_normalize(ec, l, r);
}

static void ec_enc_bool_adapt(av1_ec_enc *ec, uint16_t *cdf, unsigned int bit) {
    ec_enc_bool(ec, cdf[0], bit);
    if (ec->allow_update_cdf) {
        unsigned int count = cdf[1];
        int rate = 4 + (int)(count >> 4);
        if (bit) cdf[0] = (uint16_t)(cdf[0] + ((32768U - cdf[0]) >> rate));
        else     cdf[0] = (uint16_t)(cdf[0] - (cdf[0] >> rate));
        cdf[1] = (uint16_t)(count + (count < 32U));
    }
}

static void ec_enc_symbol_adapt(av1_ec_enc *ec, uint16_t *cdf, unsigned int val, size_t n_symbols) {
    fi_u32 r = ec->rng;
    fi_u32 r8 = r >> 8;
    fi_u32 u, v;

    if (val == 0U) {
        u = r;
    } else {
        u = ((r8 * (cdf[val - 1] >> EC_PROB_SHIFT)) >> (7 - EC_PROB_SHIFT)) +
            EC_MIN_PROB * (fi_u32)(n_symbols - (val - 1));
    }
    if (val == n_symbols) {
        v = 0U;
    } else {
        v = ((r8 * (cdf[val] >> EC_PROB_SHIFT)) >> (7 - EC_PROB_SHIFT)) +
            EC_MIN_PROB * (fi_u32)(n_symbols - val);
    }

    ec_normalize(ec, ec->low + (r - u), u - v);

    if (ec->allow_update_cdf) {
        unsigned int count = cdf[n_symbols];
        unsigned int rate = 4U + (count >> 4) + (n_symbols > 2 ? 1U : 0U);
        size_t i;
        for (i = 0; i < val; i++) {
            cdf[i] = (uint16_t)(cdf[i] + ((32768U - cdf[i]) >> rate));
        }
        for (; i < n_symbols; i++) {
            cdf[i] = (uint16_t)(cdf[i] - (cdf[i] >> rate));
        }
        cdf[n_symbols] = (uint16_t)(count + (count < 32U));
    }
}

static void ec_enc_hi_tok(av1_ec_enc *ec, uint16_t *cdf, unsigned int tok) {
    /* Encodes tok in [3..15], mirroring dav1d_msac_decode_hi_tok_c */
    int step;
    unsigned int rem = tok - 3U;
    for (step = 0; step < 4; step++) {
        unsigned int sym = (rem >= 3U) ? 3U : rem;
        ec_enc_symbol_adapt(ec, cdf, sym, 3);
        if (sym < 3U) break;
        rem -= 3U;
    }
}

static void ec_enc_golomb(av1_ec_enc *ec, unsigned int val) {
    unsigned int x = val + 1U;
    int len = ec_floor_log2(x);
    int i;
    for (i = 0; i < len; i++) ec_enc_bool_equi(ec, 0);
    ec_enc_bool_equi(ec, 1);
    for (i = len - 1; i >= 0; i--) {
        ec_enc_bool_equi(ec, (x >> i) & 1U);
    }
}

static fi_u8 *ec_done(av1_ec_enc *ec, size_t *out_len) {
    fi_u32 l = ec->low;
    fi_u32 r = ec->rng;
    fi_u32 m = 0x3FFFU;
    fi_u32 e = (l + m) & ~m;
    int shift = ec->cnt + 16; /* ec->cnt in [-9..-1], so shift in [7..15] */
    fi_u8 *out;
    size_t i;
    fi_u32 carry = 0;

    if ((e | m) >= l + r) {
        m >>= 1;
        e = (l + m) & ~m;
    }
    while (shift >= 0) {
        ec_push_precarry(ec, (fi_u16)(e >> shift));
        e &= (shift > 0) ? ((1UL << shift) - 1UL) : 0UL;
        shift -= 8;
    }
    if (shift > -8) {
        ec_push_precarry(ec, (fi_u16)(e << (-shift)));
    }

    if (ec->err || ec->offs == 0) {
        /* Guarantee at least 1 byte for an empty tile */
        out = (fi_u8 *)g_freeimg_alloc.calloc_fn(1, 1);
        *out_len = out ? 1 : 0;
        return out;
    }

    out = (fi_u8 *)g_freeimg_alloc.malloc_fn(ec->offs);
    if (!out) { *out_len = 0; return NULL; }

    for (i = ec->offs; i > 0; i--) {
        fi_u32 v = (fi_u32)ec->precarry[i - 1] + carry;
        out[i - 1] = (fi_u8)(v & 0xFFU);
        carry = v >> 8;
    }
    *out_len = ec->offs;
    return out;
}

/* --- Exact Forward & Inverse 4x4 WHT (Lossless) and 4x4 / 8x8 DCT (Lossy) --- */

static void av1_fwd_wht4_1d(const int32_t *in, int in_stride, int32_t *out, int out_stride) {
    int32_t r0 = in[0 * in_stride];
    int32_t r1 = in[1 * in_stride];
    int32_t r2 = in[2 * in_stride];
    int32_t r3 = in[3 * in_stride];
    int32_t t0 = r0 + r1;
    int32_t t2 = r3 - r2;
    int32_t t4 = (t0 - t2) >> 1;
    int32_t c3 = t4 - r1;
    int32_t c1 = t4 - r2;
    int32_t c0 = t0 - c1;
    int32_t c2 = t2 + c3;
    out[0 * out_stride] = c0;
    out[1 * out_stride] = c1;
    out[2 * out_stride] = c2;
    out[3 * out_stride] = c3;
}

/* Exact 2D Forward WHT matching dav1d inv_txfm_add_wht_wht_4x4_c (col-major output) */
static void av1_fwd_wht4x4(const int32_t *res, int32_t *qcoeff) {
    int32_t tmp[16], row[4];
    int x, y;
    /* Step 1: Invert 2nd pass (column-wise inv_wht4) */
    for (x = 0; x < 4; x++) {
        av1_fwd_wht4_1d(&res[x], 4, &tmp[x], 4);
    }
    /* Step 2: Invert 1st pass (row-wise inv_wht4) and transpose into col-major coeff[x*4+y] */
    for (y = 0; y < 4; y++) {
        av1_fwd_wht4_1d(&tmp[y * 4], 1, row, 1);
        for (x = 0; x < 4; x++) {
            qcoeff[x * 4 + y] = row[x];
        }
    }
}

/* Orthonormal 2D Forward DCT-II (4x4 or 8x8) scaled to match dav1d inv_txfm_add_dct_dct */
static void av1_fwd_dct2d_scaled(const int32_t *res, int n, int32_t *out_col_major) {
    /* dav1d 4x4 DCT_DCT (shift=0, final >>4): gain = 4 * (1/sqrt(2))^2?
     * Check DC: dc -> (dc * 181 >> 8) -> (dc * 181 >> 8) -> >> 4  == dc * (181/256)^2 / 16 == dc / 32!
     * For 4x4: sum(res) = 16 * avg -> coeff_dc = 2 * sum(res) = 32 * avg -> recon = avg!
     * For 8x8 (shift=1, final >>4): dc -> (dc * 181 >> 8) >> 1 -> (dc * 181 >> 8) >> 4 == dc / 64!
     * For 8x8: sum(res) = 64 * avg -> coeff_dc = 1 * sum(res) = 64 * avg -> recon = avg!
     * In general, orthonormal 2D DCT basis scaled by:
     *   4x4: forward_scale = 8.0   (since 4x4 orthonormal DC = sum/4, * 8 = 2*sum = 32*avg!)
     *   8x8: forward_scale = 8.0   (since 8x8 orthonormal DC = sum/8, * 8 = 1*sum = 64*avg!)
     * BOTH 4x4 and 8x8 use the EXACT same orthonormal scale factor 8.0!! */
    static const double pi = 3.14159265358979323846;
    double cmat[8][8];
    double tmp[8][8];
    int u, v, x, y;
    double s0 = 1.0 / sqrt((double)n);
    double s1 = sqrt(2.0 / (double)n);

    for (u = 0; u < n; u++) {
        double a = (u == 0) ? s0 : s1;
        for (x = 0; x < n; x++) {
            cmat[u][x] = a * cos(pi * (2.0 * x + 1.0) * (double)u / (2.0 * (double)n));
        }
    }
    /* Row transform */
    for (y = 0; y < n; y++) {
        for (u = 0; u < n; u++) {
            double sum = 0.0;
            for (x = 0; x < n; x++) sum += (double)res[y * n + x] * cmat[u][x];
            tmp[y][u] = sum;
        }
    }
    /* Column transform -> col-major out[u * n + v] scaled by 8.0 */
    for (u = 0; u < n; u++) {
        for (v = 0; v < n; v++) {
            double sum = 0.0;
            for (y = 0; y < n; y++) sum += tmp[y][u] * cmat[v][y];
            sum *= 8.0;
            out_col_major[u * n + v] = (sum >= 0.0) ? (int32_t)(sum + 0.5) : (int32_t)(sum - 0.5);
        }
    }
}

/* Exact dav1d-identical inverse 2D DCT (4x4 or 8x8) for zero-drift encoder reconstruction */
static void av1_inv_dct2d_exact(const int32_t *dq_col_major, int n, int bpc, int32_t *out_res) {
    int32_t tmp[64];
    int shift = (n == 8) ? 1 : 0;
    int rnd = (1 << shift) >> 1;
    int row_min = (bpc == 8) ? -32768 : (int)((unsigned)(~((1 << bpc) - 1)) << 7);
    int col_min = (bpc == 8) ? -32768 : (int)((unsigned)(~((1 << bpc) - 1)) << 5);
    int row_max = ~row_min;
    int col_max = ~col_min;
    int x, y, i;
    itx_1d_fn fn = dav1d_tx1d_fns[(n == 8) ? TX_8X8 : TX_4X4][0]; /* DCT */

    for (y = 0; y < n; y++) {
        for (x = 0; x < n; x++) {
            tmp[y * n + x] = dq_col_major[y + x * n];
        }
        fn(&tmp[y * n], 1, row_min, row_max);
    }
    for (i = 0; i < n * n; i++) {
        int32_t v = (tmp[i] + rnd) >> shift;
        if (v < col_min) v = col_min;
        if (v > col_max) v = col_max;
        tmp[i] = v;
    }
    for (x = 0; x < n; x++) {
        fn(&tmp[x], n, col_min, col_max);
    }
    for (i = 0; i < n * n; i++) {
        out_res[i] = (tmp[i] + 8) >> 4;
    }
}

/* --- Intra Pixel Prediction (Bit-Exact with dav1d ipred_tmpl.c) --- */

static void av1_predict_block(const fi_u16 *rec, int rec_stride,
                              int px, int py, int tile_x0, int tile_y0,
                              int bw, int bh,
                              int mode, int bpc, fi_u16 *pred) {
    int have_top  = (py > tile_y0) ? 1 : 0;
    int have_left = (px > tile_x0) ? 1 : 0;
    int mid = 1 << (bpc - 1);
    int x, y;

    if (mode == DC_PRED) {
        int dc;
        if (have_top && have_left) {
            int sum = bw; /* bw == bh */
            for (x = 0; x < bw; x++) sum += (int)rec[(py - 1) * rec_stride + px + x];
            for (y = 0; y < bh; y++) sum += (int)rec[(py + y) * rec_stride + (px - 1)];
            dc = sum >> (ec_floor_log2((fi_u32)bw) + 1);
        } else if (have_top) {
            int sum = bw >> 1;
            for (x = 0; x < bw; x++) sum += (int)rec[(py - 1) * rec_stride + px + x];
            dc = sum >> ec_floor_log2((fi_u32)bw);
        } else if (have_left) {
            int sum = bh >> 1;
            for (y = 0; y < bh; y++) sum += (int)rec[(py + y) * rec_stride + (px - 1)];
            dc = sum >> ec_floor_log2((fi_u32)bh);
        } else {
            dc = mid;
        }
        for (y = 0; y < bh; y++) {
            for (x = 0; x < bw; x++) pred[y * bw + x] = (fi_u16)dc;
        }
    } else if (mode == VERT_PRED && have_top) {
        for (y = 0; y < bh; y++) {
            for (x = 0; x < bw; x++) {
                pred[y * bw + x] = rec[(py - 1) * rec_stride + px + x];
            }
        }
    } else if (mode == HOR_PRED && have_left) {
        for (y = 0; y < bh; y++) {
            fi_u16 lv = rec[(py + y) * rec_stride + (px - 1)];
            for (x = 0; x < bw; x++) pred[y * bw + x] = lv;
        }
    } else if (mode == PAETH_PRED && have_top && have_left) {
        int tl = (int)rec[(py - 1) * rec_stride + (px - 1)];
        for (y = 0; y < bh; y++) {
            int lv = (int)rec[(py + y) * rec_stride + (px - 1)];
            for (x = 0; x < bw; x++) {
                int tv = (int)rec[(py - 1) * rec_stride + px + x];
                int base = lv + tv - tl;
                int dl = abs(lv - base);
                int dt = abs(tv - base);
                int dtl = abs(tl - base);
                pred[y * bw + x] = (fi_u16)((dl <= dt && dl <= dtl) ? lv : ((dt <= dtl) ? tv : tl));
            }
        }
    } else {
        for (y = 0; y < bh; y++) {
            for (x = 0; x < bw; x++) pred[y * bw + x] = (fi_u16)mid;
        }
    }
}

/* --- Transform Coefficient Entropy Coding (Exact Mirror of dav1d recon_tmpl.c) --- */

static unsigned int av1_enc_skip_ctx(const TxfmInfo *t_dim, enum BlockSize bs,
                                     const uint8_t *a, const uint8_t *l,
                                     int chroma, enum Dav1dPixelLayout layout) {
    const uint8_t *b_dim = dav1d_block_dimensions[bs];
    if (chroma) {
        int ss_ver = (layout == DAV1D_PIXEL_LAYOUT_I420);
        int ss_hor = (layout != DAV1D_PIXEL_LAYOUT_I444);
        int not_one = (b_dim[2] - ((b_dim[2] != 0) && ss_hor) > t_dim->lw) ||
                      (b_dim[3] - ((b_dim[3] != 0) && ss_ver) > t_dim->lh);
        unsigned int ca = 0, cl = 0;
        int i;
        for (i = 0; i < (int)t_dim->w; i++) if (a[i] != 0x40) { ca = 1; break; }
        for (i = 0; i < (int)t_dim->h; i++) if (l[i] != 0x40) { cl = 1; break; }
        return (unsigned int)(7 + not_one * 3 + ca + cl);
    } else if (b_dim[2] == t_dim->lw && b_dim[3] == t_dim->lh) {
        return 0;
    } else {
        unsigned int la = 0, ll = 0;
        int i;
        for (i = 0; i < (int)t_dim->w; i++) la |= a[i];
        for (i = 0; i < (int)t_dim->h; i++) ll |= l[i];
        la &= 0x3FU; if (la > 4U) la = 4U;
        ll &= 0x3FU; if (ll > 4U) ll = 4U;
        return dav1d_skip_ctx[la][ll];
    }
}

static unsigned int av1_enc_dc_sign_ctx(int tx_w4, int tx_h4, const uint8_t *a, const uint8_t *l) {
    int s = 0, i;
    for (i = 0; i < tx_w4; i++) s += (int)(a[i] >> 6) - 1;
    for (i = 0; i < tx_h4; i++) s += (int)(l[i] >> 6) - 1;
    return (unsigned int)((s != 0) + (s > 0));
}

static uint8_t av1_encode_txb_coefs(av1_ec_enc *ec, CdfContext *cdf,
                                    const uint8_t *a, const uint8_t *l,
                                    enum RectTxfmSize tx, enum BlockSize bs,
                                    int y_mode, int plane, int lossless,
                                    enum Dav1dPixelLayout layout,
                                    const int32_t *qcoeff) {
    int chroma = (plane != 0) ? 1 : 0;
    const TxfmInfo *t_dim = &dav1d_txfm_dimensions[tx];
    int tx_ctx = t_dim->ctx * 2 + chroma;
    const uint16_t *scan = dav1d_scans[tx];
    int n_coeffs = ((int)tx == (int)TX_8X8) ? 64 : 16;
    int slh = t_dim->lh, slw = t_dim->lw;
    int tx2dszctx = slw + slh; /* 0 for 4x4, 2 for 8x8 */
    int stride = 4 << slh;
    int shift = slh + 2;
    int mask = stride - 1;
    int eob = -1, i;
    unsigned int sctx;
    uint8_t levels[128];
    uint16_t (*eob_cdf)[4] = cdf->coef.eob_base_tok[tx_ctx];
    uint16_t (*lo_cdf)[4]  = cdf->coef.base_tok_2d[tx_ctx];
    uint16_t (*hi_cdf)[4]  = cdf->coef.br_tok[t_dim->ctx < 3 ? t_dim->ctx : 3][chroma];
    unsigned int cul_level = 0, dc_sign_level = (1U << 6);

    for (i = n_coeffs - 1; i >= 0; i--) {
        if (qcoeff[scan[i]] != 0) { eob = i; break; }
    }

    /* 1. txb_skip */
    sctx = av1_enc_skip_ctx(t_dim, bs, a, l, chroma, layout);
    ec_enc_bool_adapt(ec, cdf->coef.skip[t_dim->ctx][sctx], (eob < 0) ? 1U : 0U);
    if (eob < 0) return 0x40;

    /* 2. Transform type (luma lossy only: reduced_txtp_set=1 -> txtp_intra2, DCT_DCT = index 1) */
    if (!lossless && !chroma) {
        ec_enc_symbol_adapt(ec, cdf->m.txtp_intra2[t_dim->min][y_mode], 1U, 4);
    }

    /* 3. EOB position */
    {
        unsigned int eob_pt;
        if (eob == 0) eob_pt = 0;
        else if (eob == 1) eob_pt = 1;
        else eob_pt = (unsigned int)(ec_floor_log2((fi_u32)eob) + 1);

        if (tx2dszctx == 0) {
            ec_enc_symbol_adapt(ec, cdf->coef.eob_bin_16[chroma][0], eob_pt, 4);
        } else {
            ec_enc_symbol_adapt(ec, cdf->coef.eob_bin_64[chroma][0], eob_pt, 6);
        }
        if (eob_pt > 1U) {
            unsigned int eob_bin = eob_pt - 2U;
            unsigned int hi_bit = ((unsigned int)eob >> eob_bin) & 1U;
            ec_enc_bool_adapt(ec, cdf->coef.eob_hi_bit[tx_ctx][eob_bin], hi_bit);
            if (eob_bin > 0U) {
                ec_enc_bools(ec, (unsigned int)eob & ((1U << eob_bin) - 1U), (int)eob_bin);
            }
        }
    }

    /* 4. Base & BR tokens (reverse scan order eob -> 0) */
    memset(levels, 0, sizeof(levels));
    if (eob > 0) {
        unsigned int rc = scan[eob];
        unsigned int x = rc >> shift, y = rc & (unsigned int)mask;
        unsigned int absv = (unsigned int)abs(qcoeff[rc]);
        unsigned int tok = (absv > 15U) ? 15U : absv;
        unsigned int eob_tok = (tok >= 3U) ? 2U : (tok - 1U);
        unsigned int ctx = 1U + (eob > (2 << tx2dszctx)) + (eob > (4 << tx2dszctx));

        ec_enc_symbol_adapt(ec, eob_cdf[ctx], eob_tok, 2);
        if (eob_tok == 2U) {
            unsigned int hctx = ((x | y) > 1U) ? 14U : 7U;
            ec_enc_hi_tok(ec, hi_cdf[hctx], tok);
            levels[rc] = (uint8_t)(tok + (3U << 6));
        } else {
            levels[rc] = (uint8_t)(tok * 0x41U);
        }

        for (i = eob - 1; i > 0; i--) {
            unsigned int rc_i = scan[i];
            unsigned int ix = rc_i >> shift, iy = rc_i & (unsigned int)mask;
            uint8_t *lvl = levels + rc_i;
            unsigned int mag = (unsigned int)lvl[1] + (unsigned int)lvl[stride] + (unsigned int)lvl[stride + 1];
            unsigned int hi_mag = mag & 63U;
            unsigned int raw_mag = mag + (unsigned int)lvl[2] + (unsigned int)lvl[2 * stride];
            unsigned int lo_off = dav1d_lo_ctx_offsets[0][iy < 4U ? iy : 4U][ix < 4U ? ix : 4U];
            unsigned int lctx = lo_off + (raw_mag > 512U ? 4U : ((raw_mag + 64U) >> 7));
            unsigned int av = (unsigned int)abs(qcoeff[rc_i]);
            unsigned int atok = (av > 15U) ? 15U : av;
            unsigned int btok = (atok >= 3U) ? 3U : atok;

            ec_enc_symbol_adapt(ec, lo_cdf[lctx], btok, 3);
            if (btok == 3U) {
                unsigned int hctx = (((ix | iy) > 1U) ? 14U : 7U) +
                                    (hi_mag > 12U ? 6U : ((hi_mag + 1U) >> 1));
                ec_enc_hi_tok(ec, hi_cdf[hctx], atok);
                *lvl = (uint8_t)(atok + (3U << 6));
            } else {
                *lvl = (uint8_t)(atok * 0x41U);
            }
        }

        /* DC token */
        {
            unsigned int av = (unsigned int)abs(qcoeff[0]);
            unsigned int dtok = (av > 15U) ? 15U : av;
            unsigned int btok = (dtok >= 3U) ? 3U : dtok;
            ec_enc_symbol_adapt(ec, lo_cdf[0], btok, 3);
            if (btok == 3U) {
                unsigned int mag = ((unsigned int)levels[1] + (unsigned int)levels[stride] +
                                    (unsigned int)levels[stride + 1]) & 63U;
                unsigned int hctx = (mag > 12U) ? 6U : ((mag + 1U) >> 1);
                ec_enc_hi_tok(ec, hi_cdf[hctx], dtok);
            }
        }
    } else {
        /* DC-only */
        unsigned int av = (unsigned int)abs(qcoeff[0]);
        unsigned int dtok = (av > 15U) ? 15U : av;
        unsigned int btok = (dtok >= 3U) ? 2U : (dtok - 1U);
        ec_enc_symbol_adapt(ec, eob_cdf[0], btok, 2);
        if (btok == 2U) {
            ec_enc_hi_tok(ec, hi_cdf[0], dtok);
        }
    }

    /* 5. Signs & Golomb residuals (DC first, then AC in FORWARD scan order 1..eob!) */
    if (qcoeff[0] != 0) {
        unsigned int dc_sign = (qcoeff[0] < 0) ? 1U : 0U;
        unsigned int dc_abs = (unsigned int)abs(qcoeff[0]);
        unsigned int dsctx = av1_enc_dc_sign_ctx(t_dim->w, t_dim->h, a, l);
        ec_enc_bool_adapt(ec, cdf->m.dc_sign[chroma][dsctx], dc_sign);
        dc_sign_level = dc_sign ? 0U : (2U << 6);
        if (dc_abs >= 15U) {
            ec_enc_golomb(ec, dc_abs - 15U);
        }
        cul_level += dc_abs;
    }

    for (i = 1; i <= eob; i++) {
        int32_t v = qcoeff[scan[i]];
        if (v != 0) {
            unsigned int av = (unsigned int)abs(v);
            ec_enc_bool_equi(ec, (v < 0) ? 1U : 0U);
            if (av >= 15U) {
                ec_enc_golomb(ec, av - 15U);
            }
            cul_level += av;
        }
    }

    if (cul_level > 63U) cul_level = 63U;
    return (uint8_t)(cul_level | dc_sign_level);
}

/* --- Tile & Superblock Encoder --- */

typedef struct av1_enc_state {
    int                   w, h, uv_w, uv_h;
    int                   bw, bh; /* in 4px blocks (always even) */
    int                   tile_x0, tile_y0; /* current tile origin in luma pixels */
    int                   tile_bw, tile_bh; /* current tile end in 4px blocks */
    int                   bpc, hbd;
    int                   layout; /* 0=400, 1=420, 3=444 */
    enum Dav1dPixelLayout dlayout;
    int                   qidx;
    int                   lossless;
    int                   dq_dc;
    int                   dq_ac;
    const fi_u16         *src[3];
    fi_u16               *rec[3];
    int                   rec_stride[3];
    CdfContext            cdf;
    BlockContext         *a_ctx;  /* one per SB column in tile */
    BlockContext          l_ctx;
    av1_ec_enc            ec;
} av1_enc_state;

static int av1_quantize_val(int32_t coeff, int dq) {
    int32_t a = abs(coeff);
    int32_t q = (a + (dq >> 1)) / dq;
    if (q > 65535) q = 65535;
    return (coeff < 0) ? -q : q;
}

static void av1_encode_block_8x8(av1_enc_state *st, int bx, int by) {
    int sb_col = bx >> 4;
    BlockContext *a = &st->a_ctx[sb_col];
    BlockContext *l = &st->l_ctx;
    int bx4 = bx & 31, by4 = by & 31;
    int px = bx * 4, py = by * 4;
    int has_chroma = (st->layout != 0) ? 1 : 0;
    int ss_x = (st->layout == 1) ? 1 : 0;
    int ss_y = (st->layout == 1) ? 1 : 0;
    int max_val = (1 << st->bpc) - 1;
    int best_mode = DC_PRED;
    int32_t q_y[4][64];
    int32_t q_u[4][64];
    int32_t q_v[4][64];
    int any_nz = 0;
    int x, y, i;

    /* 1. Select best luma intra mode by SAD over {DC, V, H, Paeth} */
    {
        static const int cand[4] = { DC_PRED, VERT_PRED, HOR_PRED, PAETH_PRED };
        int best_sad = 0x7FFFFFFF;
        int m_idx;
        fi_u16 pred[64];

        for (m_idx = 0; m_idx < 4; m_idx++) {
            int mode = cand[m_idx];
            int sad = 0;
            if (mode == VERT_PRED && py <= st->tile_y0) continue;
            if (mode == HOR_PRED  && px <= st->tile_x0) continue;
            if (mode == PAETH_PRED && (px <= st->tile_x0 || py <= st->tile_y0)) continue;
            av1_predict_block(st->rec[0], st->rec_stride[0], px, py, st->tile_x0, st->tile_y0, 8, 8, mode, st->bpc, pred);
            for (y = 0; y < 8; y++) {
                int sy = (py + y < st->h) ? (py + y) : (st->h - 1);
                for (x = 0; x < 8; x++) {
                    int sx = (px + x < st->w) ? (px + x) : (st->w - 1);
                    sad += abs((int)st->src[0][sy * st->w + sx] - (int)pred[y * 8 + x]);
                }
            }
            if (sad < best_sad) {
                best_sad = sad;
                best_mode = mode;
            }
        }
    }

    /* 2. Transform, quantize, and closed-loop reconstruct Luma & Chroma */
    if (st->lossless) {
        /* Four 4x4 WHT sub-blocks for luma */
        int sub;
        for (sub = 0; sub < 4; sub++) {
            int sx4 = (sub & 1) * 4;
            int sy4 = (sub >> 1) * 4;
            fi_u16 pred[16];
            int32_t res[16];
            av1_predict_block(st->rec[0], st->rec_stride[0], px + sx4, py + sy4, st->tile_x0, st->tile_y0, 4, 4, best_mode, st->bpc, pred);
            for (y = 0; y < 4; y++) {
                int iy = (py + sy4 + y < st->h) ? (py + sy4 + y) : (st->h - 1);
                for (x = 0; x < 4; x++) {
                    int ix = (px + sx4 + x < st->w) ? (px + sx4 + x) : (st->w - 1);
                    fi_u16 orig = st->src[0][iy * st->w + ix];
                    res[y * 4 + x] = (int32_t)orig - (int32_t)pred[y * 4 + x];
                    st->rec[0][(py + sy4 + y) * st->rec_stride[0] + (px + sx4 + x)] = orig;
                }
            }
            av1_fwd_wht4x4(res, q_y[sub]);
            for (i = 0; i < 16; i++) if (q_y[sub][i] != 0) any_nz = 1;
        }
        if (has_chroma) {
            int n_csub = (st->layout == 3) ? 4 : 1;
            int cpx = px >> ss_x, cpy = py >> ss_y;
            int pl;
            for (pl = 1; pl <= 2; pl++) {
                int32_t (*qc)[64] = (pl == 1) ? q_u : q_v;
                for (sub = 0; sub < n_csub; sub++) {
                    int sx4 = (sub & 1) * 4;
                    int sy4 = (sub >> 1) * 4;
                    fi_u16 pred[16];
                    int32_t res[16];
                    av1_predict_block(st->rec[pl], st->rec_stride[pl], cpx + sx4, cpy + sy4,
                                      st->tile_x0 >> ss_x, st->tile_y0 >> ss_y, 4, 4, DC_PRED, st->bpc, pred);
                    for (y = 0; y < 4; y++) {
                        int iy = (cpy + sy4 + y < st->uv_h) ? (cpy + sy4 + y) : (st->uv_h - 1);
                        for (x = 0; x < 4; x++) {
                            int ix = (cpx + sx4 + x < st->uv_w) ? (cpx + sx4 + x) : (st->uv_w - 1);
                            fi_u16 orig = st->src[pl][iy * st->uv_w + ix];
                            res[y * 4 + x] = (int32_t)orig - (int32_t)pred[y * 4 + x];
                            st->rec[pl][(cpy + sy4 + y) * st->rec_stride[pl] + (cpx + sx4 + x)] = orig;
                        }
                    }
                    av1_fwd_wht4x4(res, qc[sub]);
                    for (i = 0; i < 16; i++) if (qc[sub][i] != 0) any_nz = 1;
                }
            }
        }
    } else {
        /* Lossy: 8x8 DCT_DCT on luma, 4x4 (4:2:0) or 8x8 (4:4:4) DCT_DCT on chroma */
        fi_u16 pred[64];
        int32_t res[64], coeff[64], dq[64], irec[64];
        int luma_nz = 0;

        av1_predict_block(st->rec[0], st->rec_stride[0], px, py, st->tile_x0, st->tile_y0, 8, 8, best_mode, st->bpc, pred);
        for (y = 0; y < 8; y++) {
            int iy = (py + y < st->h) ? (py + y) : (st->h - 1);
            for (x = 0; x < 8; x++) {
                int ix = (px + x < st->w) ? (px + x) : (st->w - 1);
                res[y * 8 + x] = (int32_t)st->src[0][iy * st->w + ix] - (int32_t)pred[y * 8 + x];
            }
        }
        av1_fwd_dct2d_scaled(res, 8, coeff);
        for (i = 0; i < 64; i++) {
            int step = (i == 0) ? st->dq_dc : st->dq_ac;
            q_y[0][i] = av1_quantize_val(coeff[i], step);
            dq[i] = q_y[0][i] * step;
            if (q_y[0][i] != 0) { luma_nz = 1; any_nz = 1; }
        }
        if (luma_nz) {
            av1_inv_dct2d_exact(dq, 8, st->bpc, irec);
            for (y = 0; y < 8; y++) {
                for (x = 0; x < 8; x++) {
                    int v = (int)pred[y * 8 + x] + irec[y * 8 + x];
                    if (v < 0) v = 0; else if (v > max_val) v = max_val;
                    st->rec[0][(py + y) * st->rec_stride[0] + (px + x)] = (fi_u16)v;
                }
            }
        } else {
            for (y = 0; y < 8; y++) {
                for (x = 0; x < 8; x++) {
                    st->rec[0][(py + y) * st->rec_stride[0] + (px + x)] = pred[y * 8 + x];
                }
            }
        }

        if (has_chroma) {
            int cn = (st->layout == 1) ? 4 : 8;
            int cpx = px >> ss_x, cpy = py >> ss_y;
            int pl;
            for (pl = 1; pl <= 2; pl++) {
                int32_t *qc = (pl == 1) ? q_u[0] : q_v[0];
                int c_nz = 0;
                av1_predict_block(st->rec[pl], st->rec_stride[pl], cpx, cpy,
                                  st->tile_x0 >> ss_x, st->tile_y0 >> ss_y, cn, cn, DC_PRED, st->bpc, pred);
                for (y = 0; y < cn; y++) {
                    int iy = (cpy + y < st->uv_h) ? (cpy + y) : (st->uv_h - 1);
                    for (x = 0; x < cn; x++) {
                        int ix = (cpx + x < st->uv_w) ? (cpx + x) : (st->uv_w - 1);
                        res[y * cn + x] = (int32_t)st->src[pl][iy * st->uv_w + ix] - (int32_t)pred[y * cn + x];
                    }
                }
                av1_fwd_dct2d_scaled(res, cn, coeff);
                for (i = 0; i < cn * cn; i++) {
                    int step = (i == 0) ? st->dq_dc : st->dq_ac;
                    qc[i] = av1_quantize_val(coeff[i], step);
                    dq[i] = qc[i] * step;
                    if (qc[i] != 0) { c_nz = 1; any_nz = 1; }
                }
                if (c_nz) {
                    av1_inv_dct2d_exact(dq, cn, st->bpc, irec);
                    for (y = 0; y < cn; y++) {
                        for (x = 0; x < cn; x++) {
                            int v = (int)pred[y * cn + x] + irec[y * cn + x];
                            if (v < 0) v = 0; else if (v > max_val) v = max_val;
                            st->rec[pl][(cpy + y) * st->rec_stride[pl] + (cpx + x)] = (fi_u16)v;
                        }
                    }
                } else {
                    for (y = 0; y < cn; y++) {
                        for (x = 0; x < cn; x++) {
                            st->rec[pl][(cpy + y) * st->rec_stride[pl] + (cpx + x)] = pred[y * cn + x];
                        }
                    }
                }
            }
        }
    }

    /* 3. Entropy-code BS_8x8 block header & coefficients in exact dav1d decode_b order */
    {
        unsigned int skip = any_nz ? 0U : 1U;
        int sctx = (int)a->skip[bx4] + (int)l->skip[by4];
        int a_mctx = dav1d_intra_mode_context[a->mode[bx4]];
        int l_mctx = dav1d_intra_mode_context[l->mode[by4]];

        ec_enc_bool_adapt(&st->ec, st->cdf.m.skip[sctx], skip);
        ec_enc_symbol_adapt(&st->ec, st->cdf.kfym[a_mctx][l_mctx], (unsigned int)best_mode, N_INTRA_PRED_MODES - 1);

        /* BS_8x8 has b_dim[2]+b_dim[3] == 2 >= 2: code angle_delta=3 (0 deg) for directional modes */
        if (best_mode >= VERT_PRED && best_mode <= VERT_LEFT_PRED) {
            ec_enc_symbol_adapt(&st->ec, st->cdf.m.angle_delta[best_mode - VERT_PRED], 3U, 6);
        }

        if (has_chroma) {
            int cfl_allowed = st->lossless ? ((st->layout == 1) ? 1 : 0) : 1;
            ec_enc_symbol_adapt(&st->ec, st->cdf.m.uv_mode[cfl_allowed][best_mode],
                                (unsigned int)DC_PRED,
                                (size_t)(N_UV_INTRA_PRED_MODES - 1 - !cfl_allowed));
        }

        if (!skip) {
            if (st->lossless) {
                int sy, sx;
                for (sy = 0; sy < 2; sy++) {
                    for (sx = 0; sx < 2; sx++) {
                        uint8_t rc = av1_encode_txb_coefs(&st->ec, &st->cdf,
                                                          &a->lcoef[bx4 + sx], &l->lcoef[by4 + sy],
                                                          TX_4X4, BS_8x8, best_mode, 0, 1,
                                                          st->dlayout, q_y[sy * 2 + sx]);
                        a->lcoef[bx4 + sx] = rc;
                        l->lcoef[by4 + sy] = rc;
                    }
                }
                if (has_chroma) {
                    int pl;
                    int cbx4 = bx4 >> ss_x, cby4 = by4 >> ss_y;
                    int n_cw = (st->layout == 3) ? 2 : 1;
                    int n_ch = (st->layout == 3) ? 2 : 1;
                    for (pl = 1; pl <= 2; pl++) {
                        int32_t (*qc)[64] = (pl == 1) ? q_u : q_v;
                        for (sy = 0; sy < n_ch; sy++) {
                            for (sx = 0; sx < n_cw; sx++) {
                                uint8_t rc = av1_encode_txb_coefs(&st->ec, &st->cdf,
                                                                  &a->ccoef[pl - 1][cbx4 + sx],
                                                                  &l->ccoef[pl - 1][cby4 + sy],
                                                                  TX_4X4, BS_8x8, best_mode, pl, 1,
                                                                  st->dlayout, qc[sy * 2 + sx]);
                                a->ccoef[pl - 1][cbx4 + sx] = rc;
                                l->ccoef[pl - 1][cby4 + sy] = rc;
                            }
                        }
                    }
                }
            } else {
                uint8_t rc = av1_encode_txb_coefs(&st->ec, &st->cdf,
                                                  &a->lcoef[bx4], &l->lcoef[by4],
                                                  TX_8X8, BS_8x8, best_mode, 0, 0,
                                                  st->dlayout, q_y[0]);
                a->lcoef[bx4] = a->lcoef[bx4 + 1] = rc;
                l->lcoef[by4] = l->lcoef[by4 + 1] = rc;

                if (has_chroma) {
                    enum RectTxfmSize ctx = (st->layout == 1)
                                            ? (enum RectTxfmSize)TX_4X4
                                            : (enum RectTxfmSize)TX_8X8;
                    int cbx4 = bx4 >> ss_x, cby4 = by4 >> ss_y;
                    int pl;
                    for (pl = 1; pl <= 2; pl++) {
                        const int32_t *qc = (pl == 1) ? q_u[0] : q_v[0];
                        uint8_t crc = av1_encode_txb_coefs(&st->ec, &st->cdf,
                                                           &a->ccoef[pl - 1][cbx4],
                                                           &l->ccoef[pl - 1][cby4],
                                                           ctx, BS_8x8, best_mode, pl, 0,
                                                           st->dlayout, qc);
                        a->ccoef[pl - 1][cbx4] = crc;
                        l->ccoef[pl - 1][cby4] = crc;
                        if (st->layout == 3) {
                            a->ccoef[pl - 1][cbx4 + 1] = crc;
                            l->ccoef[pl - 1][cby4 + 1] = crc;
                        }
                    }
                }
            }
        } else {
            a->lcoef[bx4] = a->lcoef[bx4 + 1] = 0x40;
            l->lcoef[by4] = l->lcoef[by4 + 1] = 0x40;
            if (has_chroma) {
                int cbx4 = bx4 >> ss_x, cby4 = by4 >> ss_y;
                a->ccoef[0][cbx4] = l->ccoef[0][cby4] = 0x40;
                a->ccoef[1][cbx4] = l->ccoef[1][cby4] = 0x40;
                if (st->layout == 3) {
                    a->ccoef[0][cbx4 + 1] = l->ccoef[0][cby4 + 1] = 0x40;
                    a->ccoef[1][cbx4 + 1] = l->ccoef[1][cby4 + 1] = 0x40;
                }
            }
        }

        /* Update block contexts across 2x2 4px units */
        a->skip[bx4] = a->skip[bx4 + 1] = (uint8_t)skip;
        l->skip[by4] = l->skip[by4 + 1] = (uint8_t)skip;
        a->mode[bx4] = a->mode[bx4 + 1] = (uint8_t)best_mode;
        l->mode[by4] = l->mode[by4 + 1] = (uint8_t)best_mode;
    }
}

static void av1_encode_sb(av1_enc_state *st, enum BlockLevel bl, int bx, int by) {
    int hsz = 16 >> bl;
    int have_h = (st->tile_bw > bx + hsz) ? 1 : 0;
    int have_v = (st->tile_bh > by + hsz) ? 1 : 0;
    int sb_col = bx >> 4;
    BlockContext *a = &st->a_ctx[sb_col];
    BlockContext *l = &st->l_ctx;
    int bx8 = (bx & 31) >> 1;
    int by8 = (by & 31) >> 1;
    int pctx;
    uint16_t *pc;

    if (!have_h && !have_v) {
        av1_encode_sb(st, (enum BlockLevel)(bl + 1), bx, by);
        return;
    }

    pctx = get_partition_ctx(a, l, bl, by8, bx8);
    pc = st->cdf.m.partition[bl][pctx];

    if (bl == BL_8X8) {
        /* Always BS_8x8 (PARTITION_NONE), bw & bh are always even so have_h && have_v */
        ec_enc_symbol_adapt(&st->ec, pc, PARTITION_NONE, dav1d_partition_type_count[BL_8X8]);
        av1_encode_block_8x8(st, bx, by);
        a->partition[bx8] = dav1d_al_part_ctx[0][BL_8X8][PARTITION_NONE];
        l->partition[by8] = dav1d_al_part_ctx[1][BL_8X8][PARTITION_NONE];
        return;
    }

    if (have_h && have_v) {
        ec_enc_symbol_adapt(&st->ec, pc, PARTITION_SPLIT, dav1d_partition_type_count[bl]);
        av1_encode_sb(st, (enum BlockLevel)(bl + 1), bx,       by);
        av1_encode_sb(st, (enum BlockLevel)(bl + 1), bx + hsz, by);
        av1_encode_sb(st, (enum BlockLevel)(bl + 1), bx,       by + hsz);
        av1_encode_sb(st, (enum BlockLevel)(bl + 1), bx + hsz, by + hsz);
    } else if (have_h) {
        ec_enc_bool(&st->ec, gather_top_partition_prob(pc, bl), 1U);
        av1_encode_sb(st, (enum BlockLevel)(bl + 1), bx,       by);
        av1_encode_sb(st, (enum BlockLevel)(bl + 1), bx + hsz, by);
    } else {
        ec_enc_bool(&st->ec, gather_left_partition_prob(pc, bl), 1U);
        av1_encode_sb(st, (enum BlockLevel)(bl + 1), bx, by);
        av1_encode_sb(st, (enum BlockLevel)(bl + 1), bx, by + hsz);
    }
}

static int av1_tile_log2(int sz, int tgt) {
    int k = 0;
    while ((sz << k) < tgt) k++;
    return k;
}

static fi_u8 *fi_av1_encode_still_frame(const fi_u16 *y_src, const fi_u16 *u_src, const fi_u16 *v_src,
                                        int w, int h, int uv_w, int uv_h,
                                        int bpc, int layout, int matrix, int qidx,
                                        fi_u8 *out_profile, fi_u8 *out_level,
                                        size_t *out_obu_len) {
    int sbw = (w + 63) >> 6;
    int sbh = (h + 63) >> 6;
    int bw  = ((w + 7) >> 3) << 1;
    int bh  = ((h + 7) >> 3) << 1;
    int rec_w = bw * 4;
    int rec_h = bh * 4;
    int ss_x = (layout == 1) ? 1 : 0;
    int ss_y = (layout == 1) ? 1 : 0;
    int rec_uv_w = rec_w >> ss_x;
    int rec_uv_h = rec_h >> ss_y;
    int min_log2_cols, max_log2_cols, min_log2_tiles, min_log2_rows, max_log2_rows;
    int tile_cols, tile_rows, tc, tr, n_tiles;
    int col_start[65], row_start[65];
    fi_u8 seq_profile = (layout == 3) ? 1 : 0;
    fi_u8 seq_level   = ((fi_u64)w * (fi_u64)h <= 2228224ULL) ? 8 :
                        (((fi_u64)w * (fi_u64)h <= 8912896ULL) ? 13 : 17);
    av1_enc_state *st;
    av1_bitwriter seq_bw, frm_bw, all_bw;
    fi_u8 **tile_bufs = NULL;
    size_t *tile_lens = NULL;
    int t_idx;

    *out_obu_len = 0;
    *out_profile = seq_profile;
    *out_level   = seq_level;

    st = (av1_enc_state *)g_freeimg_alloc.calloc_fn(1, sizeof(av1_enc_state));
    if (!st) return NULL;

    st->w = w; st->h = h; st->uv_w = uv_w; st->uv_h = uv_h;
    st->bw = bw; st->bh = bh;
    st->bpc = bpc; st->hbd = (bpc > 8) ? 1 : 0;
    st->layout = layout;
    st->dlayout = (layout == 0) ? DAV1D_PIXEL_LAYOUT_I400 :
                  ((layout == 1) ? DAV1D_PIXEL_LAYOUT_I420 : DAV1D_PIXEL_LAYOUT_I444);
    st->qidx = qidx;
    st->lossless = (qidx == 0) ? 1 : 0;
    st->dq_dc = dav1d_dq_tbl[st->hbd][qidx][0];
    st->dq_ac = dav1d_dq_tbl[st->hbd][qidx][1];
    st->src[0] = y_src; st->src[1] = u_src; st->src[2] = v_src;
    st->rec_stride[0] = rec_w;
    st->rec_stride[1] = rec_uv_w;
    st->rec_stride[2] = rec_uv_w;

    st->rec[0] = (fi_u16 *)g_freeimg_alloc.calloc_fn((size_t)rec_w * (size_t)rec_h, sizeof(fi_u16));
    if (!st->rec[0]) goto fail;
    if (layout != 0) {
        st->rec[1] = (fi_u16 *)g_freeimg_alloc.calloc_fn((size_t)rec_uv_w * (size_t)rec_uv_h, sizeof(fi_u16));
        st->rec[2] = (fi_u16 *)g_freeimg_alloc.calloc_fn((size_t)rec_uv_w * (size_t)rec_uv_h, sizeof(fi_u16));
        if (!st->rec[1] || !st->rec[2]) goto fail;
    }
    st->a_ctx = (BlockContext *)g_freeimg_alloc.calloc_fn((size_t)sbw, sizeof(BlockContext));
    if (!st->a_ctx) goto fail;

    /* Compute AV1 uniform tile grid (1 tile for all images <= 4096x2304) */
    min_log2_cols  = av1_tile_log2(64, sbw);
    max_log2_cols  = av1_tile_log2(1, (sbw < 64) ? sbw : 64);
    max_log2_rows  = av1_tile_log2(1, (sbh < 64) ? sbh : 64);
    min_log2_tiles = av1_tile_log2(64 * 36, sbw * sbh);
    if (min_log2_tiles < min_log2_cols) min_log2_tiles = min_log2_cols;
    min_log2_rows  = (min_log2_tiles > min_log2_cols) ? (min_log2_tiles - min_log2_cols) : 0;

    {
        int tw = 1 + ((sbw - 1) >> min_log2_cols);
        int th = 1 + ((sbh - 1) >> min_log2_rows);
        int sbx, sby;
        tile_cols = 0;
        for (sbx = 0; sbx < sbw; sbx += tw) col_start[tile_cols++] = sbx;
        col_start[tile_cols] = sbw;
        tile_rows = 0;
        for (sby = 0; sby < sbh; sby += th) row_start[tile_rows++] = sby;
        row_start[tile_rows] = sbh;
    }
    n_tiles = tile_cols * tile_rows;

    tile_bufs = (fi_u8 **)g_freeimg_alloc.calloc_fn((size_t)n_tiles, sizeof(fi_u8 *));
    tile_lens = (size_t *)g_freeimg_alloc.calloc_fn((size_t)n_tiles, sizeof(size_t));
    if (!tile_bufs || !tile_lens) goto fail;

    /* Encode each tile independently */
    t_idx = 0;
    for (tr = 0; tr < tile_rows; tr++) {
        for (tc = 0; tc < tile_cols; tc++, t_idx++) {
            CdfThreadContext cth;
            int sbx, sby;

            dav1d_cdf_thread_init_static(&cth, (unsigned int)qidx);
            dav1d_cdf_thread_copy(&st->cdf, &cth);

            for (sbx = col_start[tc]; sbx < col_start[tc + 1]; sbx++) {
                memset(&st->a_ctx[sbx], 0, sizeof(BlockContext));
                memset(st->a_ctx[sbx].mode,   DC_PRED, sizeof(st->a_ctx[sbx].mode));
                memset(st->a_ctx[sbx].uvmode, DC_PRED, sizeof(st->a_ctx[sbx].uvmode));
                memset(st->a_ctx[sbx].lcoef,  0x40,    sizeof(st->a_ctx[sbx].lcoef));
                memset(st->a_ctx[sbx].ccoef,  0x40,    sizeof(st->a_ctx[sbx].ccoef));
            }

            ec_init(&st->ec, 1); /* Adaptive CDF updates ON */
            st->tile_x0 = col_start[tc] * 64;
            st->tile_y0 = row_start[tr] * 64;
            st->tile_bw = (col_start[tc + 1] * 16 < st->bw) ? (col_start[tc + 1] * 16) : st->bw;
            st->tile_bh = (row_start[tr + 1] * 16 < st->bh) ? (row_start[tr + 1] * 16) : st->bh;
            for (sby = row_start[tr]; sby < row_start[tr + 1]; sby++) {
                memset(&st->l_ctx, 0, sizeof(BlockContext));
                memset(st->l_ctx.mode,   DC_PRED, sizeof(st->l_ctx.mode));
                memset(st->l_ctx.uvmode, DC_PRED, sizeof(st->l_ctx.uvmode));
                memset(st->l_ctx.lcoef,  0x40,    sizeof(st->l_ctx.lcoef));
                memset(st->l_ctx.ccoef,  0x40,    sizeof(st->l_ctx.ccoef));
                for (sbx = col_start[tc]; sbx < col_start[tc + 1]; sbx++) {
                    av1_encode_sb(st, BL_64X64, sbx * 16, sby * 16);
                }
            }
            tile_bufs[t_idx] = ec_done(&st->ec, &tile_lens[t_idx]);
            ec_free(&st->ec);
            if (!tile_bufs[t_idx]) goto fail;
        }
    }

    /* Assemble OBU_SEQUENCE_HEADER (type=1, obu_has_size_field=1 -> 0x0A) */
    memset(&seq_bw, 0, sizeof(seq_bw));
    bw_put_bits(&seq_bw, seq_profile, 3);
    bw_put_bit(&seq_bw, 1);  /* still_picture */
    bw_put_bit(&seq_bw, 1);  /* reduced_still_picture_header */
    bw_put_bits(&seq_bw, seq_level, 5);
    bw_put_bits(&seq_bw, 15, 4); /* width_bits - 1 = 15 (16 bits) */
    bw_put_bits(&seq_bw, 15, 4); /* height_bits - 1 = 15 (16 bits) */
    bw_put_bits(&seq_bw, (fi_u32)(w - 1), 16);
    bw_put_bits(&seq_bw, (fi_u32)(h - 1), 16);
    bw_put_bit(&seq_bw, 0);  /* sb128 = 0 (64x64) */
    bw_put_bit(&seq_bw, 0);  /* filter_intra = 0 */
    bw_put_bit(&seq_bw, 0);  /* intra_edge_filter = 0 */
    bw_put_bit(&seq_bw, 0);  /* super_res = 0 */
    bw_put_bit(&seq_bw, 0);  /* cdef = 0 */
    bw_put_bit(&seq_bw, 0);  /* restoration = 0 */
    /* color_config */
    bw_put_bit(&seq_bw, (unsigned int)st->hbd);
    if (seq_profile != 1) {
        bw_put_bit(&seq_bw, (layout == 0) ? 1U : 0U); /* mono_chrome */
    }
    bw_put_bit(&seq_bw, 1);       /* color_description_present = 1 */
    bw_put_bits(&seq_bw, 1, 8);   /* BT.709 primaries */
    bw_put_bits(&seq_bw, 13, 8);  /* sRGB transfer */
    bw_put_bits(&seq_bw, (fi_u32)matrix, 8);
    if (layout == 0) {
        bw_put_bit(&seq_bw, 1);   /* full_range */
    } else if (matrix == 0) {
        /* pri==BT709 && trc==SRGB && mtrx==IDENTITY: implicit 4:4:4 + full_range */
    } else {
        bw_put_bit(&seq_bw, 1);   /* full_range */
        if (seq_profile == 0) {
            bw_put_bits(&seq_bw, 0, 2); /* chroma_sample_position = UNKNOWN */
        }
    }
    if (layout != 0) {
        bw_put_bit(&seq_bw, 0);   /* separate_uv_delta_q = 0 */
    }
    bw_put_bit(&seq_bw, 0);       /* film_grain_params_present = 0 */
    bw_trailing_bits(&seq_bw);

    /* Assemble OBU_FRAME (type=6, obu_has_size_field=1 -> 0x32) */
    memset(&frm_bw, 0, sizeof(frm_bw));
    bw_put_bit(&frm_bw, 0); /* disable_cdf_update = 0 */
    bw_put_bit(&frm_bw, 0); /* allow_screen_content_tools = 0 */
    bw_put_bit(&frm_bw, 0); /* have_render_size = 0 */
    /* tile_info (uniform) */
    bw_put_bit(&frm_bw, 1);
    if (min_log2_cols < max_log2_cols) bw_put_bit(&frm_bw, 0);
    if (min_log2_rows < max_log2_rows) bw_put_bit(&frm_bw, 0);
    if (min_log2_cols > 0 || min_log2_rows > 0) {
        bw_put_bits(&frm_bw, 0, min_log2_cols + min_log2_rows); /* context_update_tile_id = 0 */
        bw_put_bits(&frm_bw, 3, 2); /* tile_size_bytes_minus_1 = 3 -> 4 bytes */
    }
    /* quant */
    bw_put_bits(&frm_bw, (fi_u32)qidx, 8);
    bw_put_bit(&frm_bw, 0); /* ydc_delta */
    if (layout != 0) {
        bw_put_bit(&frm_bw, 0); /* udc_delta */
        bw_put_bit(&frm_bw, 0); /* uac_delta */
    }
    bw_put_bit(&frm_bw, 0); /* using_qmatrix */
    /* segmentation */
    bw_put_bit(&frm_bw, 0);
    if (qidx != 0) {
        bw_put_bit(&frm_bw, 0); /* delta_q_present */
        /* loopfilter: levels=0 */
        bw_put_bits(&frm_bw, 0, 6);
        bw_put_bits(&frm_bw, 0, 6);
        bw_put_bits(&frm_bw, 0, 3); /* sharpness */
        bw_put_bit(&frm_bw, 0);     /* mode_ref_delta_enabled */
        /* tx_mode_select = 0 (TX_LARGEST) */
        bw_put_bit(&frm_bw, 0);
    }
    bw_put_bit(&frm_bw, 1); /* reduced_tx_set = 1 */
    bw_byte_align(&frm_bw);

    /* Tile group header (if >1 tile, tile_start_and_end_present = 0 + byte_align) */
    if (n_tiles > 1) {
        bw_put_bit(&frm_bw, 0);
        bw_byte_align(&frm_bw);
    }
    for (t_idx = 0; t_idx < n_tiles; t_idx++) {
        if (t_idx + 1 < n_tiles) {
            fi_u32 szm1 = (fi_u32)(tile_lens[t_idx] - 1);
            bw_push_byte(&frm_bw, (fi_u8)(szm1 & 0xFFU));
            bw_push_byte(&frm_bw, (fi_u8)((szm1 >> 8) & 0xFFU));
            bw_push_byte(&frm_bw, (fi_u8)((szm1 >> 16) & 0xFFU));
            bw_push_byte(&frm_bw, (fi_u8)((szm1 >> 24) & 0xFFU));
        }
        bw_put_bytes(&frm_bw, tile_bufs[t_idx], tile_lens[t_idx]);
    }

    /* Wrap both OBUs into final bitstream */
    memset(&all_bw, 0, sizeof(all_bw));
    if (!seq_bw.err && !frm_bw.err) {
        bw_push_byte(&all_bw, 0x0AU); /* OBU_SEQUENCE_HEADER + has_size */
        bw_put_uleb128(&all_bw, seq_bw.byte_len);
        bw_put_bytes(&all_bw, seq_bw.buf, seq_bw.byte_len);

        bw_push_byte(&all_bw, 0x32U); /* OBU_FRAME + has_size */
        bw_put_uleb128(&all_bw, frm_bw.byte_len);
        bw_put_bytes(&all_bw, frm_bw.buf, frm_bw.byte_len);
    }

    g_freeimg_alloc.free_fn(seq_bw.buf);
    g_freeimg_alloc.free_fn(frm_bw.buf);
    for (t_idx = 0; t_idx < n_tiles; t_idx++) g_freeimg_alloc.free_fn(tile_bufs[t_idx]);
    g_freeimg_alloc.free_fn(tile_bufs);
    g_freeimg_alloc.free_fn(tile_lens);
    g_freeimg_alloc.free_fn(st->rec[0]);
    g_freeimg_alloc.free_fn(st->rec[1]);
    g_freeimg_alloc.free_fn(st->rec[2]);
    g_freeimg_alloc.free_fn(st->a_ctx);
    g_freeimg_alloc.free_fn(st);

    if (all_bw.err || !all_bw.buf) {
        g_freeimg_alloc.free_fn(all_bw.buf);
        return NULL;
    }
    *out_obu_len = all_bw.byte_len;
    return all_bw.buf;

fail:
    if (tile_bufs) {
        for (t_idx = 0; t_idx < n_tiles; t_idx++) g_freeimg_alloc.free_fn(tile_bufs[t_idx]);
        g_freeimg_alloc.free_fn(tile_bufs);
    }
    g_freeimg_alloc.free_fn(tile_lens);
    g_freeimg_alloc.free_fn(st->rec[0]);
    g_freeimg_alloc.free_fn(st->rec[1]);
    g_freeimg_alloc.free_fn(st->rec[2]);
    g_freeimg_alloc.free_fn(st->a_ctx);
    g_freeimg_alloc.free_fn(st);
    return NULL;
}

static int fi_avif_save(const freeimg_io *io, freeimg_bitmap *dib,
                        freeimg_handle handle, int page, int flags, void *data) {
    int quality = flags & 0xFF;
    int lossless = ((flags & FREEIMG_AVIF_LOSSLESS) != 0 || quality == 100) ? 1 : 0;
    int subsample_420 = ((flags & FREEIMG_AVIF_SUBSAMPLE_444) == 0) ? 1 : 0;
    int qidx;
    int w, h, bpc = 8, layout = 1, matrix = 1, uv_w = 0, uv_h = 0;
    fi_u16 *yp = NULL, *up = NULL, *vp = NULL, *ap = NULL;
    fi_u8 *color_obu = NULL, *alpha_obu = NULL;
    size_t color_len = 0, alpha_len = 0;
    fi_u8 seq_prof = 0, seq_lvl = 8, a_prof = 0, a_lvl = 8;
    fi_u8 *exif_buf = NULL;
    size_t exif_len = 0;
    freeimg_icc_profile *icc = NULL;
    freeimg_tag *xmp_tag = NULL;
    fi_avif_mux_params mp;
    int ok = 0;

    (void)page;
    (void)data;
    if (!io || !dib || !handle) return 0;

    w = (int)freeimg_get_width(dib);
    h = (int)freeimg_get_height(dib);
    if (w <= 0 || h <= 0) return 0;

    if (lossless) {
        qidx = 0;
    } else {
        if (quality <= 0) quality = 75;
        if (quality > 99) quality = 99;
        qidx = ((100 - quality) * 255) / 100;
        if (qidx < 1) qidx = 1;
        if (qidx > 255) qidx = 255;
    }

    if (!fi_avif_bitmap_to_planes(dib, lossless, subsample_420,
                                  &bpc, &layout, &matrix,
                                  &yp, &up, &vp, &ap, &uv_w, &uv_h)) {
        freeimg_log_msg(FREEIMG_FIF_AVIF, FREEIMG_LOG_ERROR, "AVIF: unsupported bitmap format for encoding");
        return 0;
    }

    color_obu = fi_av1_encode_still_frame(yp, up, vp, w, h, uv_w, uv_h,
                                          bpc, layout, matrix, qidx,
                                          &seq_prof, &seq_lvl, &color_len);
    if (!color_obu) goto done;

    if (ap) {
        /* Encode alpha plane as monochrome 4:0:0 (always lossless or near-lossless) */
        int aqidx = lossless ? 0 : (qidx > 16 ? qidx / 4 : 1);
        alpha_obu = fi_av1_encode_still_frame(ap, NULL, NULL, w, h, 0, 0,
                                              bpc, 0, 1, aqidx,
                                              &a_prof, &a_lvl, &alpha_len);
        if (!alpha_obu) goto done;
    }

    /* Serialize EXIF 2.32 + GPS if attached (raw TIFF without leading Exif\0\0) */
    freeimg_exif_build_profile(dib, 0, &exif_buf, &exif_len);
    icc = freeimg_get_icc_profile(dib);
    freeimg_get_metadata(FREEIMG_MD_XMP, dib, "XMLPacket", &xmp_tag);

    memset(&mp, 0, sizeof(mp));
    mp.width           = (fi_u32)w;
    mp.height          = (fi_u32)h;
    mp.bit_depth       = (fi_u8)bpc;
    mp.seq_profile     = seq_prof;
    mp.seq_level_idx   = seq_lvl;
    mp.monochrome      = (layout == 0) ? 1 : 0;
    mp.subsample_x     = (layout == 1) ? 1 : 0;
    mp.subsample_y     = (layout == 1) ? 1 : 0;
    mp.color_primaries = 1;  /* BT.709 */
    mp.transfer_chars  = 13; /* sRGB */
    mp.matrix_coeffs   = (fi_u16)matrix;
    mp.full_range      = 1;
    mp.color_obu       = color_obu;
    mp.color_obu_size  = color_len;
    mp.alpha_obu       = alpha_obu;
    mp.alpha_obu_size  = alpha_len;
    if (icc && icc->data && icc->size > 0) {
        mp.icc_data = (const fi_u8 *)icc->data;
        mp.icc_size = (size_t)icc->size;
    }
    if (exif_buf && exif_len >= 8) {
        mp.exif_tiff_data = exif_buf;
        mp.exif_tiff_size = exif_len;
    }
    if (xmp_tag && freeimg_get_tag_value(xmp_tag) && freeimg_get_tag_length(xmp_tag) > 0) {
        mp.xmp_data = (const fi_u8 *)freeimg_get_tag_value(xmp_tag);
        mp.xmp_size = (size_t)freeimg_get_tag_length(xmp_tag);
    }

    ok = fi_avif_mux(io, handle, &mp);

done:
    g_freeimg_alloc.free_fn(exif_buf);
    g_freeimg_alloc.free_fn(color_obu);
    g_freeimg_alloc.free_fn(alpha_obu);
    g_freeimg_alloc.free_fn(yp);
    g_freeimg_alloc.free_fn(up);
    g_freeimg_alloc.free_fn(vp);
    g_freeimg_alloc.free_fn(ap);
    return ok;
}

/* =========================================================================
 * Plugin Initializer
 * ========================================================================= */

void fi_init_avif(freeimg_plugin *plugin, int format_id) {
    (void)format_id;
    plugin->format_proc               = fi_avif_format;
    plugin->description_proc          = fi_avif_desc;
    plugin->extension_proc            = fi_avif_ext;
    plugin->mime_proc                 = fi_avif_mime;
    plugin->load_proc                 = fi_avif_load;
    plugin->save_proc                 = fi_avif_save;
    plugin->validate_proc             = fi_avif_validate;
    plugin->supports_export_bpp_proc  = fi_avif_supports_bpp;
    plugin->supports_export_type_proc = fi_avif_supports_type;
    plugin->supports_icc_profiles_proc= fi_avif_supports_icc;
    plugin->supports_no_pixels_proc   = fi_avif_supports_nopix;
}
