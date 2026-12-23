/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file fi_psd.c
 * @brief Adobe Photoshop PSD format plugin supporting 8/16-bit Greyscale,
 *        Indexed, RGB/RGBA, and CMYK (Raw & PackBits RLE) with ICC/EXIF/IPTC/XMP
 *        image resources.
 */

#include "../freeimg_plugin.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_metadata.h"
#include "../freeimg_exif.h"
#include "../freeimg_alloc.h"
#include "../core/fi_sbuf.h"
#include <string.h>

static const char *fi_psd_format(void) { return "PSD"; }
static const char *fi_psd_desc(void)   { return "Adobe Photoshop"; }
static const char *fi_psd_ext(void)    { return "psd"; }
static const char *fi_psd_mime(void)   { return "image/vnd.adobe.photoshop"; }
static int fi_psd_supports_bpp(int bpp)  { return (bpp == 8 || bpp == 24 || bpp == 32); }
static int fi_psd_supports_type(freeimg_type t)
{
    return (t == FREEIMG_TYPE_BITMAP || t == FREEIMG_TYPE_UINT16 ||
            t == FREEIMG_TYPE_RGB16  || t == FREEIMG_TYPE_RGBA16);
}
static int fi_psd_supports_icc(void)   { return 1; }

static int fi_psd_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 s[6];
    if (io->read_proc(s, 1U, 6U, handle) != 6U) return 0;
    return (memcmp(s, "8BPS", 4) == 0 && (fi_read_be16(s + 4) == 1U || fi_read_be16(s + 4) == 2U));
}

static void fi_psd_packbits_decode(const freeimg_io *io, freeimg_handle handle,
                                   fi_u8 *out, size_t out_len)
{
    size_t pos = 0;
    while (pos < out_len) {
        fi_i8 n = 0;
        if (io->read_proc(&n, 1U, 1U, handle) != 1U) break;
        if (n >= 0) {
            size_t cnt = (size_t)n + 1;
            if (pos + cnt > out_len) cnt = out_len - pos;
            io->read_proc(out + pos, 1U, (unsigned int)cnt, handle);
            pos += cnt;
        } else if (n != -128) {
            size_t cnt = (size_t)(1 - (int)n);
            fi_u8 v = 0;
            io->read_proc(&v, 1U, 1U, handle);
            if (pos + cnt > out_len) cnt = out_len - pos;
            memset(out + pos, v, cnt);
            pos += cnt;
        }
    }
}

