/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file fi_jpeg.c
 * @brief JPEG format plugin backed by bundled pure-C LibJPEG with custom
 *        I/O, full EXIF 2.32 + GPS geotagging APP1 read & write, IPTC APP13,
 *        XMP APP1, ICC APP2, and silent customizable error logging.
 */

#include "../freeimg_plugin.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_metadata.h"
#include "../freeimg_exif.h"
#include "../freeimg_toolkit.h"
#include "../freeimg_alloc.h"
#include "../freeimg_log.h"
#include "../core/fi_sbuf.h"
#include <setjmp.h>
#include <stdio.h>
#include <string.h>

#include "../third_party/libjpeg/jinclude.h"
#include "../third_party/libjpeg/jpeglib.h"
#include "../third_party/libjpeg/jerror.h"

#define FI_JPEG_BUF_SIZE 8192

typedef struct fi_jpeg_err {
    struct jpeg_error_mgr pub;
    jmp_buf               jb;
} fi_jpeg_err;

static void fi_jpeg_error_exit(j_common_ptr cinfo)
{
    fi_jpeg_err *e = (fi_jpeg_err *)cinfo->err;
    char msg[JMSG_LENGTH_MAX];
    (*cinfo->err->format_message)(cinfo, msg);
    freeimg_log_puts(FREEIMG_FIF_JPEG, FREEIMG_LOG_ERROR, msg);
    longjmp(e->jb, 1);
}

static void fi_jpeg_output_msg(j_common_ptr cinfo)
{
    char msg[JMSG_LENGTH_MAX];
    (*cinfo->err->format_message)(cinfo, msg);
    freeimg_log_puts(FREEIMG_FIF_JPEG, FREEIMG_LOG_WARNING, msg);
}

typedef struct fi_jpeg_src {
    struct jpeg_source_mgr pub;
    const freeimg_io      *io;
    freeimg_handle         handle;
    JOCTET                 buf[FI_JPEG_BUF_SIZE];
    int                    sof;
} fi_jpeg_src;

static void fi_jsrc_init(j_decompress_ptr cinfo)
{
    ((fi_jpeg_src *)cinfo->src)->sof = 1;
}

static boolean fi_jsrc_fill(j_decompress_ptr cinfo)
{
    fi_jpeg_src *s = (fi_jpeg_src *)cinfo->src;
    unsigned int n = s->io->read_proc(s->buf, 1U, FI_JPEG_BUF_SIZE, s->handle);
    if (n == 0U) {
        if (s->sof) ERREXIT(cinfo, JERR_INPUT_EMPTY);
        s->buf[0] = (JOCTET)0xFF;
        s->buf[1] = (JOCTET)JPEG_EOI;
        n = 2U;
    }
    s->pub.next_input_byte = s->buf;
    s->pub.bytes_in_buffer = (size_t)n;
    s->sof = 0;
    return TRUE;
}

static void fi_jsrc_skip(j_decompress_ptr cinfo, long num_bytes)
{
    fi_jpeg_src *s = (fi_jpeg_src *)cinfo->src;
    if (num_bytes > 0L) {
        while (num_bytes > (long)s->pub.bytes_in_buffer) {
            num_bytes -= (long)s->pub.bytes_in_buffer;
            fi_jsrc_fill(cinfo);
        }
        s->pub.next_input_byte += (size_t)num_bytes;
        s->pub.bytes_in_buffer -= (size_t)num_bytes;
    }
}

static void fi_jsrc_term(j_decompress_ptr cinfo) { (void)cinfo; }

typedef struct fi_jpeg_dst {
    struct jpeg_destination_mgr pub;
    const freeimg_io           *io;
    freeimg_handle              handle;
    JOCTET                      buf[FI_JPEG_BUF_SIZE];
} fi_jpeg_dst;

static void fi_jdst_init(j_compress_ptr cinfo)
{
    fi_jpeg_dst *d = (fi_jpeg_dst *)cinfo->dest;
    d->pub.next_output_byte = d->buf;
    d->pub.free_in_buffer   = FI_JPEG_BUF_SIZE;
}

static boolean fi_jdst_empty(j_compress_ptr cinfo)
{
    fi_jpeg_dst *d = (fi_jpeg_dst *)cinfo->dest;
    if (d->io->write_proc(d->buf, 1U, FI_JPEG_BUF_SIZE, d->handle) != FI_JPEG_BUF_SIZE) {
        ERREXIT(cinfo, JERR_FILE_WRITE);
    }
    d->pub.next_output_byte = d->buf;
    d->pub.free_in_buffer   = FI_JPEG_BUF_SIZE;
    return TRUE;
}

