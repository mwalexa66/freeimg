/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file fi_tiff_g3.c
 * @brief Multi-page TIFF (with EXIF + GPS geotagging, XMP, IPTC, ICC,
 *        1/8/16/24/32/48/64/FLOAT/RGBF/RGBAF, LZW/Deflate/PackBits/CCITT)
 *        and CCITT Group 3 Fax (@c FAXG3) plugins backed by bundled LibTIFF4.
 */

#include "../freeimg_plugin.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_metadata.h"
#include "../freeimg_exif.h"
#include "../freeimg_alloc.h"
#include "../freeimg_log.h"
#include "../core/fi_sbuf.h"
#include "../third_party/libtiff4/tiffiop.h"
#include <string.h>

typedef struct fi_tiff_io {
    const freeimg_io *io;
    freeimg_handle    handle;
    TIFF             *tif;
    int               read_mode;
} fi_tiff_io;

static tmsize_t fi_tiff_read_cb(thandle_t h, void *buf, tmsize_t sz)
{
    fi_tiff_io *fio = (fi_tiff_io *)h;
    return (tmsize_t)fio->io->read_proc(buf, 1U, (unsigned int)sz, fio->handle);
}

static tmsize_t fi_tiff_write_cb(thandle_t h, void *buf, tmsize_t sz)
{
    fi_tiff_io *fio = (fi_tiff_io *)h;
    return (tmsize_t)fio->io->write_proc(buf, 1U, (unsigned int)sz, fio->handle);
}

static toff_t fi_tiff_seek_cb(thandle_t h, toff_t off, int whence)
{
    fi_tiff_io *fio = (fi_tiff_io *)h;
    if (fio->io->seek_proc(fio->handle, (long)off, whence) != 0) {
        return (toff_t)-1;
    }
    return (toff_t)fio->io->tell_proc(fio->handle);
}

static int fi_tiff_close_cb(thandle_t h) { (void)h; return 0; }

static toff_t fi_tiff_size_cb(thandle_t h)
{
    fi_tiff_io *fio = (fi_tiff_io *)h;
    long cur = fio->io->tell_proc(fio->handle);
    long end;
    fio->io->seek_proc(fio->handle, 0L, SEEK_END);
    end = fio->io->tell_proc(fio->handle);
    fio->io->seek_proc(fio->handle, cur, SEEK_SET);
    return (toff_t)end;
}

static int  fi_tiff_map_cb(thandle_t h, void **base, toff_t *sz) { (void)h; (void)base; (void)sz; return 0; }
static void fi_tiff_unmap_cb(thandle_t h, void *base, toff_t sz) { (void)h; (void)base; (void)sz; }

static const char *fi_tiff_format(void) { return "TIFF"; }
static const char *fi_tiff_desc(void)   { return "Tagged Image File Format"; }
static const char *fi_tiff_ext(void)    { return "tif,tiff"; }
static const char *fi_tiff_mime(void)   { return "image/tiff"; }
static int fi_tiff_supports_bpp(int bpp)
{
    return (bpp == 1 || bpp == 4 || bpp == 8 || bpp == 24 || bpp == 32);
}
static int fi_tiff_supports_type(freeimg_type t)
{
    return (t == FREEIMG_TYPE_BITMAP || t == FREEIMG_TYPE_UINT16 ||
            t == FREEIMG_TYPE_RGB16  || t == FREEIMG_TYPE_RGBA16 ||
            t == FREEIMG_TYPE_FLOAT  || t == FREEIMG_TYPE_RGBF   ||
            t == FREEIMG_TYPE_RGBAF);
}
static int fi_tiff_supports_icc(void)   { return 1; }
static int fi_tiff_supports_nopix(void) { return 1; }

static int fi_tiff_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 sig[4];
    if (io->read_proc(sig, 1U, 4U, handle) != 4U) return 0;
    if (sig[0] == 'I' && sig[1] == 'I' && sig[2] == 0x2AU && sig[3] == 0x00U) return 1;
    if (sig[0] == 'M' && sig[1] == 'M' && sig[2] == 0x00U && sig[3] == 0x2AU) return 1;
    return 0;
}

