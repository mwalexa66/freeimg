/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file fi_j2k_jp2.c
 * @brief JPEG-2000 codestream (J2K) and JP2 file format plugins backed by
 *        bundled pure-C LibOpenJPEG with custom I/O and silent logging.
 */

#include "../freeimg_plugin.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_alloc.h"
#include "../freeimg_log.h"
#include "../third_party/libopenjpeg/openjpeg.h"
#include <string.h>

typedef struct fi_opj_io {
    const freeimg_io *io;
    freeimg_handle    handle;
    long              start;
} fi_opj_io;

static void fi_opj_err_cb(const char *msg, void *u)
{
    (void)u;
    freeimg_log_puts(FREEIMG_FIF_JP2, FREEIMG_LOG_ERROR, msg);
}

static void fi_opj_warn_cb(const char *msg, void *u)
{
    (void)u;
    freeimg_log_puts(FREEIMG_FIF_JP2, FREEIMG_LOG_WARNING, msg);
}

static void fi_opj_info_cb(const char *msg, void *u)
{
    (void)u;
    freeimg_log_puts(FREEIMG_FIF_JP2, FREEIMG_LOG_INFO, msg);
}

static OPJ_SIZE_T fi_opj_read_cb(void *buf, OPJ_SIZE_T n, void *user)
{
    fi_opj_io *s = (fi_opj_io *)user;
    unsigned int r = s->io->read_proc(buf, 1U, (unsigned int)n, s->handle);
    return (r == 0U) ? (OPJ_SIZE_T)-1 : (OPJ_SIZE_T)r;
}

static OPJ_SIZE_T fi_opj_write_cb(void *buf, OPJ_SIZE_T n, void *user)
{
    fi_opj_io *s = (fi_opj_io *)user;
    return (OPJ_SIZE_T)s->io->write_proc(buf, 1U, (unsigned int)n, s->handle);
}

static OPJ_OFF_T fi_opj_skip_cb(OPJ_OFF_T n, void *user)
{
    fi_opj_io *s = (fi_opj_io *)user;
    return (s->io->seek_proc(s->handle, (long)n, SEEK_CUR) == 0) ? n : (OPJ_OFF_T)-1;
}

static OPJ_BOOL fi_opj_seek_cb(OPJ_OFF_T n, void *user)
{
    fi_opj_io *s = (fi_opj_io *)user;
    return (s->io->seek_proc(s->handle, s->start + (long)n, SEEK_SET) == 0) ? OPJ_TRUE : OPJ_FALSE;
}

static opj_stream_t *fi_opj_create_stream(fi_opj_io *s, int is_read)
{
    opj_stream_t *strm = opj_stream_default_create(is_read ? OPJ_TRUE : OPJ_FALSE);
    if (strm == NULL) return NULL;
    opj_stream_set_user_data(strm, s, NULL);
    if (is_read) {
        long cur = s->io->tell_proc(s->handle);
        long end;
        s->io->seek_proc(s->handle, 0L, SEEK_END);
        end = s->io->tell_proc(s->handle);
        s->io->seek_proc(s->handle, cur, SEEK_SET);
        opj_stream_set_user_data_length(strm, (OPJ_UINT64)(end > cur ? (end - cur) : 0));
        opj_stream_set_read_function(strm, fi_opj_read_cb);
    } else {
        opj_stream_set_write_function(strm, fi_opj_write_cb);
    }
    opj_stream_set_skip_function(strm, fi_opj_skip_cb);
    opj_stream_set_seek_function(strm, fi_opj_seek_cb);
    return strm;
}