static void fi_jdst_term(j_compress_ptr cinfo)
{
    fi_jpeg_dst *d = (fi_jpeg_dst *)cinfo->dest;
    size_t n = FI_JPEG_BUF_SIZE - d->pub.free_in_buffer;
    if (n > 0) {
        if (d->io->write_proc(d->buf, 1U, (unsigned int)n, d->handle) != (unsigned int)n) {
            ERREXIT(cinfo, JERR_FILE_WRITE);
        }
    }
}

static const char *fi_jpeg_format(void) { return "JPEG"; }
static const char *fi_jpeg_desc(void)   { return "JPEG - JFIF Compliant"; }
static const char *fi_jpeg_ext(void)    { return "jpg,jif,jpeg,jpe"; }
static const char *fi_jpeg_mime(void)   { return "image/jpeg"; }
static int fi_jpeg_supports_bpp(int bpp)  { return (bpp == 8 || bpp == 24); }
static int fi_jpeg_supports_type(freeimg_type t) { return (t == FREEIMG_TYPE_BITMAP); }
static int fi_jpeg_supports_icc(void)   { return 1; }
static int fi_jpeg_supports_nopix(void) { return 1; }

static int fi_jpeg_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 sig[2];
    if (io->read_proc(sig, 1U, 2U, handle) != 2U) return 0;
    return (sig[0] == 0xFFU && sig[1] == 0xD8U);
}

static void fi_jpeg_read_markers(j_decompress_ptr cinfo, freeimg_bitmap *dib)
{
    jpeg_saved_marker_ptr m;
    fi_u8 *icc_buf = NULL;
    size_t icc_len = 0;

    for (m = cinfo->marker_list; m != NULL; m = m->next) {
        if (m->marker == JPEG_COM && m->data_length > 0U) {
            char *s = fi_strndup((const char *)m->data, (size_t)m->data_length);
            if (s != NULL) {
                freeimg_set_metadata_key_value(FREEIMG_MD_COMMENTS, dib, "Comment", s);
                g_freeimg_alloc.free_fn(s);
            }
        } else if (m->marker == JPEG_APP0 + 1) {
            if (m->data_length >= 14U && memcmp(m->data, "Exif\0\0", 6) == 0) {
                freeimg_tag *raw = freeimg_create_tag();
                if (raw != NULL) {
                    freeimg_set_tag_key(raw, "ExifRaw");
                    freeimg_set_tag_type(raw, FREEIMG_MDT_UNDEFINED);
                    freeimg_set_tag_count(raw, (fi_u32)m->data_length);
                    freeimg_set_tag_length(raw, (fi_u32)m->data_length);
                    freeimg_set_tag_value(raw, m->data);
                    freeimg_set_metadata(FREEIMG_MD_EXIF_RAW, dib, "ExifRaw", raw);
                    freeimg_delete_tag(raw);
                }
                freeimg_exif_read_profile(dib, m->data, (size_t)m->data_length);
            } else if (m->data_length > 29U &&
                       memcmp(m->data, "http://ns.adobe.com/xap/1.0/\0", 29) == 0) {
                freeimg_tag *xt = freeimg_create_tag();
                if (xt != NULL) {
                    fi_u32 xlen = (fi_u32)(m->data_length - 29U);
                    freeimg_set_tag_key(xt, "XMLPacket");
                    freeimg_set_tag_type(xt, FREEIMG_MDT_BYTE);
                    freeimg_set_tag_count(xt, xlen);
                    freeimg_set_tag_length(xt, xlen);
                    freeimg_set_tag_value(xt, m->data + 29);
                    freeimg_set_metadata(FREEIMG_MD_XMP, dib, "XMLPacket", xt);
                    freeimg_delete_tag(xt);
                }
            }
        } else if (m->marker == JPEG_APP0 + 2 && m->data_length > 14U &&
                   memcmp(m->data, "ICC_PROFILE\0", 12) == 0) {
            size_t chunk = (size_t)(m->data_length - 14U);
            fi_u8 *nb = (fi_u8 *)g_freeimg_alloc.realloc_fn(icc_buf, icc_len + chunk);
            if (nb != NULL) {
                memcpy(nb + icc_len, m->data + 14, chunk);
                icc_buf = nb;
                icc_len += chunk;
            }
        } else if (m->marker == JPEG_APP0 + 13 && m->data_length > 14U &&
                   memcmp(m->data, "Photoshop 3.0\0", 14) == 0) {
            /* Scan 8BIM resources for 0x0404 IPTC */
            size_t pos = 14;
            while (pos + 12 <= (size_t)m->data_length) {
                fi_u16 rid;
                fi_u8 namelen;
                fi_u32 rsize;
                if (memcmp(m->data + pos, "8BIM", 4) != 0) break;
                rid     = fi_read_be16(m->data + pos + 4);
                namelen = m->data[pos + 6];
                pos += 7 + (size_t)namelen;
                if ((namelen & 1U) == 0U) pos++;
                if (pos + 4 > (size_t)m->data_length) break;
                rsize = fi_read_be32(m->data + pos);
                pos += 4;
                if (pos + (size_t)rsize > (size_t)m->data_length) break;
                if (rid == 0x0404U) {
                    freeimg_iptc_read_profile(dib, m->data + pos, (size_t)rsize);
                }
                pos += (size_t)rsize;
                if (rsize & 1U) pos++;
            }
        }
    }

    if (icc_buf != NULL && icc_len > 0) {
        freeimg_create_icc_profile(dib, icc_buf, (long)icc_len);
        g_freeimg_alloc.free_fn(icc_buf);
    }
}

