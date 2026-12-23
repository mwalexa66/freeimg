/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file fi_legacy_1.c
 * @brief Native strict ANSI C89 plugins for PCX, Sun Raster (RAS), SGI RGB,
 *        Wireless Bitmap (WBMP read & write), Dr. Halo (CUT), and Commodore 64
 *        KoalaPainter (KOALA).
 */

#include "../freeimg_plugin.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_alloc.h"
#include "../core/fi_sbuf.h"
#include <string.h>

/* =========================================================================
 * 1. Zsoft Paintbrush PCX
 * ========================================================================= */
static const char *fi_pcx_format(void) { return "PCX"; }
static const char *fi_pcx_desc(void)   { return "Zsoft Paintbrush"; }
static const char *fi_pcx_ext(void)    { return "pcx"; }
static const char *fi_pcx_mime(void)   { return "image/x-pcx"; }

static int fi_pcx_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 h[4];
    if (io->read_proc(h, 1U, 4U, handle) != 4U) return 0;
    return (h[0] == 0x0AU && (h[1] == 0U || h[1] == 2U || h[1] == 3U || h[1] == 5U) &&
            (h[2] == 0U || h[2] == 1U) && (h[3] == 1U || h[3] == 2U || h[3] == 4U || h[3] == 8U));
}

static freeimg_bitmap *fi_pcx_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    fi_u8 h[128];
    int xmin, ymin, xmax, ymax, w, ht, bpp_plane, nplanes, bpl, rle, y, x;
    freeimg_bitmap *dib;
    fi_u8 *line;
    size_t total_line;
    (void)page; (void)flags; (void)data;

    if (io->read_proc(h, 1U, 128U, handle) != 128U || h[0] != 0x0AU) return NULL;
    rle       = (h[2] == 1U);
    bpp_plane = (int)h[3];
    xmin      = (int)fi_read_le16(h + 4);
    ymin      = (int)fi_read_le16(h + 6);
    xmax      = (int)fi_read_le16(h + 8);
    ymax      = (int)fi_read_le16(h + 10);
    nplanes   = (int)h[65];
    bpl       = (int)fi_read_le16(h + 66);
    w  = xmax - xmin + 1;
    ht = ymax - ymin + 1;
    if (w <= 0 || ht <= 0 || bpl <= 0 || nplanes <= 0 || nplanes > 4) return NULL;

    dib = freeimg_allocate(w, ht, (bpp_plane == 8 && nplanes == 3) ? 24 : 8, 0, 0, 0);
    if (dib == NULL) return NULL;

    total_line = (size_t)bpl * (size_t)nplanes;
    line = (fi_u8 *)g_freeimg_alloc.calloc_fn(total_line, 1);
    if (line == NULL) { freeimg_unload(dib); return NULL; }

    for (y = 0; y < ht; y++) {
        size_t pos = 0;
        fi_u8 *dst = freeimg_get_scanline(dib, ht - 1 - y);
        if (!rle) {
            io->read_proc(line, 1U, (unsigned int)total_line, handle);
        } else {
            while (pos < total_line) {
                fi_u8 b = 0;
                if (io->read_proc(&b, 1U, 1U, handle) != 1U) break;
                if ((b & 0xC0U) == 0xC0U) {
                    int cnt = (int)(b & 0x3FU);
                    fi_u8 val = 0;
                    if (io->read_proc(&val, 1U, 1U, handle) != 1U) break;
                    while (cnt-- > 0 && pos < total_line) line[pos++] = val;
                } else {
                    line[pos++] = b;
                }
            }
        }
        if (bpp_plane == 8 && nplanes == 3) {
            for (x = 0; x < w; x++) {
                dst[x * 3 + FREEIMG_RGBA_RED]   = line[x];
                dst[x * 3 + FREEIMG_RGBA_GREEN] = line[bpl + x];
                dst[x * 3 + FREEIMG_RGBA_BLUE]  = line[bpl * 2 + x];
            }
        } else if (bpp_plane == 8 && nplanes == 1) {
            memcpy(dst, line, (size_t)w);
        } else if (bpp_plane == 1) {
            for (x = 0; x < w; x++) {
                int p, idx = 0;
                for (p = 0; p < nplanes; p++) {
                    if (line[p * bpl + (x >> 3)] & (0x80U >> (x & 7))) idx |= (1 << p);
                }
                dst[x] = (fi_u8)idx;
            }
        }
    }
    g_freeimg_alloc.free_fn(line);

    if (freeimg_get_bpp(dib) == 8U) {
        freeimg_rgbquad *pal = freeimg_get_palette(dib);
        int i;
        if (bpp_plane == 8 && nplanes == 1) {
            fi_u8 marker = 0;
            io->seek_proc(handle, -769L, SEEK_END);
            if (io->read_proc(&marker, 1U, 1U, handle) == 1U && marker == 0x0CU) {
                fi_u8 pbuf[768];
                if (io->read_proc(pbuf, 1U, 768U, handle) == 768U) {
                    for (i = 0; i < 256; i++) {
                        pal[i].red = pbuf[i * 3]; pal[i].green = pbuf[i * 3 + 1];
                        pal[i].blue = pbuf[i * 3 + 2]; pal[i].reserved = 0U;
                    }
                    return dib;
                }
            }
        }
        for (i = 0; i < 16; i++) {
            pal[i].red = h[16 + i * 3]; pal[i].green = h[16 + i * 3 + 1];
            pal[i].blue = h[16 + i * 3 + 2]; pal[i].reserved = 0U;
        }
        if (bpp_plane == 1 && nplanes == 1) {
            pal[0].red = pal[0].green = pal[0].blue = 0U;
            pal[1].red = pal[1].green = pal[1].blue = 255U;
        }
    }
    return dib;
}