static freeimg_bitmap *fi_opj_load_common(const freeimg_io *io, freeimg_handle handle,
                                          OPJ_CODEC_FORMAT fmt, int flags)
{
    fi_opj_io sio;
    opj_stream_t *strm;
    opj_codec_t  *codec;
    opj_dparameters_t params;
    opj_image_t *img = NULL;
    freeimg_bitmap *dib = NULL;
    unsigned int w, h, y, x;
    int header_only = ((flags & FREEIMG_LOAD_NOPIXELS) != 0);

    sio.io = io; sio.handle = handle; sio.start = io->tell_proc(handle);
    strm = fi_opj_create_stream(&sio, 1);
    if (strm == NULL) return NULL;

    codec = opj_create_decompress(fmt);
    if (codec == NULL) { opj_stream_destroy(strm); return NULL; }

    opj_set_info_handler(codec, fi_opj_info_cb, NULL);
    opj_set_warning_handler(codec, fi_opj_warn_cb, NULL);
    opj_set_error_handler(codec, fi_opj_err_cb, NULL);

    opj_set_default_decoder_parameters(&params);
    if (!opj_setup_decoder(codec, &params) || !opj_read_header(strm, codec, &img) || img == NULL) {
        if (img != NULL) opj_image_destroy(img);
        opj_destroy_codec(codec);
        opj_stream_destroy(strm);
        return NULL;
    }

    if (!header_only && (!opj_decode(codec, strm, img) || !opj_end_decompress(codec, strm))) {
        opj_image_destroy(img);
        opj_destroy_codec(codec);
        opj_stream_destroy(strm);
        return NULL;
    }

    w = (unsigned int)img->comps[0].w;
    h = (unsigned int)img->comps[0].h;

    if (img->numcomps == 1U && img->comps[0].prec <= 8U) {
        dib = freeimg_allocate_header(header_only, (int)w, (int)h, 8, 0, 0, 0);
        if (dib != NULL) {
            freeimg_rgbquad *pal = freeimg_get_palette(dib);
            for (x = 0; x < 256U; x++) {
                pal[x].red = pal[x].green = pal[x].blue = (fi_u8)x; pal[x].reserved = 0U;
            }
            if (!header_only) {
                for (y = 0; y < h; y++) {
                    fi_u8 *d = freeimg_get_scanline(dib, (int)(h - 1U - y));
                    const OPJ_INT32 *c0 = img->comps[0].data + (size_t)y * w;
                    for (x = 0; x < w; x++) {
                        int v = (int)c0[x];
                        d[x] = (fi_u8)(v < 0 ? 0 : (v > 255 ? 255 : v));
                    }
                }
            }
        }
    } else if (img->numcomps >= 3U && img->comps[0].prec <= 8U) {
        int has_a = (img->numcomps >= 4U);
        dib = freeimg_allocate_header(header_only, (int)w, (int)h, has_a ? 32 : 24, 0, 0, 0);
        if (dib != NULL && !header_only) {
            for (y = 0; y < h; y++) {
                fi_u8 *d = freeimg_get_scanline(dib, (int)(h - 1U - y));
                unsigned int step = has_a ? 4U : 3U;
                for (x = 0; x < w; x++, d += step) {
                    size_t i0 = (size_t)y * w + x;
                    size_t i1 = (size_t)(y * img->comps[1].h / h) * img->comps[1].w + (x * img->comps[1].w / w);
                    size_t i2 = (size_t)(y * img->comps[2].h / h) * img->comps[2].w + (x * img->comps[2].w / w);
                    int r = (int)img->comps[0].data[i0];
                    int g = (int)img->comps[1].data[i1];
                    int b = (int)img->comps[2].data[i2];
                    d[FREEIMG_RGBA_RED]   = (fi_u8)(r < 0 ? 0 : (r > 255 ? 255 : r));
                    d[FREEIMG_RGBA_GREEN] = (fi_u8)(g < 0 ? 0 : (g > 255 ? 255 : g));
                    d[FREEIMG_RGBA_BLUE]  = (fi_u8)(b < 0 ? 0 : (b > 255 ? 255 : b));
                    if (has_a) {
                        int a = (int)img->comps[3].data[i0];
                        d[FREEIMG_RGBA_ALPHA] = (fi_u8)(a < 0 ? 0 : (a > 255 ? 255 : a));
                    }
                }
            }
            if (has_a) freeimg_set_transparent(dib, 1);
        }
    } else if (img->numcomps == 1U && img->comps[0].prec > 8U) {
        dib = freeimg_allocate_header_t(header_only, FREEIMG_TYPE_UINT16, (int)w, (int)h, 16, 0, 0, 0);
        if (dib != NULL && !header_only) {
            for (y = 0; y < h; y++) {
                fi_u16 *d = (fi_u16 *)freeimg_get_scanline(dib, (int)(h - 1U - y));
                const OPJ_INT32 *c0 = img->comps[0].data + (size_t)y * w;
                for (x = 0; x < w; x++) d[x] = (fi_u16)(c0[x] < 0 ? 0 : (c0[x] > 65535 ? 65535 : c0[x]));
            }
        }
    }

    opj_image_destroy(img);
    opj_destroy_codec(codec);
    opj_stream_destroy(strm);
    return dib;
}

