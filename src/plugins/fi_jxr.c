/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file fi_jxr.c
 * @brief JPEG XR (HD Photo / Windows Media Photo) plugin backed by bundled
 *        pure-C LibJXR with custom @c WMPStream over @c freeimg_io.
 */

#include "../freeimg_plugin.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_alloc.h"
#include "../freeimg_log.h"
#include "../third_party/libjxr/jxrgluelib/JXRGlue.h"
#include <string.h>

typedef struct fi_jxr_stream {
    struct WMPStream  base;
    const freeimg_io *io;
    freeimg_handle    handle;
    long              start_pos;
} fi_jxr_stream;

static ERR fi_jxr_close_ws(struct WMPStream **ppWS)
{
    if (ppWS != NULL) {
        *ppWS = NULL;
    }
    return WMP_errSuccess;
}

static Bool fi_jxr_eos(struct WMPStream *pWS)
{
    fi_jxr_stream *s = (fi_jxr_stream *)pWS;
    long cur = s->io->tell_proc(s->handle);
    long end;
    s->io->seek_proc(s->handle, 0L, SEEK_END);
    end = s->io->tell_proc(s->handle);
    s->io->seek_proc(s->handle, cur, SEEK_SET);
    return (cur >= end) ? TRUE : FALSE;
}

static ERR fi_jxr_read(struct WMPStream *pWS, void *pv, size_t cb)
{
    fi_jxr_stream *s = (fi_jxr_stream *)pWS;
    return (s->io->read_proc(pv, 1U, (unsigned int)cb, s->handle) == (unsigned int)cb)
           ? WMP_errSuccess : WMP_errFileIO;
}

static ERR fi_jxr_write(struct WMPStream *pWS, const void *pv, size_t cb)
{
    fi_jxr_stream *s = (fi_jxr_stream *)pWS;
    return (s->io->write_proc(pv, 1U, (unsigned int)cb, s->handle) == (unsigned int)cb)
           ? WMP_errSuccess : WMP_errFileIO;
}

static ERR fi_jxr_setpos(struct WMPStream *pWS, size_t off)
{
    fi_jxr_stream *s = (fi_jxr_stream *)pWS;
    return (s->io->seek_proc(s->handle, s->start_pos + (long)off, SEEK_SET) == 0)
           ? WMP_errSuccess : WMP_errFileIO;
}

static ERR fi_jxr_getpos(struct WMPStream *pWS, size_t *poff)
{
    fi_jxr_stream *s = (fi_jxr_stream *)pWS;
    long p = s->io->tell_proc(s->handle);
    if (p < s->start_pos) return WMP_errFileIO;
    *poff = (size_t)(p - s->start_pos);
    return WMP_errSuccess;
}

static void fi_jxr_init_stream(fi_jxr_stream *s, const freeimg_io *io, freeimg_handle handle)
{
    memset(s, 0, sizeof(*s));
    s->base.Close  = fi_jxr_close_ws;
    s->base.EOS    = fi_jxr_eos;
    s->base.Read   = fi_jxr_read;
    s->base.Write  = fi_jxr_write;
    s->base.SetPos = fi_jxr_setpos;
    s->base.GetPos = fi_jxr_getpos;
    s->io          = io;
    s->handle      = handle;
    s->start_pos   = io->tell_proc(handle);
}

static const char *fi_jxr_format(void) { return "JXR"; }
static const char *fi_jxr_desc(void)   { return "JPEG XR image format"; }
static const char *fi_jxr_ext(void)    { return "jxr,wdp,hdp"; }
static const char *fi_jxr_mime(void)   { return "image/vnd.ms-photo"; }
static int fi_jxr_supports_bpp(int bpp) { return (bpp == 8 || bpp == 24 || bpp == 32); }
static int fi_jxr_supports_type(freeimg_type t) { return (t == FREEIMG_TYPE_BITMAP); }

static int fi_jxr_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 s[4];
    if (io->read_proc(s, 1U, 4U, handle) != 4U) return 0;
    return (s[0] == 0x49U && s[1] == 0x49U && s[2] == 0xBCU && s[3] == 0x01U);
}