static freeimg_bitmap *fi_jpeg_load(const freeimg_io *io, freeimg_handle handle,
                                    int page, int flags, void *data)
{
    struct jpeg_decompress_struct cinfo;
    fi_jpeg_err jerr;
    fi_jpeg_src jsrc;
    freeimg_bitmap * volatile dib = NULL;
    int header_only = ((flags & FREEIMG_LOAD_NOPIXELS) != 0);
    int bpp;
    unsigned int y, x;
    JSAMPARRAY scanline;
    (void)page;
    (void)data;

    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit     = fi_jpeg_error_exit;
    jerr.pub.output_message = fi_jpeg_output_msg;

    if (setjmp(jerr.jb) != 0) {
        jpeg_destroy_decompress(&cinfo);
        if (dib != NULL) freeimg_unload(dib);
        return NULL;
    }

    jpeg_create_decompress(&cinfo);
    jsrc.pub.init_source       = fi_jsrc_init;
    jsrc.pub.fill_input_buffer = fi_jsrc_fill;
    jsrc.pub.skip_input_data   = fi_jsrc_skip;
    jsrc.pub.resync_to_restart = jpeg_resync_to_restart;
    jsrc.pub.term_source       = fi_jsrc_term;
    jsrc.pub.bytes_in_buffer   = 0;
    jsrc.pub.next_input_byte   = NULL;
    jsrc.io                    = io;
    jsrc.handle                = handle;
    cinfo.src                  = &jsrc.pub;

    jpeg_save_markers(&cinfo, JPEG_COM, 0xFFFF);
    jpeg_save_markers(&cinfo, JPEG_APP0 + 1, 0xFFFF);
    jpeg_save_markers(&cinfo, JPEG_APP0 + 2, 0xFFFF);
    jpeg_save_markers(&cinfo, JPEG_APP0 + 13, 0xFFFF);

    (void)jpeg_read_header(&cinfo, TRUE);

    if (flags & FREEIMG_JPEG_FAST)     cinfo.dct_method = JDCT_IFAST;
    if (flags & FREEIMG_JPEG_ACCURATE) cinfo.dct_method = JDCT_ISLOW;
    if (flags & FREEIMG_JPEG_GREYSCALE) {
        cinfo.out_color_space = JCS_GRAYSCALE;
    } else if (cinfo.jpeg_color_space == JCS_CMYK || cinfo.jpeg_color_space == JCS_YCCK) {
        cinfo.out_color_space = JCS_CMYK;
    } else if (cinfo.jpeg_color_space != JCS_GRAYSCALE) {
        cinfo.out_color_space = JCS_RGB;
    }

    jpeg_calc_output_dimensions(&cinfo);
    if (cinfo.out_color_space == JCS_GRAYSCALE) {
        bpp = 8;
    } else if (cinfo.out_color_space == JCS_CMYK && (flags & FREEIMG_JPEG_CMYK)) {
        bpp = 32;
    } else {
        bpp = 24;
    }

    dib = freeimg_allocate_header(header_only, (int)cinfo.output_width, (int)cinfo.output_height, bpp, 0, 0, 0);
    if (dib == NULL) {
        jpeg_destroy_decompress(&cinfo);
        return NULL;
    }

    if (bpp == 8) {
        freeimg_rgbquad *pal = freeimg_get_palette(dib);
        for (x = 0; x < 256U; x++) {
            pal[x].red = pal[x].green = pal[x].blue = (fi_u8)x; pal[x].reserved = 0U;
        }
    }
    if (cinfo.density_unit == 1) {
        freeimg_set_dots_per_meter_x(dib, (unsigned int)(cinfo.X_density * 39.3700787 + 0.5));
        freeimg_set_dots_per_meter_y(dib, (unsigned int)(cinfo.Y_density * 39.3700787 + 0.5));
    } else if (cinfo.density_unit == 2) {
        freeimg_set_dots_per_meter_x(dib, (unsigned int)cinfo.X_density * 100U);
        freeimg_set_dots_per_meter_y(dib, (unsigned int)cinfo.Y_density * 100U);
    }

    fi_jpeg_read_markers(&cinfo, dib);

    if (!header_only) {
        (void)jpeg_start_decompress(&cinfo);
        scanline = (*cinfo.mem->alloc_sarray)((j_common_ptr)&cinfo, JPOOL_IMAGE,
                                              cinfo.output_width * (JDIMENSION)cinfo.output_components, 1);
        for (y = 0; y < cinfo.output_height; y++) {
            fi_u8 *dst = freeimg_get_scanline(dib, (int)(cinfo.output_height - 1U - y));
            (void)jpeg_read_scanlines(&cinfo, scanline, 1);
            if (bpp == 8) {
                memcpy(dst, scanline[0], cinfo.output_width);
            } else if (cinfo.out_color_space == JCS_CMYK && bpp == 32) {
                const fi_u8 *s = (const fi_u8 *)scanline[0];
                for (x = 0; x < cinfo.output_width; x++, s += 4, dst += 4) {
                    dst[0] = (fi_u8)(255U - s[0]);
                    dst[1] = (fi_u8)(255U - s[1]);
                    dst[2] = (fi_u8)(255U - s[2]);
                    dst[3] = (fi_u8)(255U - s[3]);
                }
                freeimg_get_icc_profile(dib)->flags |= FREEIMG_ICC_COLOR_IS_CMYK;
            } else if (cinfo.out_color_space == JCS_CMYK) {
                /* Convert Adobe inverted CMYK to RGB */
                const fi_u8 *s = (const fi_u8 *)scanline[0];
                for (x = 0; x < cinfo.output_width; x++, s += 4, dst += 3) {
                    unsigned int k = s[3];
                    dst[FREEIMG_RGBA_RED]   = (fi_u8)((s[0] * k + 127U) / 255U);
                    dst[FREEIMG_RGBA_GREEN] = (fi_u8)((s[1] * k + 127U) / 255U);
                    dst[FREEIMG_RGBA_BLUE]  = (fi_u8)((s[2] * k + 127U) / 255U);
                }
            } else {
                const fi_u8 *s = (const fi_u8 *)scanline[0];
                for (x = 0; x < cinfo.output_width; x++, s += 3, dst += 3) {
                    dst[FREEIMG_RGBA_RED]   = s[0];
                    dst[FREEIMG_RGBA_GREEN] = s[1];
                    dst[FREEIMG_RGBA_BLUE]  = s[2];
                }
            }
        }
        (void)jpeg_finish_decompress(&cinfo);
    }

    jpeg_destroy_decompress(&cinfo);

    /* Optional EXIF auto-orientation */
    if (!header_only && (flags & FREEIMG_JPEG_EXIFROTATE)) {
        freeimg_tag *orient = NULL;
        if (freeimg_get_metadata(FREEIMG_MD_EXIF_MAIN, dib, "Orientation", &orient) &&
            freeimg_get_tag_value(orient) != NULL) {
            fi_u16 o = *(const fi_u16 *)freeimg_get_tag_value(orient);
            freeimg_bitmap *rot = NULL;
            if      (o == 3U) rot = freeimg_rotate(dib, 180.0, NULL);
            else if (o == 6U) rot = freeimg_rotate(dib, 270.0, NULL);
            else if (o == 8U) rot = freeimg_rotate(dib, 90.0, NULL);
            if (rot != NULL) {
                freeimg_unload(dib);
                dib = rot;
            }
        }
    }

    return dib;
}