static int fi_opj_save_common(const freeimg_io *io, freeimg_bitmap *dib,
                              freeimg_handle handle, OPJ_CODEC_FORMAT fmt, int flags)
{
    fi_opj_io sio;
    opj_stream_t *strm;
    opj_codec_t *codec;
    opj_cparameters_t params;
    opj_image_cmptparm_t cmpt[4];
    opj_image_t *img;
    unsigned int w, h, bpp, ncomp, y, x, c;
    OPJ_COLOR_SPACE cs;
    int rate = (flags & 0x1FF);
    int ok;

    if (dib == NULL || !freeimg_has_pixels(dib) || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    bpp = freeimg_get_bpp(dib);
    if (bpp == 8U)      { ncomp = 1U; cs = OPJ_CLRSPC_GRAY; }
    else if (bpp == 24U) { ncomp = 3U; cs = OPJ_CLRSPC_SRGB; }
    else if (bpp == 32U) { ncomp = 4U; cs = OPJ_CLRSPC_SRGB; }
    else return 0;

    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    memset(cmpt, 0, sizeof(cmpt));
    for (c = 0; c < ncomp; c++) {
        cmpt[c].dx = 1; cmpt[c].dy = 1;
        cmpt[c].w  = (OPJ_UINT32)w; cmpt[c].h = (OPJ_UINT32)h;
        cmpt[c].prec = 8; cmpt[c].bpp = 8; cmpt[c].sgnd = 0;
    }

    img = opj_image_create((OPJ_UINT32)ncomp, cmpt, cs);
    if (img == NULL) return 0;
    img->x0 = 0; img->y0 = 0; img->x1 = (OPJ_UINT32)w; img->y1 = (OPJ_UINT32)h;

    for (y = 0; y < h; y++) {
        const fi_u8 *s = freeimg_get_scanline(dib, (int)(h - 1U - y));
        for (x = 0; x < w; x++) {
            size_t idx = (size_t)y * w + x;
            if (ncomp == 1U) {
                img->comps[0].data[idx] = (OPJ_INT32)s[x];
            } else {
                const fi_u8 *p = s + (size_t)x * ncomp;
                img->comps[0].data[idx] = (OPJ_INT32)p[FREEIMG_RGBA_RED];
                img->comps[1].data[idx] = (OPJ_INT32)p[FREEIMG_RGBA_GREEN];
                img->comps[2].data[idx] = (OPJ_INT32)p[FREEIMG_RGBA_BLUE];
                if (ncomp == 4U) img->comps[3].data[idx] = (OPJ_INT32)p[FREEIMG_RGBA_ALPHA];
            }
        }
    }

    opj_set_default_encoder_parameters(&params);
    {
        unsigned int min_dim = (w < h) ? w : h;
        int nres = 1;
        while (nres < 6 && (min_dim >> nres) >= 4U) nres++;
        params.numresolution = nres;
    }
    params.tcp_numlayers = 1;
    params.cp_disto_alloc = 1;
    params.tcp_rates[0] = (rate > 0) ? (float)rate : 16.0f;
    if (rate == 0 || rate == 1) {
        params.irreversible = 0;
        params.tcp_rates[0] = 0.0f; /* Lossless default when flags == 0 */
    } else {
        params.irreversible = 1;
    }

    codec = opj_create_compress(fmt);
    if (codec == NULL) { opj_image_destroy(img); return 0; }
    opj_set_info_handler(codec, fi_opj_info_cb, NULL);
    opj_set_warning_handler(codec, fi_opj_warn_cb, NULL);
    opj_set_error_handler(codec, fi_opj_err_cb, NULL);

    if (!opj_setup_encoder(codec, &params, img)) {
        opj_destroy_codec(codec);
        opj_image_destroy(img);
        return 0;
    }

    sio.io = io; sio.handle = handle; sio.start = io->tell_proc(handle);
    strm = fi_opj_create_stream(&sio, 0);
    if (strm == NULL) {
        opj_destroy_codec(codec);
        opj_image_destroy(img);
        return 0;
    }

    ok = (opj_start_compress(codec, img, strm) &&
          opj_encode(codec, strm) &&
          opj_end_compress(codec, strm)) ? 1 : 0;

    opj_stream_destroy(strm);
    opj_destroy_codec(codec);
    opj_image_destroy(img);
    return ok;
}

/* J2K Codestream Plugin */
static const char *fi_j2k_format(void) { return "J2K"; }
static const char *fi_j2k_desc(void)   { return "JPEG-2000 codestream"; }
static const char *fi_j2k_ext(void)    { return "j2k,j2c"; }
static const char *fi_j2k_mime(void)   { return "image/j2k"; }
static int fi_j2k_supports_bpp(int bpp) { return (bpp == 8 || bpp == 24 || bpp == 32); }
static int fi_j2k_supports_type(freeimg_type t) { return (t == FREEIMG_TYPE_BITMAP); }
static int fi_j2k_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 s[4];
    if (io->read_proc(s, 1U, 4U, handle) != 4U) return 0;
    return (s[0] == 0xFFU && s[1] == 0x4FU && s[2] == 0xFFU && s[3] == 0x51U);
}
static freeimg_bitmap *fi_j2k_load(const freeimg_io *io, freeimg_handle h, int p, int f, void *d)
{
    (void)p; (void)d;
    return fi_opj_load_common(io, h, OPJ_CODEC_J2K, f);
}
static int fi_j2k_save(const freeimg_io *io, freeimg_bitmap *dib, freeimg_handle h, int p, int f, void *d)
{
    (void)p; (void)d;
    return fi_opj_save_common(io, dib, h, OPJ_CODEC_J2K, f);
}