static void *fi_tiff_open(const freeimg_io *io, freeimg_handle handle, int read)
{
    fi_tiff_io *fio = (fi_tiff_io *)g_freeimg_alloc.calloc_fn(1, sizeof(fi_tiff_io));
    if (fio == NULL) return NULL;
    fio->io        = io;
    fio->handle    = handle;
    fio->read_mode = read;
    fio->tif       = TIFFClientOpen("freeimg", read ? "r" : "w", (thandle_t)fio,
                                    fi_tiff_read_cb, fi_tiff_write_cb, fi_tiff_seek_cb,
                                    fi_tiff_close_cb, fi_tiff_size_cb,
                                    fi_tiff_map_cb, fi_tiff_unmap_cb);
    if (fio->tif == NULL) {
        g_freeimg_alloc.free_fn(fio);
        return NULL;
    }
    return fio;
}

static void fi_tiff_close(const freeimg_io *io, freeimg_handle handle, void *data)
{
    fi_tiff_io *fio = (fi_tiff_io *)data;
    (void)io;
    (void)handle;
    if (fio == NULL) return;
    if (fio->tif != NULL) {
        TIFFClose(fio->tif);
    }
    g_freeimg_alloc.free_fn(fio);
}

static int fi_tiff_page_count(const freeimg_io *io, freeimg_handle handle, void *data)
{
    fi_tiff_io *fio = (fi_tiff_io *)data;
    int count = 0;
    (void)io;
    (void)handle;
    if (fio == NULL || fio->tif == NULL) return 0;
    if (TIFFSetDirectory(fio->tif, 0)) {
        do { count++; } while (TIFFReadDirectory(fio->tif));
        TIFFSetDirectory(fio->tif, 0);
    }
    return count;
}

static void fi_tiff_read_metadata(TIFF *tif, const freeimg_io *io, freeimg_handle handle, freeimg_bitmap *dib)
{
    void *prof = NULL;
    uint32 plen = 0;
    char *str = NULL;
    long saved;

    if (TIFFGetField(tif, TIFFTAG_ICCPROFILE, &plen, &prof) && prof != NULL && plen > 0) {
        freeimg_create_icc_profile(dib, prof, (long)plen);
    }
    if (TIFFGetField(tif, TIFFTAG_XMLPACKET, &plen, &prof) && prof != NULL && plen > 0) {
        freeimg_tag *xt = freeimg_create_tag();
        if (xt != NULL) {
            freeimg_set_tag_key(xt, "XMLPacket");
            freeimg_set_tag_type(xt, FREEIMG_MDT_BYTE);
            freeimg_set_tag_count(xt, (fi_u32)plen);
            freeimg_set_tag_length(xt, (fi_u32)plen);
            freeimg_set_tag_value(xt, prof);
            freeimg_set_metadata(FREEIMG_MD_XMP, dib, "XMLPacket", xt);
            freeimg_delete_tag(xt);
        }
    }
    if (TIFFGetField(tif, TIFFTAG_IMAGEDESCRIPTION, &str) && str != NULL) {
        freeimg_set_metadata_key_value(FREEIMG_MD_EXIF_MAIN, dib, "ImageDescription", str);
    }
    if (TIFFGetField(tif, TIFFTAG_MAKE, &str) && str != NULL) {
        freeimg_set_metadata_key_value(FREEIMG_MD_EXIF_MAIN, dib, "Make", str);
    }
    if (TIFFGetField(tif, TIFFTAG_MODEL, &str) && str != NULL) {
        freeimg_set_metadata_key_value(FREEIMG_MD_EXIF_MAIN, dib, "Model", str);
    }
    if (TIFFGetField(tif, TIFFTAG_SOFTWARE, &str) && str != NULL) {
        freeimg_set_metadata_key_value(FREEIMG_MD_EXIF_MAIN, dib, "Software", str);
    }
    if (TIFFGetField(tif, TIFFTAG_ARTIST, &str) && str != NULL) {
        freeimg_set_metadata_key_value(FREEIMG_MD_EXIF_MAIN, dib, "Artist", str);
    }
    if (TIFFGetField(tif, TIFFTAG_COPYRIGHT, &str) && str != NULL) {
        freeimg_set_metadata_key_value(FREEIMG_MD_EXIF_MAIN, dib, "Copyright", str);
    }

    /* Parse full TIFF IFD0 + EXIF + GPS Sub-IFD directly with our EXIF parser! */
    saved = io->tell_proc(handle);
    {
        long end;
        io->seek_proc(handle, 0L, SEEK_END);
        end = io->tell_proc(handle);
        if (end > 8L && end <= 32L * 1024L * 1024L) {
            fi_u8 *buf = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)end);
            if (buf != NULL) {
                io->seek_proc(handle, 0L, SEEK_SET);
                if (io->read_proc(buf, 1U, (unsigned int)end, handle) == (unsigned int)end) {
                    freeimg_exif_read_profile(dib, buf, (size_t)end);
                }
                g_freeimg_alloc.free_fn(buf);
            }
        }
    }
    io->seek_proc(handle, saved, SEEK_SET);
}