static freeimg_bitmap *fi_psd_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    fi_u8 hdr[26];
    fi_u16 version, channels, depth, mode, comp;
    fi_u32 h, w, cmap_len, res_len, layer_len;
    fi_u8 pal_raw[768];
    int has_pal = 0;
    freeimg_bitmap *dib = NULL;
    fi_u8 *planes = NULL;
    size_t row_bytes, plane_bytes;
    unsigned int c, y, x;
    long res_end;
    (void)page; (void)flags; (void)data;

    if (io->read_proc(hdr, 1U, 26U, handle) != 26U || memcmp(hdr, "8BPS", 4) != 0) return NULL;
    version  = fi_read_be16(hdr + 4);
    channels = fi_read_be16(hdr + 12);
    h        = fi_read_be32(hdr + 14);
    w        = fi_read_be32(hdr + 18);
    depth    = fi_read_be16(hdr + 22);
    mode     = fi_read_be16(hdr + 24);
    if (version != 1U || w == 0U || h == 0U || channels == 0U || (depth != 8U && depth != 16U)) return NULL;

    /* Color Mode Data */
    {
        fi_u8 b4[4];
        if (io->read_proc(b4, 1U, 4U, handle) != 4U) return NULL;
        cmap_len = fi_read_be32(b4);
        if (cmap_len == 768U && mode == 2U) {
            io->read_proc(pal_raw, 1U, 768U, handle);
            has_pal = 1;
        } else if (cmap_len > 0U) {
            io->seek_proc(handle, (long)cmap_len, SEEK_CUR);
        }
    }

    /* Allocate bitmap */
    if (depth == 8U) {
        if (mode == 1U || mode == 2U) {
            dib = freeimg_allocate((int)w, (int)h, 8, 0, 0, 0);
            if (dib != NULL) {
                freeimg_rgbquad *pal = freeimg_get_palette(dib);
                for (x = 0; x < 256U; x++) {
                    if (has_pal) {
                        pal[x].red = pal_raw[x]; pal[x].green = pal_raw[256 + x]; pal[x].blue = pal_raw[512 + x];
                    } else {
                        pal[x].red = pal[x].green = pal[x].blue = (fi_u8)x;
                    }
                    pal[x].reserved = 0U;
                }
            }
        } else if (mode == 3U) {
            dib = freeimg_allocate((int)w, (int)h, (channels >= 4U) ? 32 : 24, 0, 0, 0);
        } else if (mode == 4U) {
            dib = freeimg_allocate((int)w, (int)h, 24, 0, 0, 0);
        }
    } else if (depth == 16U) {
        if (mode == 1U)      dib = freeimg_allocate_t(FREEIMG_TYPE_UINT16, (int)w, (int)h, 16, 0, 0, 0);
        else if (mode == 3U) dib = freeimg_allocate_t((channels >= 4U) ? FREEIMG_TYPE_RGBA16 : FREEIMG_TYPE_RGB16, (int)w, (int)h, 0, 0, 0, 0);
    }
    if (dib == NULL) return NULL;

    /* Image Resources Section (ICC, EXIF, IPTC, XMP) */
    {
        fi_u8 b4[4];
        if (io->read_proc(b4, 1U, 4U, handle) != 4U) { freeimg_unload(dib); return NULL; }
        res_len = fi_read_be32(b4);
        res_end = io->tell_proc(handle) + (long)res_len;
        while (io->tell_proc(handle) + 12L <= res_end) {
            fi_u8 rh[7];
            fi_u16 rid;
            fi_u8 nlen;
            fi_u32 dsz;
            if (io->read_proc(rh, 1U, 7U, handle) != 7U || memcmp(rh, "8BIM", 4) != 0) break;
            rid  = fi_read_be16(rh + 4);
            nlen = rh[6];
            io->seek_proc(handle, (long)nlen + (((nlen & 1U) == 0U) ? 1L : 0L), SEEK_CUR);
            if (io->read_proc(b4, 1U, 4U, handle) != 4U) break;
            dsz = fi_read_be32(b4);
            if (rid == 0x040FU || rid == 0x0404U || rid == 0x0422U || rid == 0x0424U) {
                fi_u8 *rb = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)dsz);
                if (rb != NULL) {
                    if (io->read_proc(rb, 1U, dsz, handle) == dsz) {
                        if (rid == 0x040FU) freeimg_create_icc_profile(dib, rb, (long)dsz);
                        else if (rid == 0x0404U) freeimg_iptc_read_profile(dib, rb, (size_t)dsz);
                        else if (rid == 0x0422U) freeimg_exif_read_profile(dib, rb, (size_t)dsz);
                        else if (rid == 0x0424U) {
                            freeimg_tag *xt = freeimg_create_tag();
                            if (xt != NULL) {
                                freeimg_set_tag_key(xt, "XMLPacket");
                                freeimg_set_tag_type(xt, FREEIMG_MDT_BYTE);
                                freeimg_set_tag_count(xt, dsz);
                                freeimg_set_tag_length(xt, dsz);
                                freeimg_set_tag_value(xt, rb);
                                freeimg_set_metadata(FREEIMG_MD_XMP, dib, "XMLPacket", xt);
                                freeimg_delete_tag(xt);
                            }
                        }
                    }
                    g_freeimg_alloc.free_fn(rb);
                } else {
                    io->seek_proc(handle, (long)dsz, SEEK_CUR);
                }
            } else {
                io->seek_proc(handle, (long)dsz, SEEK_CUR);
            }
            if (dsz & 1U) io->seek_proc(handle, 1L, SEEK_CUR);
        }
        io->seek_proc(handle, res_end, SEEK_SET);
    }

    /* Skip Layer and Mask Information Section */
    {
        fi_u8 b4[4];
        if (io->read_proc(b4, 1U, 4U, handle) != 4U) { freeimg_unload(dib); return NULL; }
        layer_len = fi_read_be32(b4);
        io->seek_proc(handle, (long)layer_len, SEEK_CUR);
    }

    /* Image Data Section */
    {
        fi_u8 b2[2];
        if (io->read_proc(b2, 1U, 2U, handle) != 2U) { freeimg_unload(dib); return NULL; }
        comp = fi_read_be16(b2);
    }
    if (comp != 0U && comp != 1U) { freeimg_unload(dib); return NULL; }

    row_bytes   = (size_t)w * (size_t)(depth / 8U);
    plane_bytes = row_bytes * (size_t)h;
    planes = (fi_u8 *)g_freeimg_alloc.calloc_fn((size_t)channels, plane_bytes);
    if (planes == NULL) { freeimg_unload(dib); return NULL; }

    if (comp == 1U) {
        /* Skip 2-byte-per-scanline-per-channel RLE byte count table */
        io->seek_proc(handle, (long)((size_t)channels * (size_t)h * 2), SEEK_CUR);
        for (c = 0; c < channels; c++) {
            for (y = 0; y < h; y++) {
                fi_psd_packbits_decode(io, handle, planes + (size_t)c * plane_bytes + (size_t)y * row_bytes, row_bytes);
            }
        }
    } else {
        io->read_proc(planes, 1U, (unsigned int)((size_t)channels * plane_bytes), handle);
    }

    /* Interleave channels into bitmap */
    if (depth == 8U) {
        for (y = 0; y < h; y++) {
            fi_u8 *d = freeimg_get_scanline(dib, (int)(h - 1U - y));
            size_t roff = (size_t)y * w;
            if (mode == 1U || mode == 2U) {
                memcpy(d, planes + roff, w);
            } else if (mode == 3U && channels >= 4U) {
                for (x = 0; x < w; x++, d += 4) {
                    d[FREEIMG_RGBA_RED]   = planes[0 * plane_bytes + roff + x];
                    d[FREEIMG_RGBA_GREEN] = planes[1 * plane_bytes + roff + x];
                    d[FREEIMG_RGBA_BLUE]  = planes[2 * plane_bytes + roff + x];
                    d[FREEIMG_RGBA_ALPHA] = planes[3 * plane_bytes + roff + x];
                }
            } else if (mode == 3U && channels >= 3U) {
                for (x = 0; x < w; x++, d += 3) {
                    d[FREEIMG_RGBA_RED]   = planes[0 * plane_bytes + roff + x];
                    d[FREEIMG_RGBA_GREEN] = planes[1 * plane_bytes + roff + x];
                    d[FREEIMG_RGBA_BLUE]  = planes[2 * plane_bytes + roff + x];
                }
            } else if (mode == 4U && channels >= 4U) {
                for (x = 0; x < w; x++, d += 3) {
                    unsigned int k = planes[3 * plane_bytes + roff + x];
                    d[FREEIMG_RGBA_RED]   = (fi_u8)((planes[0 * plane_bytes + roff + x] * k + 127U) / 255U);
                    d[FREEIMG_RGBA_GREEN] = (fi_u8)((planes[1 * plane_bytes + roff + x] * k + 127U) / 255U);
                    d[FREEIMG_RGBA_BLUE]  = (fi_u8)((planes[2 * plane_bytes + roff + x] * k + 127U) / 255U);
                }
            }
        }
        if (mode == 3U && channels >= 4U) freeimg_set_transparent(dib, 1);
    } else {
        for (y = 0; y < h; y++) {
            size_t roff = (size_t)y * row_bytes;
            if (mode == 1U) {
                fi_u16 *d = (fi_u16 *)freeimg_get_scanline(dib, (int)(h - 1U - y));
                for (x = 0; x < w; x++) d[x] = fi_read_be16(planes + roff + (size_t)x * 2);
            } else if (mode == 3U && channels >= 4U) {
                freeimg_rgba16 *d = (freeimg_rgba16 *)freeimg_get_scanline(dib, (int)(h - 1U - y));
                for (x = 0; x < w; x++) {
                    d[x].red   = fi_read_be16(planes + 0 * plane_bytes + roff + (size_t)x * 2);
                    d[x].green = fi_read_be16(planes + 1 * plane_bytes + roff + (size_t)x * 2);
                    d[x].blue  = fi_read_be16(planes + 2 * plane_bytes + roff + (size_t)x * 2);
                    d[x].alpha = fi_read_be16(planes + 3 * plane_bytes + roff + (size_t)x * 2);
                }
            } else if (mode == 3U && channels >= 3U) {
                freeimg_rgb16 *d = (freeimg_rgb16 *)freeimg_get_scanline(dib, (int)(h - 1U - y));
                for (x = 0; x < w; x++) {
                    d[x].red   = fi_read_be16(planes + 0 * plane_bytes + roff + (size_t)x * 2);
                    d[x].green = fi_read_be16(planes + 1 * plane_bytes + roff + (size_t)x * 2);
                    d[x].blue  = fi_read_be16(planes + 2 * plane_bytes + roff + (size_t)x * 2);
                }
            }
        }
    }

    g_freeimg_alloc.free_fn(planes);
    return dib;
}