void fi_init_pcx(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc      = fi_pcx_format;
    plugin->description_proc = fi_pcx_desc;
    plugin->extension_proc   = fi_pcx_ext;
    plugin->mime_proc        = fi_pcx_mime;
    plugin->validate_proc    = fi_pcx_validate;
    plugin->load_proc        = fi_pcx_load;
}

/* =========================================================================
 * 2. Sun Rasterfile (RAS)
 * ========================================================================= */
static const char *fi_ras_format(void) { return "RAS"; }
static const char *fi_ras_desc(void)   { return "Sun Raster Image"; }
static const char *fi_ras_ext(void)    { return "ras"; }
static const char *fi_ras_mime(void)   { return "image/x-cmu-raster"; }

static int fi_ras_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 s[4];
    if (io->read_proc(s, 1U, 4U, handle) != 4U) return 0;
    return (fi_read_be32(s) == 0x59A66A95UL);
}

static int fi_ras_read_byte(const freeimg_io *io, freeimg_handle handle,
                            int rle, int *run_cnt, fi_u8 *run_val, fi_u8 *out)
{
    if (!rle) return (io->read_proc(out, 1U, 1U, handle) == 1U);
    if (*run_cnt > 0) {
        (*run_cnt)--;
        *out = *run_val;
        return 1;
    }
    {
        fi_u8 b = 0;
        if (io->read_proc(&b, 1U, 1U, handle) != 1U) return 0;
        if (b == 0x80U) {
            fi_u8 cnt = 0;
            if (io->read_proc(&cnt, 1U, 1U, handle) != 1U) return 0;
            if (cnt == 0U) { *out = 0x80U; return 1; }
            if (io->read_proc(run_val, 1U, 1U, handle) != 1U) return 0;
            *run_cnt = (int)cnt;
            *out = *run_val;
            return 1;
        }
        *out = b;
        return 1;
    }
}