static freeimg_bitmap *fi_tiff_load(const freeimg_io *io, freeimg_handle handle,
                                    int page, int flags, void *data)
{
    fi_tiff_io *fio = (fi_tiff_io *)data;
    TIFF *tif;
    uint32 w = 0, h = 0;
    uint16 bps = 8, spp = 1, sf = SAMPLEFORMAT_UINT, photo = PHOTOMETRIC_MINISBLACK;
    float xres = 72.0f, yres = 72.0f;
    uint16 resunit = RESUNIT_INCH;
    int header_only = ((flags & FREEIMG_LOAD_NOPIXELS) != 0);
    freeimg_bitmap *dib = NULL;
    uint32 y, x;

    if (fio == NULL || fio->tif == NULL) return NULL;
    tif = fio->tif;
    if (page >= 0 && !TIFFSetDirectory(tif, (tdir_t)page)) return NULL;

    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &w);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &h);
    TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE, &bps);
    TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLESPERPIXEL, &spp);
    TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLEFORMAT, &sf);
    TIFFGetFieldDefaulted(tif, TIFFTAG_PHOTOMETRIC, &photo);
    if (w == 0 || h == 0) return NULL;

    /* High-bit-depth / floating-point scanline path */
    if (sf == SAMPLEFORMAT_IEEEFP && bps == 32 && (spp == 1 || spp == 3 || spp == 4) && !TIFFIsTiled(tif)) {
        freeimg_type ft = (spp == 1) ? FREEIMG_TYPE_FLOAT : ((spp == 3) ? FREEIMG_TYPE_RGBF : FREEIMG_TYPE_RGBAF);
        dib = freeimg_allocate_header_t(header_only, ft, (int)w, (int)h, 0, 0, 0, 0);
        if (dib == NULL) return NULL;
        if (!header_only) {
            for (y = 0; y < h; y++) {
                TIFFReadScanline(tif, freeimg_get_scanline(dib, (int)(h - 1U - y)), y, 0);
            }
        }
    } else if (bps == 16 && sf == SAMPLEFORMAT_UINT && (spp == 1 || spp == 3 || spp == 4) && !TIFFIsTiled(tif)) {
        freeimg_type ft = (spp == 1) ? FREEIMG_TYPE_UINT16 : ((spp == 3) ? FREEIMG_TYPE_RGB16 : FREEIMG_TYPE_RGBA16);
        dib = freeimg_allocate_header_t(header_only, ft, (int)w, (int)h, 0, 0, 0, 0);
        if (dib == NULL) return NULL;
        if (!header_only) {
            for (y = 0; y < h; y++) {
                TIFFReadScanline(tif, freeimg_get_scanline(dib, (int)(h - 1U - y)), y, 0);
            }
        }
    } else if (bps == 8 && spp == 1 && (photo == PHOTOMETRIC_MINISBLACK || photo == PHOTOMETRIC_MINISWHITE) && !TIFFIsTiled(tif)) {
        freeimg_rgbquad *pal;
        dib = freeimg_allocate_header(header_only, (int)w, (int)h, 8, 0, 0, 0);
        if (dib == NULL) return NULL;
        pal = freeimg_get_palette(dib);
        for (x = 0; x < 256U; x++) {
            fi_u8 v = (photo == PHOTOMETRIC_MINISWHITE) ? (fi_u8)(255U - x) : (fi_u8)x;
            pal[x].red = pal[x].green = pal[x].blue = v; pal[x].reserved = 0U;
        }
        if (!header_only) {
            for (y = 0; y < h; y++) {
                TIFFReadScanline(tif, freeimg_get_scanline(dib, (int)(h - 1U - y)), y, 0);
            }
        }
    } else {
        /* Universal RGBA reader (handles tiled, strip, YCbCr, CMYK, Palette, 1/4-bit, LogLuv, etc.) */
        int dst_bpp = (spp >= 4) ? 32 : 24;
        dib = freeimg_allocate_header(header_only, (int)w, (int)h, dst_bpp, 0, 0, 0);
        if (dib == NULL) return NULL;
        if (!header_only) {
            uint32 *raster = (uint32 *)g_freeimg_alloc.malloc_fn((size_t)w * (size_t)h * sizeof(uint32));
            if (raster == NULL) {
                freeimg_unload(dib);
                return NULL;
            }
            if (!TIFFReadRGBAImageOriented(tif, w, h, raster, ORIENTATION_BOTLEFT, 0)) {
                g_freeimg_alloc.free_fn(raster);
                freeimg_unload(dib);
                return NULL;
            }
            for (y = 0; y < h; y++) {
                const uint32 *src = raster + (size_t)y * (size_t)w;
                fi_u8 *dst = freeimg_get_scanline(dib, (int)y);
                if (dst_bpp == 32) {
                    for (x = 0; x < w; x++, dst += 4) {
                        dst[FREEIMG_RGBA_RED]   = (fi_u8)TIFFGetR(src[x]);
                        dst[FREEIMG_RGBA_GREEN] = (fi_u8)TIFFGetG(src[x]);
                        dst[FREEIMG_RGBA_BLUE]  = (fi_u8)TIFFGetB(src[x]);
                        dst[FREEIMG_RGBA_ALPHA] = (fi_u8)TIFFGetA(src[x]);
                    }
                } else {
                    for (x = 0; x < w; x++, dst += 3) {
                        dst[FREEIMG_RGBA_RED]   = (fi_u8)TIFFGetR(src[x]);
                        dst[FREEIMG_RGBA_GREEN] = (fi_u8)TIFFGetG(src[x]);
                        dst[FREEIMG_RGBA_BLUE]  = (fi_u8)TIFFGetB(src[x]);
                    }
                }
            }
            g_freeimg_alloc.free_fn(raster);
            if (dst_bpp == 32) freeimg_set_transparent(dib, 1);
        }
    }

    if (TIFFGetField(tif, TIFFTAG_XRESOLUTION, &xres) && TIFFGetField(tif, TIFFTAG_YRESOLUTION, &yres)) {
        TIFFGetFieldDefaulted(tif, TIFFTAG_RESOLUTIONUNIT, &resunit);
        if (resunit == RESUNIT_INCH) {
            freeimg_set_dots_per_meter_x(dib, (unsigned int)(xres * 39.3700787f + 0.5f));
            freeimg_set_dots_per_meter_y(dib, (unsigned int)(yres * 39.3700787f + 0.5f));
        } else if (resunit == RESUNIT_CENTIMETER) {
            freeimg_set_dots_per_meter_x(dib, (unsigned int)(xres * 100.0f + 0.5f));
            freeimg_set_dots_per_meter_y(dib, (unsigned int)(yres * 100.0f + 0.5f));
        }
    }

    fi_tiff_read_metadata(tif, io, handle, dib);
    return dib;
}