static int fi_jpeg_save(const freeimg_io *io, freeimg_bitmap *dib,
                        freeimg_handle handle, int page, int flags, void *data)
{
    struct jpeg_compress_struct cinfo;
    fi_jpeg_err jerr;
    fi_jpeg_dst jdst;
    unsigned int w, h, bpp, y, x;
    volatile int quality = 75;
    fi_u8 * volatile row_buf = NULL;
    (void)page;
    (void)data;

    if (dib == NULL || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    bpp = freeimg_get_bpp(dib);
    if (bpp != 8U && bpp != 24U) return 0;

    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);

    if ((flags & 0x7F) > 0 && (flags & 0x7F) <= 100) quality = (flags & 0x7F);
    else if (flags & FREEIMG_JPEG_QUALITYSUPERB)  quality = 100;
    else if (flags & FREEIMG_JPEG_QUALITYGOOD)    quality = 75;
    else if (flags & FREEIMG_JPEG_QUALITYNORMAL)  quality = 50;
    else if (flags & FREEIMG_JPEG_QUALITYAVERAGE) quality = 25;
    else if (flags & FREEIMG_JPEG_QUALITYBAD)     quality = 10;

    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit     = fi_jpeg_error_exit;
    jerr.pub.output_message = fi_jpeg_output_msg;

    if (setjmp(jerr.jb) != 0) {
        jpeg_destroy_compress(&cinfo);
        g_freeimg_alloc.free_fn(row_buf);
        return 0;
    }

    jpeg_create_compress(&cinfo);
    jdst.pub.init_destination    = fi_jdst_init;
    jdst.pub.empty_output_buffer = fi_jdst_empty;
    jdst.pub.term_destination    = fi_jdst_term;
    jdst.io                      = io;
    jdst.handle                  = handle;
    cinfo.dest                   = &jdst.pub;

    cinfo.image_width      = (JDIMENSION)w;
    cinfo.image_height     = (JDIMENSION)h;
    cinfo.input_components = (bpp == 8U) ? 1 : 3;
    cinfo.in_color_space   = (bpp == 8U) ? JCS_GRAYSCALE : JCS_RGB;

    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, quality, (flags & FREEIMG_JPEG_BASELINE) ? TRUE : FALSE);
    if (flags & FREEIMG_JPEG_OPTIMIZE)    cinfo.optimize_coding = TRUE;
    if (flags & FREEIMG_JPEG_PROGRESSIVE) jpeg_simple_progression(&cinfo);

    if (bpp == 24U) {
        if (flags & FREEIMG_JPEG_SUBSAMPLING_444) {
            cinfo.comp_info[0].h_samp_factor = 1; cinfo.comp_info[0].v_samp_factor = 1;
        } else if (flags & FREEIMG_JPEG_SUBSAMPLING_422) {
            cinfo.comp_info[0].h_samp_factor = 2; cinfo.comp_info[0].v_samp_factor = 1;
        } else if (flags & FREEIMG_JPEG_SUBSAMPLING_411) {
            cinfo.comp_info[0].h_samp_factor = 4; cinfo.comp_info[0].v_samp_factor = 1;
        }
    }

    cinfo.density_unit = 1;
    cinfo.X_density = (UINT16)(freeimg_get_dots_per_meter_x(dib) / 39.3700787 + 0.5);
    cinfo.Y_density = (UINT16)(freeimg_get_dots_per_meter_y(dib) / 39.3700787 + 0.5);

    jpeg_start_compress(&cinfo, TRUE);

    /* Write EXIF + GPS APP1 marker (built fresh from structured tags including GPS!) */
    {
        fi_u8 *exif_buf = NULL;
        size_t exif_len = 0;
        if (freeimg_exif_build_profile(dib, 1, &exif_buf, &exif_len)) {
            if (exif_len <= 65533) {
                jpeg_write_marker(&cinfo, JPEG_APP0 + 1, exif_buf, (unsigned int)exif_len);
            }
            g_freeimg_alloc.free_fn(exif_buf);
        } else {
            freeimg_tag *raw = NULL;
            if (freeimg_get_metadata(FREEIMG_MD_EXIF_RAW, dib, "ExifRaw", &raw) &&
                freeimg_get_tag_value(raw) != NULL && freeimg_get_tag_length(raw) <= 65533U) {
                jpeg_write_marker(&cinfo, JPEG_APP0 + 1,
                                  (const JOCTET *)freeimg_get_tag_value(raw),
                                  (unsigned int)freeimg_get_tag_length(raw));
            }
        }
    }

    /* Write XMP APP1 marker */
    {
        freeimg_tag *xt = NULL;
        if (freeimg_get_metadata(FREEIMG_MD_XMP, dib, "XMLPacket", &xt) &&
            freeimg_get_tag_value(xt) != NULL && freeimg_get_tag_length(xt) + 29U <= 65533U) {
            fi_u32 xlen = freeimg_get_tag_length(xt);
            fi_u8 *xbuf = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)xlen + 29);
            if (xbuf != NULL) {
                memcpy(xbuf, "http://ns.adobe.com/xap/1.0/\0", 29);
                memcpy(xbuf + 29, freeimg_get_tag_value(xt), (size_t)xlen);
                jpeg_write_marker(&cinfo, JPEG_APP0 + 1, xbuf, (unsigned int)(xlen + 29U));
                g_freeimg_alloc.free_fn(xbuf);
            }
        }
    }

    /* Write ICC profile APP2 marker */
    {
        freeimg_icc_profile *icc = freeimg_get_icc_profile(dib);
        if (icc != NULL && icc->data != NULL && icc->size > 0U && icc->size <= 65519U) {
            fi_u8 *ibuf = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)icc->size + 14);
            if (ibuf != NULL) {
                memcpy(ibuf, "ICC_PROFILE\0", 12);
                ibuf[12] = 1U;
                ibuf[13] = 1U;
                memcpy(ibuf + 14, icc->data, (size_t)icc->size);
                jpeg_write_marker(&cinfo, JPEG_APP0 + 2, ibuf, (unsigned int)(icc->size + 14U));
                g_freeimg_alloc.free_fn(ibuf);
            }
        }
    }

    /* Write Comment marker */
    {
        freeimg_tag *ct = NULL;
        if (freeimg_get_metadata(FREEIMG_MD_COMMENTS, dib, "Comment", &ct) &&
            freeimg_get_tag_value(ct) != NULL) {
            const char *cs = (const char *)freeimg_get_tag_value(ct);
            size_t clen = strlen(cs);
            if (clen > 0 && clen <= 65533) {
                jpeg_write_marker(&cinfo, JPEG_COM, (const JOCTET *)cs, (unsigned int)clen);
            }
        }
    }

    row_buf = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)w * (size_t)cinfo.input_components);
    if (row_buf == NULL) {
        jpeg_destroy_compress(&cinfo);
        return 0;
    }

    for (y = 0; y < h; y++) {
        const fi_u8 *src = freeimg_get_scanline(dib, (int)(h - 1U - y));
        JSAMPROW rp[1];
        if (bpp == 8U) {
            memcpy(row_buf, src, w);
        } else {
            fi_u8 *d = row_buf;
            for (x = 0; x < w; x++, src += 3, d += 3) {
                d[0] = src[FREEIMG_RGBA_RED];
                d[1] = src[FREEIMG_RGBA_GREEN];
                d[2] = src[FREEIMG_RGBA_BLUE];
            }
        }
        rp[0] = (JSAMPROW)row_buf;
        (void)jpeg_write_scanlines(&cinfo, rp, 1);
    }

    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);
    g_freeimg_alloc.free_fn(row_buf);
    return 1;
}

void fi_init_jpeg(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc                = fi_jpeg_format;
    plugin->description_proc           = fi_jpeg_desc;
    plugin->extension_proc             = fi_jpeg_ext;
    plugin->mime_proc                  = fi_jpeg_mime;
    plugin->validate_proc              = fi_jpeg_validate;
    plugin->load_proc                  = fi_jpeg_load;
    plugin->save_proc                  = fi_jpeg_save;
    plugin->supports_export_bpp_proc   = fi_jpeg_supports_bpp;
    plugin->supports_export_type_proc  = fi_jpeg_supports_type;
    plugin->supports_icc_profiles_proc = fi_jpeg_supports_icc;
    plugin->supports_no_pixels_proc    = fi_jpeg_supports_nopix;
}