static freeimg_bitmap *fi_ras_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    fi_u8 hdr[32];
    fi_u32 w, h, depth, type, map_type, map_len;
    int rle, is_rgb, y, x, run_cnt = 0;
    fi_u8 run_val = 0;
    freeimg_bitmap *dib;
    unsigned int line_bytes;
    (void)page; (void)flags; (void)data;

    if (io->read_proc(hdr, 1U, 32U, handle) != 32U || fi_read_be32(hdr) != 0x59A66A95UL) return NULL;
    w        = fi_read_be32(hdr + 4);
    h        = fi_read_be32(hdr + 8);
    depth    = fi_read_be32(hdr + 12);
    type     = fi_read_be32(hdr + 20);
    map_type = fi_read_be32(hdr + 24);
    map_len  = fi_read_be32(hdr + 28);
    if (w == 0U || h == 0U || (depth != 1U && depth != 8U && depth != 24U && depth != 32U)) return NULL;

    rle    = (type == 2UL);
    is_rgb = (type == 3UL);
    dib = freeimg_allocate((int)w, (int)h, (int)depth, 0, 0, 0);
    if (dib == NULL) return NULL;

    if (depth <= 8U) {
        freeimg_rgbquad *pal = freeimg_get_palette(dib);
        unsigned int i;
        if (map_type == 1UL && map_len > 0U && map_len <= 768U) {
            fi_u8 mbuf[768];
            unsigned int n = map_len / 3U;
            io->read_proc(mbuf, 1U, map_len, handle);
            for (i = 0; i < n && i < 256U; i++) {
                pal[i].red = mbuf[i]; pal[i].green = mbuf[n + i]; pal[i].blue = mbuf[2 * n + i];
                pal[i].reserved = 0U;
            }
        } else {
            unsigned int n = freeimg_get_colors_used(dib);
            for (i = 0; i < n; i++) {
                fi_u8 v = (n > 1U) ? (fi_u8)((i * 255U) / (n - 1U)) : 0U;
                pal[i].red = pal[i].green = pal[i].blue = v; pal[i].reserved = 0U;
            }
            if (map_len > 0U) io->seek_proc(handle, (long)map_len, SEEK_CUR);
        }
    } else if (map_len > 0U) {
        io->seek_proc(handle, (long)map_len, SEEK_CUR);
    }

    line_bytes = ((w * depth + 15U) / 16U) * 2U; /* 16-bit padded */
    for (y = 0; y < (int)h; y++) {
        fi_u8 *row = freeimg_get_scanline(dib, (int)h - 1 - y);
        if (depth == 1U || depth == 8U) {
            unsigned int row_w = freeimg_get_line(dib);
            unsigned int i;
            for (i = 0; i < line_bytes; i++) {
                fi_u8 b = 0;
                if (!fi_ras_read_byte(io, handle, rle, &run_cnt, &run_val, &b)) break;
                if (i < row_w) row[i] = b;
            }
        } else {
            unsigned int step = depth / 8U;
            for (x = 0; x < (int)w; x++) {
                fi_u8 px[4];
                unsigned int k;
                for (k = 0; k < step; k++) fi_ras_read_byte(io, handle, rle, &run_cnt, &run_val, &px[k]);
                if (step == 3U) {
                    row[x * 3 + FREEIMG_RGBA_RED]   = is_rgb ? px[0] : px[2];
                    row[x * 3 + FREEIMG_RGBA_GREEN] = px[1];
                    row[x * 3 + FREEIMG_RGBA_BLUE]  = is_rgb ? px[2] : px[0];
                } else {
                    row[x * 4 + FREEIMG_RGBA_ALPHA] = px[0];
                    row[x * 4 + FREEIMG_RGBA_RED]   = is_rgb ? px[1] : px[3];
                    row[x * 4 + FREEIMG_RGBA_GREEN] = px[2];
                    row[x * 4 + FREEIMG_RGBA_BLUE]  = is_rgb ? px[3] : px[1];
                }
            }
            if ((w * step) & 1U) {
                fi_u8 pad;
                fi_ras_read_byte(io, handle, rle, &run_cnt, &run_val, &pad);
            }
        }
    }
    return dib;
}

void fi_init_ras(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc      = fi_ras_format;
    plugin->description_proc = fi_ras_desc;
    plugin->extension_proc   = fi_ras_ext;
    plugin->mime_proc        = fi_ras_mime;
    plugin->validate_proc    = fi_ras_validate;
    plugin->load_proc        = fi_ras_load;
}