static freeimg_bitmap *fi_jxr_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    fi_jxr_stream ws_storage;
    struct WMPStream *ws = &ws_storage.base;
    PKImageDecode *dec = NULL;
    PKCodecFactory *factory = NULL;
    PKFormatConverter *conv = NULL;
    PKPixelFormatGUID src_fmt, dst_fmt;
    PKRect rect;
    I32 w = 0, h = 0;
    freeimg_bitmap *dib = NULL;
    fi_u8 *tmp = NULL;
    int bpp = 24, y;
    unsigned int pitch;
    (void)page; (void)flags; (void)data;

    fi_jxr_init_stream(&ws_storage, io, handle);

    if (Failed(PKImageDecode_Create_WMP(&dec))) { return NULL; }
    if (Failed(dec->Initialize(dec, ws))) {
        dec->Release(&dec); return NULL;
    }
    dec->GetSize(dec, &w, &h);
    dec->GetPixelFormat(dec, &src_fmt);
    if (w <= 0 || h <= 0) {
        dec->Release(&dec); return NULL;
    }

    if (IsEqualGUID(&src_fmt, &GUID_PKPixelFormat8bppGray)) {
        bpp = 8; dst_fmt = GUID_PKPixelFormat8bppGray;
    } else if (IsEqualGUID(&src_fmt, &GUID_PKPixelFormat32bppBGRA) ||
               IsEqualGUID(&src_fmt, &GUID_PKPixelFormat32bppRGBA) ||
               IsEqualGUID(&src_fmt, &GUID_PKPixelFormat32bppPBGRA)) {
        bpp = 32;
#if FREEIMG_COLORORDER == FREEIMG_COLORORDER_BGR
        dst_fmt = GUID_PKPixelFormat32bppBGRA;
#else
        dst_fmt = GUID_PKPixelFormat32bppRGBA;
#endif
    } else {
        bpp = 24;
#if FREEIMG_COLORORDER == FREEIMG_COLORORDER_BGR
        dst_fmt = GUID_PKPixelFormat24bppBGR;
#else
        dst_fmt = GUID_PKPixelFormat24bppRGB;
#endif
    }

    if (!Failed(PKCreateCodecFactory(&factory, WMP_SDK_VERSION)) &&
        !Failed(factory->CreateFormatConverter(&conv)) &&
        !Failed(conv->Initialize(conv, dec, NULL, dst_fmt))) {
        dib = freeimg_allocate((int)w, (int)h, bpp, 0, 0, 0);
        if (dib != NULL) {
            if (bpp == 8) {
                freeimg_rgbquad *pal = freeimg_get_palette(dib);
                int i;
                for (i = 0; i < 256; i++) {
                    pal[i].red = pal[i].green = pal[i].blue = (fi_u8)i; pal[i].reserved = 0U;
                }
            }
            pitch = freeimg_get_pitch(dib);
            tmp = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)pitch * (size_t)h);
            if (tmp != NULL) {
                rect.X = 0; rect.Y = 0; rect.Width = w; rect.Height = h;
                if (!Failed(conv->Copy(conv, &rect, tmp, (U32)pitch))) {
                    for (y = 0; y < (int)h; y++) {
                        memcpy(freeimg_get_scanline(dib, (int)h - 1 - y), tmp + (size_t)y * pitch, pitch);
                    }
                    if (bpp == 32) freeimg_set_transparent(dib, 1);
                } else {
                    freeimg_unload(dib); dib = NULL;
                }
                g_freeimg_alloc.free_fn(tmp);
            } else {
                freeimg_unload(dib); dib = NULL;
            }
        }
    }

    if (conv != NULL) conv->Release(&conv);
    if (factory != NULL) factory->Release(&factory);
    if (dec != NULL) dec->Release(&dec);
    return dib;
}

static int fi_jxr_save(const freeimg_io *io, freeimg_bitmap *dib,
                       freeimg_handle handle, int page, int flags, void *data)
{
    fi_jxr_stream ws_storage;
    struct WMPStream *ws = &ws_storage.base;
    PKImageEncode *enc = NULL;
    CWMIStrCodecParam param;
    PKPixelFormatGUID fmt;
    unsigned int w, h, bpp, pitch, y;
    fi_u8 *tmp;
    int ok = 0;
    (void)page; (void)data;

    if (dib == NULL || !freeimg_has_pixels(dib) || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    bpp = freeimg_get_bpp(dib);
    if (bpp == 8U) fmt = GUID_PKPixelFormat8bppGray;
    else if (bpp == 24U) {
#if FREEIMG_COLORORDER == FREEIMG_COLORORDER_BGR
        fmt = GUID_PKPixelFormat24bppBGR;
#else
        fmt = GUID_PKPixelFormat24bppRGB;
#endif
    } else if (bpp == 32U) {
#if FREEIMG_COLORORDER == FREEIMG_COLORORDER_BGR
        fmt = GUID_PKPixelFormat32bppBGRA;
#else
        fmt = GUID_PKPixelFormat32bppRGBA;
#endif
    } else return 0;

    fi_jxr_init_stream(&ws_storage, io, handle);

    memset(&param, 0, sizeof(param));
    param.uiDefaultQPIndex = (flags & FREEIMG_JXR_LOSSLESS) ? 1U : 12U;
    if (flags & FREEIMG_JXR_PROGRESSIVE) param.bfBitstreamFormat = FREQUENCY;

    pitch = freeimg_get_pitch(dib);
    tmp = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)pitch * (size_t)h);
    if (tmp == NULL) { return 0; }
    for (y = 0; y < h; y++) {
        memcpy(tmp + (size_t)y * pitch, freeimg_get_scanline(dib, (int)(h - 1U - y)), pitch);
    }

    if (!Failed(PKImageEncode_Create_WMP(&enc)) &&
        !Failed(enc->Initialize(enc, ws, &param, sizeof(param))) &&
        !Failed(enc->SetPixelFormat(enc, fmt)) &&
        !Failed(enc->SetSize(enc, (I32)w, (I32)h)) &&
        !Failed(enc->WritePixels(enc, (U32)h, tmp, (U32)pitch))) {
        ok = 1;
    }

    if (enc != NULL) enc->Release(&enc);
    g_freeimg_alloc.free_fn(tmp);
    return ok;
}

void fi_init_jxr(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc               = fi_jxr_format;
    plugin->description_proc          = fi_jxr_desc;
    plugin->extension_proc            = fi_jxr_ext;
    plugin->mime_proc                 = fi_jxr_mime;
    plugin->validate_proc             = fi_jxr_validate;
    plugin->load_proc                 = fi_jxr_load;
    plugin->save_proc                 = fi_jxr_save;
    plugin->supports_export_bpp_proc  = fi_jxr_supports_bpp;
    plugin->supports_export_type_proc = fi_jxr_supports_type;
}
