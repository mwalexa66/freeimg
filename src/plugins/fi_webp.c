/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file fi_webp.c
 * @brief WebP format plugin backed by bundled pure-C LibWebP with full
 *        lossy/lossless RGB/RGBA and EXIF + GPS + XMP + ICC WebPMux support.
 */

#include "../freeimg_plugin.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_metadata.h"
#include "../freeimg_exif.h"
#include "../freeimg_alloc.h"
#include "../third_party/libwebp/src/webp/decode.h"
#include "../third_party/libwebp/src/webp/encode.h"
#include "../third_party/libwebp/src/webp/mux.h"
#include <string.h>

static const char *fi_webp_format(void) { return "WEBP"; }
static const char *fi_webp_desc(void)   { return "Google WebP image format"; }
static const char *fi_webp_ext(void)    { return "webp"; }
static const char *fi_webp_mime(void)   { return "image/webp"; }
static int fi_webp_supports_bpp(int bpp)  { return (bpp == 24 || bpp == 32); }
static int fi_webp_supports_type(freeimg_type t) { return (t == FREEIMG_TYPE_BITMAP); }
static int fi_webp_supports_icc(void)   { return 1; }
static int fi_webp_supports_nopix(void) { return 1; }

static int fi_webp_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 hdr[12];
    if (io->read_proc(hdr, 1U, 12U, handle) != 12U) return 0;
    return (memcmp(hdr, "RIFF", 4) == 0 && memcmp(hdr + 8, "WEBP", 4) == 0);
}

static fi_u8 *fi_webp_read_all(const freeimg_io *io, freeimg_handle handle, size_t *out_len)
{
    long start = io->tell_proc(handle);
    long end;
    size_t len;
    fi_u8 *buf;

    io->seek_proc(handle, 0L, SEEK_END);
    end = io->tell_proc(handle);
    io->seek_proc(handle, start, SEEK_SET);
    if (end <= start) return NULL;
    len = (size_t)(end - start);
    buf = (fi_u8 *)g_freeimg_alloc.malloc_fn(len);
    if (buf == NULL) return NULL;
    if (io->read_proc(buf, 1U, (unsigned int)len, handle) != (unsigned int)len) {
        g_freeimg_alloc.free_fn(buf);
        return NULL;
    }
    *out_len = len;
    return buf;
}