/* =========================================================================
 * 3. Silicon Graphics SGI Image (.sgi, .rgb, .rgba, .bw)
 * ========================================================================= */
static const char *fi_sgi_format(void) { return "SGI"; }
static const char *fi_sgi_desc(void)   { return "SGI Image Format"; }
static const char *fi_sgi_ext(void)    { return "sgi,rgb,rgba,bw"; }
static const char *fi_sgi_mime(void)   { return "image/x-sgi"; }

static int fi_sgi_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 s[2];
    if (io->read_proc(s, 1U, 2U, handle) != 2U) return 0;
    return (fi_read_be16(s) == 474U);
}

static freeimg_bitmap *fi_sgi_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    long start = io->tell_proc(handle);
    fi_u8 hdr[512];
    fi_u16 w, h, z;
    int storage, bpc, bpp;
    freeimg_bitmap *dib;
    fi_u32 *offs = NULL;
    unsigned int c, y, x;
    fi_u8 *rowbuf;
    (void)page; (void)flags; (void)data;

    if (io->read_proc(hdr, 1U, 512U, handle) != 512U || fi_read_be16(hdr) != 474U) return NULL;
    storage = (int)hdr[2];
    bpc     = (int)hdr[3];
    w       = fi_read_be16(hdr + 6);
    h       = fi_read_be16(hdr + 8);
    z       = fi_read_be16(hdr + 10);
    if (bpc != 1 || w == 0U || h == 0U || z == 0U || z > 4U) return NULL;

    bpp = (z == 1U) ? 8 : ((z >= 4U) ? 32 : 24);
    dib = freeimg_allocate((int)w, (int)h, bpp, 0, 0, 0);
    if (dib == NULL) return NULL;

    if (bpp == 8) {
        freeimg_rgbquad *pal = freeimg_get_palette(dib);
        for (x = 0; x < 256U; x++) {
            pal[x].red = pal[x].green = pal[x].blue = (fi_u8)x; pal[x].reserved = 0U;
        }
    }

    rowbuf = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)w);
    if (rowbuf == NULL) { freeimg_unload(dib); return NULL; }

    if (storage == 1) {
        size_t tab_n = (size_t)h * (size_t)z;
        offs = (fi_u32 *)g_freeimg_alloc.malloc_fn(tab_n * sizeof(fi_u32));
        if (offs == NULL) { g_freeimg_alloc.free_fn(rowbuf); freeimg_unload(dib); return NULL; }
        for (y = 0; y < (unsigned int)tab_n; y++) {
            fi_u8 b4[4];
            if (io->read_proc(b4, 1U, 4U, handle) != 4U) break;
            offs[y] = fi_read_be32(b4);
        }
        io->seek_proc(handle, (long)(tab_n * 4), SEEK_CUR); /* skip length table */
    }

    for (c = 0; c < z; c++) {
        int ch_off = (c == 0U) ? FREEIMG_RGBA_RED : ((c == 1U) ? FREEIMG_RGBA_GREEN : ((c == 2U) ? FREEIMG_RGBA_BLUE : FREEIMG_RGBA_ALPHA));
        for (y = 0; y < h; y++) {
            fi_u8 *dst = freeimg_get_scanline(dib, (int)y);
            memset(rowbuf, 0, (size_t)w);
            if (storage == 0) {
                io->read_proc(rowbuf, 1U, w, handle);
            } else {
                unsigned int pos = 0;
                io->seek_proc(handle, start + (long)offs[c * h + y], SEEK_SET);
                while (pos < w) {
                    fi_u8 p = 0;
                    unsigned int cnt;
                    if (io->read_proc(&p, 1U, 1U, handle) != 1U) break;
                    cnt = p & 0x7FU;
                    if (cnt == 0U) break;
                    if (p & 0x80U) {
                        while (cnt-- > 0U && pos < w) {
                            io->read_proc(&rowbuf[pos++], 1U, 1U, handle);
                        }
                    } else {
                        fi_u8 v = 0;
                        io->read_proc(&v, 1U, 1U, handle);
                        while (cnt-- > 0U && pos < w) rowbuf[pos++] = v;
                    }
                }
            }
            if (bpp == 8) {
                memcpy(dst, rowbuf, (size_t)w);
            } else {
                unsigned int step = (unsigned int)(bpp / 8);
                for (x = 0; x < w; x++) dst[x * step + (unsigned int)ch_off] = rowbuf[x];
            }
        }
    }

    if (bpp == 32) freeimg_set_transparent(dib, 1);
    g_freeimg_alloc.free_fn(offs);
    g_freeimg_alloc.free_fn(rowbuf);
    return dib;
}