void fi_init_j2k(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc               = fi_j2k_format;
    plugin->description_proc          = fi_j2k_desc;
    plugin->extension_proc            = fi_j2k_ext;
    plugin->mime_proc                 = fi_j2k_mime;
    plugin->validate_proc             = fi_j2k_validate;
    plugin->load_proc                 = fi_j2k_load;
    plugin->save_proc                 = fi_j2k_save;
    plugin->supports_export_bpp_proc  = fi_j2k_supports_bpp;
    plugin->supports_export_type_proc = fi_j2k_supports_type;
}

/* JP2 File Format Plugin */
static const char *fi_jp2_format(void) { return "JP2"; }
static const char *fi_jp2_desc(void)   { return "JPEG-2000 File Format"; }
static const char *fi_jp2_ext(void)    { return "jp2"; }
static const char *fi_jp2_mime(void)   { return "image/jp2"; }
static int fi_jp2_validate(const freeimg_io *io, freeimg_handle handle)
{
    static const fi_u8 sig[12] = { 0x00, 0x00, 0x00, 0x0C, 0x6A, 0x50, 0x20, 0x20, 0x0D, 0x0A, 0x87, 0x0A };
    fi_u8 s[12];
    if (io->read_proc(s, 1U, 12U, handle) != 12U) return 0;
    return (memcmp(s, sig, 12) == 0);
}
static freeimg_bitmap *fi_jp2_load(const freeimg_io *io, freeimg_handle h, int p, int f, void *d)
{
    (void)p; (void)d;
    return fi_opj_load_common(io, h, OPJ_CODEC_JP2, f);
}
static int fi_jp2_save(const freeimg_io *io, freeimg_bitmap *dib, freeimg_handle h, int p, int f, void *d)
{
    (void)p; (void)d;
    return fi_opj_save_common(io, dib, h, OPJ_CODEC_JP2, f);
}

void fi_init_jp2(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc               = fi_jp2_format;
    plugin->description_proc          = fi_jp2_desc;
    plugin->extension_proc            = fi_jp2_ext;
    plugin->mime_proc                 = fi_jp2_mime;
    plugin->validate_proc             = fi_jp2_validate;
    plugin->load_proc                 = fi_jp2_load;
    plugin->save_proc                 = fi_jp2_save;
    plugin->supports_export_bpp_proc  = fi_j2k_supports_bpp;
    plugin->supports_export_type_proc = fi_j2k_supports_type;
}