static freeimg_bitmap *fi_webp_load(const freeimg_io *io, freeimg_handle handle,
                                    int page, int flags, void *data)
{
    size_t raw_len = 0;
    fi_u8 *raw;
    WebPBitstreamFeatures feat;
    freeimg_bitmap *dib;
    int bpp;
    int header_only = ((flags & FREEIMG_LOAD_NOPIXELS) != 0);
    WebPData wp_data;
    WebPMux *mux;
    (void)page;
    (void)data;

    raw = fi_webp_read_all(io, handle, &raw_len);
    if (raw == NULL) return NULL;

    if (WebPGetFeatures(raw, raw_len, &feat) != VP8_STATUS_OK) {
        g_freeimg_alloc.free_fn(raw);
        return NULL;
    }

    bpp = feat.has_alpha ? 32 : 24;
    dib = freeimg_allocate_header(header_only, feat.width, feat.height, bpp, 0, 0, 0);
    if (dib == NULL) {
        g_freeimg_alloc.free_fn(raw);
        return NULL;
    }

    if (!header_only) {
        unsigned int pitch = freeimg_get_pitch(dib);
        int stride = -(int)pitch;
        fi_u8 *top_row = freeimg_get_scanline(dib, feat.height - 1);
        fi_u8 *res = NULL;
        (void)stride;

        /* Decode top-down into temp or directly bottom-up via row flip */
        {
            fi_u8 *tmp = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)pitch * (size_t)feat.height);
            int y;
            (void)top_row;
            if (tmp == NULL) {
                freeimg_unload(dib);
                g_freeimg_alloc.free_fn(raw);
                return NULL;
            }
#if FREEIMG_COLORORDER == FREEIMG_COLORORDER_BGR
            if (bpp == 32) {
                res = WebPDecodeBGRAInto(raw, raw_len, tmp, (size_t)pitch * (size_t)feat.height, (int)pitch);
            } else {
                res = WebPDecodeBGRInto(raw, raw_len, tmp, (size_t)pitch * (size_t)feat.height, (int)pitch);
            }
#else
            if (bpp == 32) {
                res = WebPDecodeRGBAInto(raw, raw_len, tmp, (size_t)pitch * (size_t)feat.height, (int)pitch);
            } else {
                res = WebPDecodeRGBInto(raw, raw_len, tmp, (size_t)pitch * (size_t)feat.height, (int)pitch);
            }
#endif
            if (res == NULL) {
                g_freeimg_alloc.free_fn(tmp);
                freeimg_unload(dib);
                g_freeimg_alloc.free_fn(raw);
                return NULL;
            }
            for (y = 0; y < feat.height; y++) {
                memcpy(freeimg_get_scanline(dib, feat.height - 1 - y),
                       tmp + (size_t)y * pitch, pitch);
            }
            g_freeimg_alloc.free_fn(tmp);
        }
        if (bpp == 32) freeimg_set_transparent(dib, 1);
    }

    /* Extract ICC, EXIF (+ GPS!), and XMP chunks via WebPMux */
    wp_data.bytes = raw;
    wp_data.size  = raw_len;
    mux = WebPMuxCreate(&wp_data, 0);
    if (mux != NULL) {
        WebPData chunk;
        if (WebPMuxGetChunk(mux, "ICCP", &chunk) == WEBP_MUX_OK && chunk.size > 0) {
            freeimg_create_icc_profile(dib, chunk.bytes, (long)chunk.size);
        }
        if (WebPMuxGetChunk(mux, "EXIF", &chunk) == WEBP_MUX_OK && chunk.size > 8) {
            freeimg_exif_read_profile(dib, chunk.bytes, chunk.size);
        }
        if (WebPMuxGetChunk(mux, "XMP ", &chunk) == WEBP_MUX_OK && chunk.size > 0) {
            freeimg_tag *xt = freeimg_create_tag();
            if (xt != NULL) {
                freeimg_set_tag_key(xt, "XMLPacket");
                freeimg_set_tag_type(xt, FREEIMG_MDT_BYTE);
                freeimg_set_tag_count(xt, (fi_u32)chunk.size);
                freeimg_set_tag_length(xt, (fi_u32)chunk.size);
                freeimg_set_tag_value(xt, chunk.bytes);
                freeimg_set_metadata(FREEIMG_MD_XMP, dib, "XMLPacket", xt);
                freeimg_delete_tag(xt);
            }
        }
        WebPMuxDelete(mux);
    }

    g_freeimg_alloc.free_fn(raw);
    return dib;
}

static int fi_webp_save(const freeimg_io *io, freeimg_bitmap *dib,
                        freeimg_handle handle, int page, int flags, void *data)
{
    unsigned int w, h, bpp, pitch, y;
    fi_u8 *topdown;
    fi_u8 *enc_buf = NULL;
    size_t enc_len = 0;
    float quality = 75.0f;
    int lossless = ((flags & FREEIMG_WEBP_LOSSLESS) != 0);
    fi_u8 *exif_buf = NULL;
    size_t exif_len = 0;
    int has_meta = 0;
    freeimg_icc_profile *icc;
    freeimg_tag *xt = NULL;
    (void)page;
    (void)data;

    if (dib == NULL || !freeimg_has_pixels(dib) || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) {
        return 0;
    }
    bpp = freeimg_get_bpp(dib);
    if (bpp != 24U && bpp != 32U) return 0;

    if ((flags & 0xFF) > 0 && (flags & 0xFF) <= 100) {
        quality = (float)(flags & 0xFF);
    }

    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    pitch = freeimg_get_pitch(dib);
    topdown = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)pitch * (size_t)h);
    if (topdown == NULL) return 0;

    for (y = 0; y < h; y++) {
        memcpy(topdown + (size_t)y * pitch, freeimg_get_scanline(dib, (int)(h - 1U - y)), pitch);
    }