void fi_init_sgi(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc      = fi_sgi_format;
    plugin->description_proc = fi_sgi_desc;
    plugin->extension_proc   = fi_sgi_ext;
    plugin->mime_proc        = fi_sgi_mime;
    plugin->validate_proc    = fi_sgi_validate;
    plugin->load_proc        = fi_sgi_load;
}

/* =========================================================================
 * 4. Wireless Bitmap (WBMP - Read & Write)
 * ========================================================================= */
static const char *fi_wbmp_format(void) { return "WBMP"; }
static const char *fi_wbmp_desc(void)   { return "Wireless Bitmap"; }
static const char *fi_wbmp_ext(void)    { return "wap,wbmp,wbm"; }
static const char *fi_wbmp_mime(void)   { return "image/vnd.wap.wbmp"; }
static int fi_wbmp_supports_bpp(int bpp) { return (bpp == 1); }
static int fi_wbmp_supports_type(freeimg_type t) { return (t == FREEIMG_TYPE_BITMAP); }

static int fi_wbmp_read_mbi(const freeimg_io *io, freeimg_handle handle, unsigned int *out)
{
    unsigned int v = 0U;
    fi_u8 b = 0U;
    int i;
    for (i = 0; i < 5; i++) {
        if (io->read_proc(&b, 1U, 1U, handle) != 1U) return 0;
        v = (v << 7) | (unsigned int)(b & 0x7FU);
        if ((b & 0x80U) == 0U) { *out = v; return 1; }
    }
    return 0;
}

static void fi_wbmp_write_mbi(const freeimg_io *io, freeimg_handle handle, unsigned int v)
{
    fi_u8 tmp[5];
    int n = 0;
    tmp[n++] = (fi_u8)(v & 0x7FU);
    v >>= 7;
    while (v > 0U && n < 5) {
        tmp[n++] = (fi_u8)((v & 0x7FU) | 0x80U);
        v >>= 7;
    }
    while (n > 0) {
        fi_u8 b = tmp[--n];
        io->write_proc(&b, 1U, 1U, handle);
    }
}

static int fi_wbmp_validate(const freeimg_io *io, freeimg_handle handle)
{
    (void)io; (void)handle;
    return 0; /* WBMP has no magic bytes */
}

static freeimg_bitmap *fi_wbmp_load(const freeimg_io *io, freeimg_handle handle,
                                    int page, int flags, void *data)
{
    fi_u8 hdr[2];
    unsigned int w = 0U, h = 0U, y, line;
    freeimg_bitmap *dib;
    freeimg_rgbquad *pal;
    (void)page; (void)flags; (void)data;

    if (io->read_proc(hdr, 1U, 2U, handle) != 2U || hdr[0] != 0U || hdr[1] != 0U) return NULL;
    if (!fi_wbmp_read_mbi(io, handle, &w) || !fi_wbmp_read_mbi(io, handle, &h) || w == 0U || h == 0U) {
        return NULL;
    }
    dib = freeimg_allocate((int)w, (int)h, 1, 0, 0, 0);
    if (dib == NULL) return NULL;
    pal = freeimg_get_palette(dib);
    pal[0].red = pal[0].green = pal[0].blue = 0U;
    pal[1].red = pal[1].green = pal[1].blue = 255U;

    line = (w + 7U) / 8U;
    for (y = 0; y < h; y++) {
        io->read_proc(freeimg_get_scanline(dib, (int)(h - 1U - y)), 1U, line, handle);
    }
    return dib;
}