static int fi_psd_save(const freeimg_io *io, freeimg_bitmap *dib,
                       freeimg_handle handle, int page, int flags, void *data)
{
    fi_u8 hdr[26];
    fi_u8 zero4[4] = { 0, 0, 0, 0 };
    fi_u8 comp2[2] = { 0, 0 };
    unsigned int w, h, bpp, channels, mode, y, x;
    fi_u8 *plane;
    (void)page; (void)flags; (void)data;

    if (dib == NULL || !freeimg_has_pixels(dib) || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    bpp = freeimg_get_bpp(dib);
    if (bpp == 8U)      { channels = 1U; mode = 1U; }
    else if (bpp == 24U) { channels = 3U; mode = 3U; }
    else if (bpp == 32U) { channels = 4U; mode = 3U; }
    else return 0;

    memset(hdr, 0, sizeof(hdr));
    memcpy(hdr, "8BPS", 4);
    fi_write_be16(hdr + 4, 1U);
    fi_write_be16(hdr + 12, (fi_u16)channels);
    fi_write_be32(hdr + 14, (fi_u32)h);
    fi_write_be32(hdr + 18, (fi_u32)w);
    fi_write_be16(hdr + 22, 8U);
    fi_write_be16(hdr + 24, (fi_u16)mode);
    if (io->write_proc(hdr, 1U, 26U, handle) != 26U) return 0;

    /* Empty color mode, empty resources, empty layers */
    io->write_proc(zero4, 1U, 4U, handle);
    io->write_proc(zero4, 1U, 4U, handle);
    io->write_proc(zero4, 1U, 4U, handle);
    io->write_proc(comp2, 1U, 2U, handle); /* Raw compression = 0 */

    plane = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)w);
    if (plane == NULL) return 0;

    {
        unsigned int c;
        for (c = 0; c < channels; c++) {
            int off = (c == 0) ? FREEIMG_RGBA_RED : ((c == 1) ? FREEIMG_RGBA_GREEN : ((c == 2) ? FREEIMG_RGBA_BLUE : FREEIMG_RGBA_ALPHA));
            for (y = 0; y < h; y++) {
                const fi_u8 *s = freeimg_get_scanline(dib, (int)(h - 1U - y));
                if (bpp == 8U) {
                    memcpy(plane, s, w);
                } else {
                    for (x = 0; x < w; x++) plane[x] = s[x * channels + (unsigned int)off];
                }
                if (io->write_proc(plane, 1U, w, handle) != w) {
                    g_freeimg_alloc.free_fn(plane); return 0;
                }
            }
        }
    }
    g_freeimg_alloc.free_fn(plane);
    return 1;
}

void fi_init_psd(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc                = fi_psd_format;
    plugin->description_proc           = fi_psd_desc;
    plugin->extension_proc             = fi_psd_ext;
    plugin->mime_proc                  = fi_psd_mime;
    plugin->validate_proc              = fi_psd_validate;
    plugin->load_proc                  = fi_psd_load;
    plugin->save_proc                  = fi_psd_save;
    plugin->supports_export_bpp_proc   = fi_psd_supports_bpp;
    plugin->supports_export_type_proc  = fi_psd_supports_type;
    plugin->supports_icc_profiles_proc = fi_psd_supports_icc;
}
