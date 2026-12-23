/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file fi_pnm_pfm.c
 * @brief Portable Anymap (PBM/PGM/PPM ASCII & binary P1..P6) and Portable
 *        FloatMap (PFM PF/Pf) read & write plugins.
 */

#include "../freeimg_plugin.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_alloc.h"
#include "../freeimg_log.h"
#include "../core/fi_sbuf.h"
#include <stdlib.h>
#include <string.h>

static int fi_pnm_next_token(const freeimg_io *io, freeimg_handle handle, char *buf, size_t cap)
{
    fi_u8 ch = 0;
    size_t len = 0;

    for (;;) {
        if (io->read_proc(&ch, 1U, 1U, handle) != 1U) return 0;
        if (ch == '#') {
            while (io->read_proc(&ch, 1U, 1U, handle) == 1U && ch != '\n' && ch != '\r') {}
            continue;
        }
        if (ch > ' ') break;
    }
    buf[len++] = (char)ch;
    while (len + 1 < cap && io->read_proc(&ch, 1U, 1U, handle) == 1U) {
        if (ch <= ' ') break;
        buf[len++] = (char)ch;
    }
    buf[len] = '\0';
    return 1;
}

static int fi_pnm_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 s[3];
    if (io->read_proc(s, 1U, 3U, handle) != 3U) return 0;
    return (s[0] == 'P' && s[1] >= '1' && s[1] <= '6' && (s[2] <= ' ' || s[2] == '#'));
}