static int fi_wbmp_save(const freeimg_io *io, freeimg_bitmap *dib,
                        freeimg_handle handle, int page, int flags, void *data)
{
    fi_u8 hdr[2] = { 0, 0 };
    unsigned int w, h, y, line;
    (void)page; (void)flags; (void)data;

    if (dib == NULL || !freeimg_has_pixels(dib) || freeimg_get_bpp(dib) != 1U) return 0;
    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    if (io->write_proc(hdr, 1U, 2U, handle) != 2U) return 0;
    fi_wbmp_write_mbi(io, handle, w);
    fi_wbmp_write_mbi(io, handle, h);
    line = (w + 7U) / 8U;
    for (y = 0; y < h; y++) {
        if (io->write_proc(freeimg_get_scanline(dib, (int)(h - 1U - y)), 1U, line, handle) != line) return 0;
    }
    return 1;
}

void fi_init_wbmp(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc               = fi_wbmp_format;
    plugin->description_proc          = fi_wbmp_desc;
    plugin->extension_proc            = fi_wbmp_ext;
    plugin->mime_proc                 = fi_wbmp_mime;
    plugin->validate_proc             = fi_wbmp_validate;
    plugin->load_proc                 = fi_wbmp_load;
    plugin->save_proc                 = fi_wbmp_save;
    plugin->supports_export_bpp_proc  = fi_wbmp_supports_bpp;
    plugin->supports_export_type_proc = fi_wbmp_supports_type;
}

/* =========================================================================
 * 5. Dr. Halo CUT & 6. C64 KoalaPainter KOALA
 * ========================================================================= */
static const char *fi_cut_format(void) { return "CUT"; }
static const char *fi_cut_desc(void)   { return "Dr. Halo"; }
static const char *fi_cut_ext(void)    { return "cut"; }
static const char *fi_cut_mime(void)   { return "image/x-cut"; }
static int fi_cut_validate(const freeimg_io *io, freeimg_handle h) { (void)io; (void)h; return 0; }

static freeimg_bitmap *fi_cut_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    fi_u8 hdr[6];
    fi_u16 w, h;
    freeimg_bitmap *dib;
    freeimg_rgbquad *pal;
    unsigned int y, i;
    (void)page; (void)flags; (void)data;

    if (io->read_proc(hdr, 1U, 6U, handle) != 6U) return NULL;
    w = fi_read_le16(hdr);
    h = fi_read_le16(hdr + 2);
    if (w == 0U || h == 0U || fi_read_le16(hdr + 4) != 0U) return NULL;

    dib = freeimg_allocate((int)w, (int)h, 8, 0, 0, 0);
    if (dib == NULL) return NULL;
    pal = freeimg_get_palette(dib);
    for (i = 0; i < 256U; i++) {
        pal[i].red = pal[i].green = pal[i].blue = (fi_u8)i; pal[i].reserved = 0U;
    }

    for (y = 0; y < h; y++) {
        fi_u8 b2[2];
        fi_u16 line_len;
        fi_u8 *dst = freeimg_get_scanline(dib, (int)(h - 1U - y));
        unsigned int x = 0U, rem;
        if (io->read_proc(b2, 1U, 2U, handle) != 2U) break;
        line_len = fi_read_le16(b2);
        rem = line_len;
        while (rem > 0U && x < w) {
            fi_u8 c = 0U;
            if (io->read_proc(&c, 1U, 1U, handle) != 1U) break;
            rem--;
            if (c == 0U) break;
            if (c & 0x80U) {
                unsigned int cnt = c & 0x7FU;
                fi_u8 v = 0U;
                if (rem > 0U) { io->read_proc(&v, 1U, 1U, handle); rem--; }
                while (cnt-- > 0U && x < w) dst[x++] = v;
            } else {
                unsigned int cnt = c;
                while (cnt-- > 0U && rem > 0U && x < w) {
                    io->read_proc(&dst[x++], 1U, 1U, handle);
                    rem--;
                }
            }
        }
        if (rem > 0U) io->seek_proc(handle, (long)rem, SEEK_CUR);
    }
    return dib;
}