#if FREEIMG_COLORORDER == FREEIMG_COLORORDER_BGR
    if (bpp == 32U) {
        enc_len = lossless ? WebPEncodeLosslessBGRA(topdown, (int)w, (int)h, (int)pitch, &enc_buf)
                           : WebPEncodeBGRA(topdown, (int)w, (int)h, (int)pitch, quality, &enc_buf);
    } else {
        enc_len = lossless ? WebPEncodeLosslessBGR(topdown, (int)w, (int)h, (int)pitch, &enc_buf)
                           : WebPEncodeBGR(topdown, (int)w, (int)h, (int)pitch, quality, &enc_buf);
    }
#else
    if (bpp == 32U) {
        enc_len = lossless ? WebPEncodeLosslessRGBA(topdown, (int)w, (int)h, (int)pitch, &enc_buf)
                           : WebPEncodeRGBA(topdown, (int)w, (int)h, (int)pitch, quality, &enc_buf);
    } else {
        enc_len = lossless ? WebPEncodeLosslessRGB(topdown, (int)w, (int)h, (int)pitch, &enc_buf)
                           : WebPEncodeRGB(topdown, (int)w, (int)h, (int)pitch, quality, &enc_buf);
    }
#endif
    g_freeimg_alloc.free_fn(topdown);
    if (enc_buf == NULL || enc_len == 0) return 0;

    icc = freeimg_get_icc_profile(dib);
    if (icc != NULL && icc->data != NULL && icc->size > 0U) has_meta = 1;
    if (freeimg_exif_build_profile(dib, 0, &exif_buf, &exif_len)) has_meta = 1;
    if (freeimg_get_metadata(FREEIMG_MD_XMP, dib, "XMLPacket", &xt) && xt != NULL &&
        freeimg_get_tag_value(xt) != NULL && freeimg_get_tag_length(xt) > 0U) {
        has_meta = 1;
    }

    if (has_meta) {
        WebPData img_d, out_d;
        WebPMux *mux = WebPMuxNew();
        if (mux != NULL) {
            img_d.bytes = enc_buf;
            img_d.size  = enc_len;
            WebPMuxSetImage(mux, &img_d, 0);
            if (icc != NULL && icc->data != NULL && icc->size > 0U) {
                WebPData c; c.bytes = (const uint8_t *)icc->data; c.size = icc->size;
                WebPMuxSetChunk(mux, "ICCP", &c, 0);
            }
            if (exif_buf != NULL && exif_len > 0) {
                WebPData c; c.bytes = exif_buf; c.size = exif_len;
                WebPMuxSetChunk(mux, "EXIF", &c, 0);
            }
            if (xt != NULL && freeimg_get_tag_value(xt) != NULL && freeimg_get_tag_length(xt) > 0U) {
                WebPData c; c.bytes = (const uint8_t *)freeimg_get_tag_value(xt); c.size = freeimg_get_tag_length(xt);
                WebPMuxSetChunk(mux, "XMP ", &c, 0);
            }
            memset(&out_d, 0, sizeof(out_d));
            if (WebPMuxAssemble(mux, &out_d) == WEBP_MUX_OK && out_d.bytes != NULL) {
                int ok = (io->write_proc(out_d.bytes, 1U, (unsigned int)out_d.size, handle) == (unsigned int)out_d.size);
                WebPDataClear(&out_d);
                WebPMuxDelete(mux);
                g_freeimg_alloc.free_fn(exif_buf);
                WebPFree(enc_buf);
                return ok;
            }
            WebPMuxDelete(mux);
        }
    }

    g_freeimg_alloc.free_fn(exif_buf);
    {
        int ok = (io->write_proc(enc_buf, 1U, (unsigned int)enc_len, handle) == (unsigned int)enc_len);
        WebPFree(enc_buf);
        return ok;
    }
}

void fi_init_webp(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc                = fi_webp_format;
    plugin->description_proc           = fi_webp_desc;
    plugin->extension_proc             = fi_webp_ext;
    plugin->mime_proc                  = fi_webp_mime;
    plugin->validate_proc              = fi_webp_validate;
    plugin->load_proc                  = fi_webp_load;
    plugin->save_proc                  = fi_webp_save;
    plugin->supports_export_bpp_proc   = fi_webp_supports_bpp;
    plugin->supports_export_type_proc  = fi_webp_supports_type;
    plugin->supports_icc_profiles_proc = fi_webp_supports_icc;
    plugin->supports_no_pixels_proc    = fi_webp_supports_nopix;
}