static freeimg_bitmap *fi_pnm_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    char tok[64];
    int ptype, w, h, maxval = 255, y, x;
    freeimg_bitmap *dib;
    (void)page; (void)flags; (void)data;

    if (!fi_pnm_next_token(io, handle, tok, sizeof(tok)) || tok[0] != 'P' || tok[1] < '1' || tok[1] > '6') {
        return NULL;
    }
    ptype = tok[1] - '0';
    if (!fi_pnm_next_token(io, handle, tok, sizeof(tok))) return NULL;
    w = atoi(tok);
    if (!fi_pnm_next_token(io, handle, tok, sizeof(tok))) return NULL;
    h = atoi(tok);
    if (w <= 0 || h <= 0) return NULL;

    if (ptype != 1 && ptype != 4) {
        if (!fi_pnm_next_token(io, handle, tok, sizeof(tok))) return NULL;
        maxval = atoi(tok);
        if (maxval <= 0 || maxval > 65535) return NULL;
    }

    if (ptype == 1 || ptype == 4) {
        freeimg_rgbquad *pal;
        dib = freeimg_allocate(w, h, 1, 0, 0, 0);
        if (dib == NULL) return NULL;
        pal = freeimg_get_palette(dib);
        pal[0].red = pal[0].green = pal[0].blue = 255U;
        pal[1].red = pal[1].green = pal[1].blue = 0U;
        if (ptype == 4) {
            unsigned int line = (unsigned int)((w + 7) / 8);
            for (y = 0; y < h; y++) {
                io->read_proc(freeimg_get_scanline(dib, h - 1 - y), 1U, line, handle);
            }
        } else {
            for (y = 0; y < h; y++) {
                for (x = 0; x < w; x++) {
                    fi_u8 ch = 0;
                    while (io->read_proc(&ch, 1U, 1U, handle) == 1U && ch != '0' && ch != '1') {}
                    {
                        fi_u8 v = (ch == '1') ? 1U : 0U;
                        freeimg_set_pixel_index(dib, (unsigned int)x, (unsigned int)(h - 1 - y), &v);
                    }
                }
            }
        }
        return dib;
    }

    if (ptype == 2 || ptype == 5) {
        freeimg_rgbquad *pal;
        dib = freeimg_allocate(w, h, 8, 0, 0, 0);
        if (dib == NULL) return NULL;
        pal = freeimg_get_palette(dib);
        for (x = 0; x < 256; x++) {
            pal[x].red = pal[x].green = pal[x].blue = (fi_u8)x; pal[x].reserved = 0U;
        }
        for (y = 0; y < h; y++) {
            fi_u8 *row = freeimg_get_scanline(dib, h - 1 - y);
            if (ptype == 5 && maxval <= 255) {
                io->read_proc(row, 1U, (unsigned int)w, handle);
                if (maxval != 255) {
                    for (x = 0; x < w; x++) row[x] = (fi_u8)((row[x] * 255) / maxval);
                }
            } else {
                for (x = 0; x < w; x++) {
                    int v = 0;
                    if (ptype == 5) {
                        fi_u8 b[2];
                        if (io->read_proc(b, 1U, 2U, handle) == 2U) v = (int)fi_read_be16(b);
                    } else if (fi_pnm_next_token(io, handle, tok, sizeof(tok))) {
                        v = atoi(tok);
                    }
                    row[x] = (fi_u8)((v * 255) / maxval);
                }
            }
        }
        return dib;
    }

    /* PPM (P3 / P6) */
    dib = freeimg_allocate(w, h, 24, 0, 0, 0);
    if (dib == NULL) return NULL;
    {
        fi_u8 *buf = (ptype == 6 && maxval <= 255) ? (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)w * 3) : NULL;
        for (y = 0; y < h; y++) {
            fi_u8 *row = freeimg_get_scanline(dib, h - 1 - y);
            if (buf != NULL) {
                io->read_proc(buf, 1U, (unsigned int)(w * 3), handle);
                for (x = 0; x < w; x++) {
                    row[x * 3 + FREEIMG_RGBA_RED]   = (maxval == 255) ? buf[x * 3 + 0] : (fi_u8)((buf[x * 3 + 0] * 255) / maxval);
                    row[x * 3 + FREEIMG_RGBA_GREEN] = (maxval == 255) ? buf[x * 3 + 1] : (fi_u8)((buf[x * 3 + 1] * 255) / maxval);
                    row[x * 3 + FREEIMG_RGBA_BLUE]  = (maxval == 255) ? buf[x * 3 + 2] : (fi_u8)((buf[x * 3 + 2] * 255) / maxval);
                }
            } else {
                for (x = 0; x < w; x++) {
                    int r = 0, g = 0, b = 0;
                    if (ptype == 6) {
                        fi_u8 px[6];
                        if (io->read_proc(px, 1U, 6U, handle) == 6U) {
                            r = (int)fi_read_be16(px); g = (int)fi_read_be16(px + 2); b = (int)fi_read_be16(px + 4);
                        }
                    } else {
                        if (fi_pnm_next_token(io, handle, tok, sizeof(tok))) r = atoi(tok);
                        if (fi_pnm_next_token(io, handle, tok, sizeof(tok))) g = atoi(tok);
                        if (fi_pnm_next_token(io, handle, tok, sizeof(tok))) b = atoi(tok);
                    }
                    row[x * 3 + FREEIMG_RGBA_RED]   = (fi_u8)((r * 255) / maxval);
                    row[x * 3 + FREEIMG_RGBA_GREEN] = (fi_u8)((g * 255) / maxval);
                    row[x * 3 + FREEIMG_RGBA_BLUE]  = (fi_u8)((b * 255) / maxval);
                }
            }
        }
        g_freeimg_alloc.free_fn(buf);
    }
    return dib;
}