void fi_init_cut(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc      = fi_cut_format;
    plugin->description_proc = fi_cut_desc;
    plugin->extension_proc   = fi_cut_ext;
    plugin->mime_proc        = fi_cut_mime;
    plugin->validate_proc    = fi_cut_validate;
    plugin->load_proc        = fi_cut_load;
}

/* Commodore 64 KoalaPainter */
static const char *fi_koala_format(void) { return "KOALA"; }
static const char *fi_koala_desc(void)   { return "C64 Koala Graphics"; }
static const char *fi_koala_ext(void)    { return "koa"; }
static const char *fi_koala_mime(void)   { return "image/x-koala"; }
static int fi_koala_validate(const freeimg_io *io, freeimg_handle h) { (void)io; (void)h; return 0; }

static const fi_u8 g_c64_pal[16][3] = {
    {0,0,0}, {255,255,255}, {136,0,0}, {170,255,238},
    {204,68,204}, {0,204,85}, {0,0,170}, {238,238,119},
    {221,136,85}, {102,68,0}, {255,119,119}, {51,51,51},
    {119,119,119}, {170,255,102}, {0,136,255}, {187,187,187}
};

static freeimg_bitmap *fi_koala_load(const freeimg_io *io, freeimg_handle handle,
                                     int page, int flags, void *data)
{
    fi_u8 *buf;
    fi_u8 load_addr[2];
    freeimg_bitmap *dib;
    int y, x;
    (void)page; (void)flags; (void)data;

    if (io->read_proc(load_addr, 1U, 2U, handle) != 2U) return NULL;
    buf = (fi_u8 *)g_freeimg_alloc.malloc_fn(10001);
    if (buf == NULL) return NULL;
    if (io->read_proc(buf, 1U, 10001U, handle) != 10001U) {
        g_freeimg_alloc.free_fn(buf);
        return NULL;
    }

    dib = freeimg_allocate(320, 200, 24, 0, 0, 0);
    if (dib != NULL) {
        fi_u8 bg = buf[10000] & 0x0FU;
        for (y = 0; y < 200; y++) {
            fi_u8 *row = freeimg_get_scanline(dib, 199 - y);
            int cy = y >> 3;
            int ry = y & 7;
            for (x = 0; x < 160; x++) {
                int cx = x >> 2;
                int cell = cy * 40 + cx;
                fi_u8 byte = buf[cell * 8 + ry];
                unsigned int bits = (byte >> (6 - (x & 3) * 2)) & 3U;
                fi_u8 ci = bg;
                if      (bits == 1U) ci = (fi_u8)(buf[8000 + cell] >> 4);
                else if (bits == 2U) ci = (fi_u8)(buf[8000 + cell] & 0x0FU);
                else if (bits == 3U) ci = (fi_u8)(buf[9000 + cell] & 0x0FU);
                {
                    int px = x * 2;
                    row[px * 3 + FREEIMG_RGBA_RED]   = row[(px + 1) * 3 + FREEIMG_RGBA_RED]   = g_c64_pal[ci][0];
                    row[px * 3 + FREEIMG_RGBA_GREEN] = row[(px + 1) * 3 + FREEIMG_RGBA_GREEN] = g_c64_pal[ci][1];
                    row[px * 3 + FREEIMG_RGBA_BLUE]  = row[(px + 1) * 3 + FREEIMG_RGBA_BLUE]  = g_c64_pal[ci][2];
                }
            }
        }
    }
    g_freeimg_alloc.free_fn(buf);
    return dib;
}

void fi_init_koala(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc      = fi_koala_format;
    plugin->description_proc = fi_koala_desc;
    plugin->extension_proc   = fi_koala_ext;
    plugin->mime_proc        = fi_koala_mime;
    plugin->validate_proc    = fi_koala_validate;
    plugin->load_proc        = fi_koala_load;
}