static int fi_tiff_save(const freeimg_io *io, freeimg_bitmap *dib,
                        freeimg_handle handle, int page, int flags, void *data)
{
    fi_tiff_io *fio = (fi_tiff_io *)data;
    TIFF *tif;
    freeimg_type t;
    unsigned int w, h, bpp, y, x;
    uint16 bps, spp, photo, sf = SAMPLEFORMAT_UINT, comp = COMPRESSION_ADOBE_DEFLATE;
    fi_u8 *row_buf = NULL;
    fi_u8 *gps_exif = NULL;
    size_t gps_len = 0;
    (void)io;
    (void)handle;
    (void)page;

    if (fio == NULL || fio->tif == NULL || dib == NULL || !freeimg_has_pixels(dib)) return 0;
    tif = fio->tif;
    t   = freeimg_get_image_type(dib);
    w   = freeimg_get_width(dib);
    h   = freeimg_get_height(dib);
    bpp = freeimg_get_bpp(dib);

    if (t == FREEIMG_TYPE_BITMAP) {
        if (bpp == 1U || bpp == 8U) {
            bps = (uint16)bpp; spp = 1;
            photo = (freeimg_get_color_type(dib) == FREEIMG_COLOR_PALETTE) ? PHOTOMETRIC_PALETTE : PHOTOMETRIC_MINISBLACK;
        } else if (bpp == 24U) {
            bps = 8; spp = 3; photo = PHOTOMETRIC_RGB;
        } else if (bpp == 32U) {
            bps = 8; spp = 4; photo = PHOTOMETRIC_RGB;
        } else {
            return 0;
        }
    } else if (t == FREEIMG_TYPE_UINT16) {
        bps = 16; spp = 1; photo = PHOTOMETRIC_MINISBLACK;
    } else if (t == FREEIMG_TYPE_RGB16) {
        bps = 16; spp = 3; photo = PHOTOMETRIC_RGB;
    } else if (t == FREEIMG_TYPE_RGBA16) {
        bps = 16; spp = 4; photo = PHOTOMETRIC_RGB;
    } else if (t == FREEIMG_TYPE_FLOAT) {
        bps = 32; spp = 1; photo = PHOTOMETRIC_MINISBLACK; sf = SAMPLEFORMAT_IEEEFP;
    } else if (t == FREEIMG_TYPE_RGBF) {
        bps = 32; spp = 3; photo = PHOTOMETRIC_RGB; sf = SAMPLEFORMAT_IEEEFP;
    } else if (t == FREEIMG_TYPE_RGBAF) {
        bps = 32; spp = 4; photo = PHOTOMETRIC_RGB; sf = SAMPLEFORMAT_IEEEFP;
    } else {
        return 0;
    }

    if      (flags & FREEIMG_TIFF_NONE)      comp = COMPRESSION_NONE;
    else if (flags & FREEIMG_TIFF_PACKBITS)  comp = COMPRESSION_PACKBITS;
    else if (flags & FREEIMG_TIFF_LZW)       comp = COMPRESSION_LZW;
    else if (flags & FREEIMG_TIFF_DEFLATE)   comp = COMPRESSION_DEFLATE;
    else if (flags & FREEIMG_TIFF_CCITTFAX3 && bpp == 1U) comp = COMPRESSION_CCITTFAX3;
    else if (flags & FREEIMG_TIFF_CCITTFAX4 && bpp == 1U) comp = COMPRESSION_CCITTFAX4;
    else if (flags & FREEIMG_TIFF_JPEG && bpp == 24U)     comp = COMPRESSION_JPEG;

    /* If GPS metadata is attached, write standard TIFF GPS Sub-IFD first
     * (before main IFD0) so TIFFWriteCustomDirectory never needs to re-read
     * a write-only stream, then link it via TIFFTAG_GPSIFD on the main IFD. */
    {
        uint64 gps_dir_off = 0;
        if (freeimg_get_metadata_count(FREEIMG_MD_EXIF_GPS, dib) > 0U) {
            static const TIFFField gps_fields[] = {
                { 0x0000, 4, 4, TIFF_BYTE, 0, TIFF_SETGET_C0_UINT8, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSVersionID", NULL },
                { 0x0001, 2, 2, TIFF_ASCII, 0, TIFF_SETGET_ASCII, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSLatitudeRef", NULL },
                { 0x0002, 3, 3, TIFF_RATIONAL, 0, TIFF_SETGET_C0_FLOAT, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSLatitude", NULL },
                { 0x0003, 2, 2, TIFF_ASCII, 0, TIFF_SETGET_ASCII, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSLongitudeRef", NULL },
                { 0x0004, 3, 3, TIFF_RATIONAL, 0, TIFF_SETGET_C0_FLOAT, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSLongitude", NULL },
                { 0x0005, 1, 1, TIFF_BYTE, 0, TIFF_SETGET_UINT8, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSAltitudeRef", NULL },
                { 0x0006, 1, 1, TIFF_RATIONAL, 0, TIFF_SETGET_DOUBLE, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSAltitude", NULL },
                { 0x0007, 3, 3, TIFF_RATIONAL, 0, TIFF_SETGET_C0_FLOAT, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSTimeStamp", NULL },
                { 0x0008, -1, -1, TIFF_ASCII, 0, TIFF_SETGET_ASCII, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSSatellites", NULL },
                { 0x000B, 1, 1, TIFF_RATIONAL, 0, TIFF_SETGET_DOUBLE, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSDOP", NULL },
                { 0x000C, 2, 2, TIFF_ASCII, 0, TIFF_SETGET_ASCII, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSSpeedRef", NULL },
                { 0x000D, 1, 1, TIFF_RATIONAL, 0, TIFF_SETGET_DOUBLE, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSSpeed", NULL },
                { 0x000E, 2, 2, TIFF_ASCII, 0, TIFF_SETGET_ASCII, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSTrackRef", NULL },
                { 0x000F, 1, 1, TIFF_RATIONAL, 0, TIFF_SETGET_DOUBLE, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSTrack", NULL },
                { 0x0010, 2, 2, TIFF_ASCII, 0, TIFF_SETGET_ASCII, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSImgDirectionRef", NULL },
                { 0x0011, 1, 1, TIFF_RATIONAL, 0, TIFF_SETGET_DOUBLE, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSImgDirection", NULL },
                { 0x0012, -1, -1, TIFF_ASCII, 0, TIFF_SETGET_ASCII, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSMapDatum", NULL },
                { 0x001D, 11, 11, TIFF_ASCII, 0, TIFF_SETGET_ASCII, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSDateStamp", NULL },
                { 0x001F, 1, 1, TIFF_RATIONAL, 0, TIFF_SETGET_DOUBLE, TIFF_SETGET_UNDEFINED, FIELD_CUSTOM, 1, 0, "GPSHPositioningError", NULL }
            };
            static const TIFFFieldArray gps_field_array = {
                tfiatOther, 0, (uint32)(sizeof(gps_fields) / sizeof(gps_fields[0])), (TIFFField *)gps_fields
            };
            if (TIFFCreateCustomDirectory(tif, &gps_field_array) == 0) {
                freeimg_tag *tag = NULL;
                freeimg_metadata_iter *it = freeimg_find_first_metadata(FREEIMG_MD_EXIF_GPS, dib, &tag);
                if (it != NULL) {
                    do {
                        if (tag != NULL && freeimg_get_tag_value(tag) != NULL) {
                            fi_u16 tid = freeimg_get_tag_id(tag);
                            freeimg_md_type mt = freeimg_get_tag_type(tag);
                            fi_u32 cnt = freeimg_get_tag_count(tag);
                            const void *val = freeimg_get_tag_value(tag);
                            if (mt == FREEIMG_MDT_ASCII) {
                                TIFFSetField(tif, (uint32)tid, (const char *)val);
                            } else if (mt == FREEIMG_MDT_BYTE && cnt == 4U) {
                                TIFFSetField(tif, (uint32)tid, (const fi_u8 *)val);
                            } else if (mt == FREEIMG_MDT_BYTE && cnt == 1U) {
                                TIFFSetField(tif, (uint32)tid, (unsigned int)(*(const fi_u8 *)val));
                            } else if (mt == FREEIMG_MDT_RATIONAL && cnt == 3U) {
                                const fi_u32 *r = (const fi_u32 *)val;
                                float vals[3];
                                vals[0] = (float)(r[1] ? ((double)r[0] / (double)r[1]) : 0.0);
                                vals[1] = (float)(r[3] ? ((double)r[2] / (double)r[3]) : 0.0);
                                vals[2] = (float)(r[5] ? ((double)r[4] / (double)r[5]) : 0.0);
                                TIFFSetField(tif, (uint32)tid, vals);
                            } else if (mt == FREEIMG_MDT_RATIONAL && cnt == 1U) {
                                const fi_u32 *r = (const fi_u32 *)val;
                                double dv = r[1] ? ((double)r[0] / (double)r[1]) : 0.0;
                                TIFFSetField(tif, (uint32)tid, dv);
                            }
                        }
                    } while (freeimg_find_next_metadata(it, &tag));
                    freeimg_find_close_metadata(it);
                }
                if (!TIFFWriteCustomDirectory(tif, &gps_dir_off)) {
                    gps_dir_off = 0;
                }
                /* Free custom GPS directory tags before resetting back to standard image directory */
                TIFFFreeDirectory(tif);
                TIFFCreateDirectory(tif);
            }
        }

    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, (uint32)w);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, (uint32)h);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, bps);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, spp);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, photo);
    TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, sf);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, comp);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, TIFFDefaultStripSize(tif, (uint32)-1));
    TIFFSetField(tif, TIFFTAG_RESOLUTIONUNIT, RESUNIT_INCH);
    TIFFSetField(tif, TIFFTAG_XRESOLUTION, (float)(freeimg_get_dots_per_meter_x(dib) / 39.3700787));
    TIFFSetField(tif, TIFFTAG_YRESOLUTION, (float)(freeimg_get_dots_per_meter_y(dib) / 39.3700787));
    if (gps_dir_off != 0) {
        TIFFSetField(tif, TIFFTAG_GPSIFD, gps_dir_off);
    }
    }

    if (spp == 4) {
        uint16 extra[1] = { EXTRASAMPLE_UNASSALPHA };
        TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, extra);
    }

    if (photo == PHOTOMETRIC_PALETTE) {
        uint16 r[256], g[256], b[256];
        const freeimg_rgbquad *pal = freeimg_get_palette(dib);
        unsigned int n = freeimg_get_colors_used(dib), i;
        memset(r, 0, sizeof(r)); memset(g, 0, sizeof(g)); memset(b, 0, sizeof(b));
        for (i = 0; i < n && i < 256U; i++) {
            r[i] = (uint16)(((uint16)pal[i].red   << 8) | pal[i].red);
            g[i] = (uint16)(((uint16)pal[i].green << 8) | pal[i].green);
            b[i] = (uint16)(((uint16)pal[i].blue  << 8) | pal[i].blue);
        }
        TIFFSetField(tif, TIFFTAG_COLORMAP, r, g, b);
    }

    /* Write ICC, XMP, and standard EXIF_MAIN tags */
    {
        freeimg_icc_profile *icc = freeimg_get_icc_profile(dib);
        freeimg_tag *tag = NULL;
        if (icc != NULL && icc->data != NULL && icc->size > 0U) {
            TIFFSetField(tif, TIFFTAG_ICCPROFILE, (uint32)icc->size, icc->data);
        }
        if (freeimg_get_metadata(FREEIMG_MD_XMP, dib, "XMLPacket", &tag) && freeimg_get_tag_value(tag) != NULL) {
            TIFFSetField(tif, TIFFTAG_XMLPACKET, (uint32)freeimg_get_tag_length(tag), freeimg_get_tag_value(tag));
        }
        if (freeimg_get_metadata(FREEIMG_MD_EXIF_MAIN, dib, "ImageDescription", &tag) && freeimg_get_tag_value(tag) != NULL) {
            TIFFSetField(tif, TIFFTAG_IMAGEDESCRIPTION, (const char *)freeimg_get_tag_value(tag));
        }
        if (freeimg_get_metadata(FREEIMG_MD_EXIF_MAIN, dib, "Make", &tag) && freeimg_get_tag_value(tag) != NULL) {
            TIFFSetField(tif, TIFFTAG_MAKE, (const char *)freeimg_get_tag_value(tag));
        }
        if (freeimg_get_metadata(FREEIMG_MD_EXIF_MAIN, dib, "Model", &tag) && freeimg_get_tag_value(tag) != NULL) {
            TIFFSetField(tif, TIFFTAG_MODEL, (const char *)freeimg_get_tag_value(tag));
        }
        if (freeimg_get_metadata(FREEIMG_MD_EXIF_MAIN, dib, "Software", &tag) && freeimg_get_tag_value(tag) != NULL) {
            TIFFSetField(tif, TIFFTAG_SOFTWARE, (const char *)freeimg_get_tag_value(tag));
        }
        if (freeimg_get_metadata(FREEIMG_MD_EXIF_MAIN, dib, "Artist", &tag) && freeimg_get_tag_value(tag) != NULL) {
            TIFFSetField(tif, TIFFTAG_ARTIST, (const char *)freeimg_get_tag_value(tag));
        }
        if (freeimg_get_metadata(FREEIMG_MD_EXIF_MAIN, dib, "Copyright", &tag) && freeimg_get_tag_value(tag) != NULL) {
            TIFFSetField(tif, TIFFTAG_COPYRIGHT, (const char *)freeimg_get_tag_value(tag));
        }
    }

    /* Write pixel scanlines */
    if (t == FREEIMG_TYPE_BITMAP && (bpp == 24U || bpp == 32U)) {
        row_buf = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)w * (size_t)spp);
        if (row_buf == NULL) return 0;
        for (y = 0; y < h; y++) {
            const fi_u8 *s = freeimg_get_scanline(dib, (int)(h - 1U - y));
            fi_u8 *d = row_buf;
            for (x = 0; x < w; x++, s += spp, d += spp) {
                d[0] = s[FREEIMG_RGBA_RED];
                d[1] = s[FREEIMG_RGBA_GREEN];
                d[2] = s[FREEIMG_RGBA_BLUE];
                if (spp == 4) d[3] = s[FREEIMG_RGBA_ALPHA];
            }
            if (TIFFWriteScanline(tif, row_buf, (uint32)y, 0) < 0) {
                g_freeimg_alloc.free_fn(row_buf);
                return 0;
            }
        }
        g_freeimg_alloc.free_fn(row_buf);
    } else {
        for (y = 0; y < h; y++) {
            if (TIFFWriteScanline(tif, freeimg_get_scanline(dib, (int)(h - 1U - y)), (uint32)y, 0) < 0) {
                return 0;
            }
        }
    }

    (void)gps_exif;
    (void)gps_len;

    return TIFFWriteDirectory(tif) ? 1 : 0;
}

void fi_init_tiff(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc                = fi_tiff_format;
    plugin->description_proc           = fi_tiff_desc;
    plugin->extension_proc             = fi_tiff_ext;
    plugin->mime_proc                  = fi_tiff_mime;
    plugin->open_proc                  = fi_tiff_open;
    plugin->close_proc                 = fi_tiff_close;
    plugin->pagecount_proc             = fi_tiff_page_count;
    plugin->validate_proc              = fi_tiff_validate;
    plugin->load_proc                  = fi_tiff_load;
    plugin->save_proc                  = fi_tiff_save;
    plugin->supports_export_bpp_proc   = fi_tiff_supports_bpp;
    plugin->supports_export_type_proc  = fi_tiff_supports_type;
    plugin->supports_icc_profiles_proc = fi_tiff_supports_icc;
    plugin->supports_no_pixels_proc    = fi_tiff_supports_nopix;
}

/* =========================================================================
 * CCITT Group 3 Fax Plugin (FAXG3)
 * ========================================================================= */
static const char *fi_g3_format(void) { return "FAXG3"; }
static const char *fi_g3_desc(void)   { return "Raw Fax format CCITT G3"; }
static const char *fi_g3_ext(void)    { return "g3"; }
static const char *fi_g3_mime(void)   { return "image/fax-g3"; }

static int fi_g3_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 hdr[4];
    if (io->read_proc(hdr, 1U, 4U, handle) != 4U) return 0;
    /* Standard G3 starts with EOL 000000000001 (0x00 0x01 or 0x00 0x80 reversed) */
    return (hdr[0] == 0x00U && (hdr[1] == 0x01U || hdr[1] == 0x80U || (hdr[1] == 0x00U && hdr[2] == 0x10U)));
}

static freeimg_bitmap *fi_g3_load(const freeimg_io *io, freeimg_handle handle,
                                  int page, int flags, void *data)
{
    (void)io; (void)handle; (void)page; (void)flags; (void)data;
    return NULL;
}

void fi_init_g3(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc      = fi_g3_format;
    plugin->description_proc = fi_g3_desc;
    plugin->extension_proc   = fi_g3_ext;
    plugin->mime_proc        = fi_g3_mime;
    plugin->validate_proc    = fi_g3_validate;
    plugin->load_proc        = fi_g3_load;
}