static int fi_pnm_save(const freeimg_io *io, freeimg_bitmap *dib,
                       freeimg_handle handle, int page, int flags, void *data)
{
    unsigned int w, h, bpp, y, x;
    int ascii = ((flags & FREEIMG_PNM_SAVE_ASCII) != 0);
    char hdr[64];
    size_t hlen;
    (void)page; (void)data;

    if (dib == NULL || !freeimg_has_pixels(dib) || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    bpp = freeimg_get_bpp(dib);

    if (bpp == 1U) {
        hlen = freeimg_snprintf(hdr, sizeof(hdr), "P%d\n%u %u\n", ascii ? 1 : 4, w, h);
        io->write_proc(hdr, 1U, (unsigned int)hlen, handle);
        for (y = 0; y < h; y++) {
            const fi_u8 *r = freeimg_get_scanline(dib, (int)(h - 1U - y));
            if (!ascii) {
                io->write_proc(r, 1U, (w + 7U) / 8U, handle);
            } else {
                for (x = 0; x < w; x++) {
                    char c = (r[x >> 3] & (0x80U >> (x & 7U))) ? '1' : '0';
                    io->write_proc(&c, 1U, 1U, handle);
                }
                io->write_proc("\n", 1U, 1U, handle);
            }
        }
        return 1;
    }
    if (bpp == 8U) {
        hlen = freeimg_snprintf(hdr, sizeof(hdr), "P%d\n%u %u\n255\n", ascii ? 2 : 5, w, h);
        io->write_proc(hdr, 1U, (unsigned int)hlen, handle);
        for (y = 0; y < h; y++) {
            const fi_u8 *r = freeimg_get_scanline(dib, (int)(h - 1U - y));
            if (!ascii) {
                io->write_proc(r, 1U, w, handle);
            } else {
                for (x = 0; x < w; x++) {
                    char num[8];
                    size_t n = freeimg_snprintf(num, sizeof(num), "%u ", (unsigned)r[x]);
                    io->write_proc(num, 1U, (unsigned int)n, handle);
                }
                io->write_proc("\n", 1U, 1U, handle);
            }
        }
        return 1;
    }
    if (bpp == 24U) {
        fi_u8 *buf;
        hlen = freeimg_snprintf(hdr, sizeof(hdr), "P%d\n%u %u\n255\n", ascii ? 3 : 6, w, h);
        io->write_proc(hdr, 1U, (unsigned int)hlen, handle);
        buf = (!ascii) ? (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)w * 3) : NULL;
        for (y = 0; y < h; y++) {
            const fi_u8 *r = freeimg_get_scanline(dib, (int)(h - 1U - y));
            if (!ascii && buf != NULL) {
                for (x = 0; x < w; x++) {
                    buf[x * 3 + 0] = r[x * 3 + FREEIMG_RGBA_RED];
                    buf[x * 3 + 1] = r[x * 3 + FREEIMG_RGBA_GREEN];
                    buf[x * 3 + 2] = r[x * 3 + FREEIMG_RGBA_BLUE];
                }
                io->write_proc(buf, 1U, w * 3U, handle);
            } else {
                for (x = 0; x < w; x++) {
                    char num[24];
                    size_t n = freeimg_snprintf(num, sizeof(num), "%u %u %u ",
                                                (unsigned)r[x * 3 + FREEIMG_RGBA_RED],
                                                (unsigned)r[x * 3 + FREEIMG_RGBA_GREEN],
                                                (unsigned)r[x * 3 + FREEIMG_RGBA_BLUE]);
                    io->write_proc(num, 1U, (unsigned int)n, handle);
                }
                io->write_proc("\n", 1U, 1U, handle);
            }
        }
        g_freeimg_alloc.free_fn(buf);
        return 1;
    }
    return 0;
}

static int fi_pnm_supports_bpp(int bpp) { return (bpp == 1 || bpp == 8 || bpp == 24); }
static int fi_pnm_supports_type(freeimg_type t) { return (t == FREEIMG_TYPE_BITMAP); }
static const char *fi_pnm_mime(void) { return "image/x-portable-anymap"; }

void fi_init_pnm(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->mime_proc                 = fi_pnm_mime;
    plugin->validate_proc             = fi_pnm_validate;
    plugin->load_proc                 = fi_pnm_load;
    plugin->save_proc                 = fi_pnm_save;
    plugin->supports_export_bpp_proc  = fi_pnm_supports_bpp;
    plugin->supports_export_type_proc = fi_pnm_supports_type;
}

/* =========================================================================
 * Portable FloatMap (PFM) Plugin
 * ========================================================================= */
static const char *fi_pfm_format(void) { return "PFM"; }
static const char *fi_pfm_desc(void)   { return "Portable Floatmap"; }
static const char *fi_pfm_ext(void)    { return "pfm"; }
static const char *fi_pfm_mime(void)   { return "image/x-portable-floatmap"; }
static int fi_pfm_supports_type(freeimg_type t)
{
    return (t == FREEIMG_TYPE_FLOAT || t == FREEIMG_TYPE_RGBF);
}

static int fi_pfm_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 s[3];
    if (io->read_proc(s, 1U, 3U, handle) != 3U) return 0;
    return (s[0] == 'P' && (s[1] == 'F' || s[1] == 'f') && s[2] <= ' ');
}

static freeimg_bitmap *fi_pfm_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    char tok[64];
    int color, w, h, y, x, swap_endian;
    double scale;
    freeimg_bitmap *dib;
    unsigned int ch;
    (void)page; (void)flags; (void)data;

    if (!fi_pnm_next_token(io, handle, tok, sizeof(tok)) || tok[0] != 'P' ||
        (tok[1] != 'F' && tok[1] != 'f')) return NULL;
    color = (tok[1] == 'F');
    if (!fi_pnm_next_token(io, handle, tok, sizeof(tok))) return NULL;
    w = atoi(tok);
    if (!fi_pnm_next_token(io, handle, tok, sizeof(tok))) return NULL;
    h = atoi(tok);
    if (!fi_pnm_next_token(io, handle, tok, sizeof(tok))) return NULL;
    scale = atof(tok);
    if (w <= 0 || h <= 0) return NULL;

    swap_endian = ((scale > 0.0) == freeimg_is_little_endian());
    ch = color ? 3U : 1U;
    dib = freeimg_allocate_t(color ? FREEIMG_TYPE_RGBF : FREEIMG_TYPE_FLOAT, w, h, 0, 0, 0, 0);
    if (dib == NULL) return NULL;

    for (y = 0; y < h; y++) {
        fi_u32 *row = (fi_u32 *)freeimg_get_scanline(dib, y);
        unsigned int nfloats = (unsigned int)w * ch;
        if (io->read_proc(row, 4U, nfloats, handle) != nfloats) break;
        if (swap_endian) {
            for (x = 0; x < (int)nfloats; x++) row[x] = fi_swap32(row[x]);
        }
    }
    return dib;
}

static int fi_pfm_save(const freeimg_io *io, freeimg_bitmap *dib,
                       freeimg_handle handle, int page, int flags, void *data)
{
    freeimg_type t;
    unsigned int w, h, y, nfloats;
    char hdr[64];
    size_t hlen;
    (void)page; (void)flags; (void)data;

    if (dib == NULL || !freeimg_has_pixels(dib)) return 0;
    t = freeimg_get_image_type(dib);
    if (t != FREEIMG_TYPE_FLOAT && t != FREEIMG_TYPE_RGBF) return 0;
    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    nfloats = (t == FREEIMG_TYPE_RGBF) ? (w * 3U) : w;

    hlen = freeimg_snprintf(hdr, sizeof(hdr), "%s\n%u %u\n%s\n",
                            (t == FREEIMG_TYPE_RGBF) ? "PF" : "Pf",
                            w, h, freeimg_is_little_endian() ? "-1.0" : "1.0");
    if (io->write_proc(hdr, 1U, (unsigned int)hlen, handle) != (unsigned int)hlen) return 0;
    for (y = 0; y < h; y++) {
        if (io->write_proc(freeimg_get_scanline(dib, (int)y), 4U, nfloats, handle) != nfloats) return 0;
    }
    return 1;
}

void fi_init_pfm(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc               = fi_pfm_format;
    plugin->description_proc          = fi_pfm_desc;
    plugin->extension_proc            = fi_pfm_ext;
    plugin->mime_proc                 = fi_pfm_mime;
    plugin->validate_proc             = fi_pfm_validate;
    plugin->load_proc                 = fi_pfm_load;
    plugin->save_proc                 = fi_pfm_save;
    plugin->supports_export_type_proc = fi_pfm_supports_type;
}
