/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file fi_tga.c
 * @brief Truevision TARGA (TGA) plugin supporting 8/16/24/32-bit uncompressed
 *        and RLE-compressed read & write.
 */

#include "../freeimg_plugin.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_alloc.h"
#include "../core/fi_sbuf.h"
#include <string.h>

static const char *fi_tga_format(void) { return "TARGA"; }
static const char *fi_tga_desc(void)   { return "Truevision Targa"; }
static const char *fi_tga_ext(void)    { return "tga,targa"; }
static const char *fi_tga_mime(void)   { return "image/x-tga"; }
static int fi_tga_supports_bpp(int bpp) { return (bpp == 8 || bpp == 16 || bpp == 24 || bpp == 32); }
static int fi_tga_supports_type(freeimg_type t) { return (t == FREEIMG_TYPE_BITMAP); }

static int fi_tga_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 h[18];
    fi_u8 type, bpp;
    fi_u16 w, ht;
    if (io->read_proc(h, 1U, 18U, handle) != 18U) return 0;
    type = h[2];
    w    = fi_read_le16(h + 12);
    ht   = fi_read_le16(h + 14);
    bpp  = h[16];
    if (h[1] > 1U || w == 0U || ht == 0U) return 0;
    if (type != 1U && type != 2U && type != 3U && type != 9U && type != 10U && type != 11U) return 0;
    if (bpp != 8U && bpp != 15U && bpp != 16U && bpp != 24U && bpp != 32U) return 0;
    /* Check optional TGA 2.0 footer signature if present, else rely on header sanity only when explicitly called */
    return 0; /* TGA lacks a strict magic header; avoid false positives during auto-probe */
}

static void fi_tga_store_pixel(fi_u8 *dst, const fi_u8 *px, int bpp)
{
    if (bpp == 8) {
        dst[0] = px[0];
    } else if (bpp == 16) {
        fi_u16 v = fi_read_le16(px);
        *(fi_u16 *)dst = (fi_u16)(v & 0x7FFFU);
    } else if (bpp == 24) {
        dst[FREEIMG_RGBA_BLUE]  = px[0];
        dst[FREEIMG_RGBA_GREEN] = px[1];
        dst[FREEIMG_RGBA_RED]   = px[2];
    } else if (bpp == 32) {
        dst[FREEIMG_RGBA_BLUE]  = px[0];
        dst[FREEIMG_RGBA_GREEN] = px[1];
        dst[FREEIMG_RGBA_RED]   = px[2];
        dst[FREEIMG_RGBA_ALPHA] = px[3];
    }
}

static freeimg_bitmap *fi_tga_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    fi_u8 h[18];
    fi_u8 id_len, cmap_type, img_type, cmap_bpp, bpp, desc;
    fi_u16 cmap_first, cmap_len, w, ht;
    int dst_bpp, bytes_pp, topdown, rle, y, x;
    freeimg_bitmap *dib;
    (void)page; (void)flags; (void)data;

    if (io->read_proc(h, 1U, 18U, handle) != 18U) return NULL;
    id_len     = h[0];
    cmap_type  = h[1];
    img_type   = h[2];
    cmap_first = fi_read_le16(h + 3);
    cmap_len   = fi_read_le16(h + 5);
    cmap_bpp   = h[7];
    w          = fi_read_le16(h + 12);
    ht         = fi_read_le16(h + 14);
    bpp        = h[16];
    desc       = h[17];

    if (w == 0U || ht == 0U) return NULL;
    if (img_type != 1U && img_type != 2U && img_type != 3U &&
        img_type != 9U && img_type != 10U && img_type != 11U) return NULL;

    dst_bpp  = (bpp == 15U) ? 16 : (int)bpp;
    if (!fi_tga_supports_bpp(dst_bpp)) return NULL;
    bytes_pp = dst_bpp / 8;
    topdown  = ((desc & 0x20U) != 0U);
    rle      = (img_type >= 9U);

    if (id_len > 0U) io->seek_proc(handle, (long)id_len, SEEK_CUR);

    dib = freeimg_allocate((int)w, (int)ht, dst_bpp,
                           (dst_bpp == 16) ? FREEIMG_16_555_RED_MASK   : 0U,
                           (dst_bpp == 16) ? FREEIMG_16_555_GREEN_MASK : 0U,
                           (dst_bpp == 16) ? FREEIMG_16_555_BLUE_MASK  : 0U);
    if (dib == NULL) return NULL;

    if (dst_bpp == 8) {
        freeimg_rgbquad *pal = freeimg_get_palette(dib);
        int i;
        for (i = 0; i < 256; i++) {
            pal[i].red = pal[i].green = pal[i].blue = (fi_u8)i; pal[i].reserved = 0U;
        }
        if (cmap_type == 1U && cmap_len > 0U) {
            int cb = (cmap_bpp + 7) / 8;
            for (i = 0; i < (int)cmap_len; i++) {
                fi_u8 ce[4];
                int idx = (int)cmap_first + i;
                if (io->read_proc(ce, 1U, (unsigned int)cb, handle) != (unsigned int)cb) break;
                if (idx >= 0 && idx < 256) {
                    if (cb >= 3) {
                        pal[idx].blue = ce[0]; pal[idx].green = ce[1]; pal[idx].red = ce[2];
                    } else if (cb == 2) {
                        fi_u16 v = fi_read_le16(ce);
                        pal[idx].red   = (fi_u8)(((v >> 10) & 31U) * 255U / 31U);
                        pal[idx].green = (fi_u8)(((v >> 5)  & 31U) * 255U / 31U);
                        pal[idx].blue  = (fi_u8)(( v        & 31U) * 255U / 31U);
                    }
                }
            }
        }
    } else if (cmap_type == 1U && cmap_len > 0U) {
        io->seek_proc(handle, (long)cmap_len * (long)((cmap_bpp + 7) / 8), SEEK_CUR);
    }

    if (!rle) {
        fi_u8 *rowbuf = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)w * (size_t)bytes_pp);
        if (rowbuf == NULL) { freeimg_unload(dib); return NULL; }
        for (y = 0; y < (int)ht; y++) {
            fi_u8 *drow = freeimg_get_scanline(dib, topdown ? ((int)ht - 1 - y) : y);
            if (io->read_proc(rowbuf, 1U, (unsigned int)((size_t)w * (size_t)bytes_pp), handle) == 0U) break;
            for (x = 0; x < (int)w; x++) {
                fi_tga_store_pixel(drow + (size_t)x * (size_t)bytes_pp,
                                   rowbuf + (size_t)x * (size_t)bytes_pp, dst_bpp);
            }
        }
        g_freeimg_alloc.free_fn(rowbuf);
    } else {
        size_t total = (size_t)w * (size_t)ht;
        size_t pos = 0;
        while (pos < total) {
            fi_u8 pkt = 0;
            int cnt;
            if (io->read_proc(&pkt, 1U, 1U, handle) != 1U) break;
            cnt = (int)(pkt & 0x7FU) + 1;
            if (pkt & 0x80U) {
                fi_u8 px[4];
                if (io->read_proc(px, 1U, (unsigned int)bytes_pp, handle) != (unsigned int)bytes_pp) break;
                while (cnt-- > 0 && pos < total) {
                    int py = (int)(pos / w);
                    int px_x = (int)(pos % w);
                    fi_u8 *drow = freeimg_get_scanline(dib, topdown ? ((int)ht - 1 - py) : py);
                    fi_tga_store_pixel(drow + (size_t)px_x * (size_t)bytes_pp, px, dst_bpp);
                    pos++;
                }
            } else {
                while (cnt-- > 0 && pos < total) {
                    fi_u8 px[4];
                    int py = (int)(pos / w);
                    int px_x = (int)(pos % w);
                    fi_u8 *drow = freeimg_get_scanline(dib, topdown ? ((int)ht - 1 - py) : py);
                    if (io->read_proc(px, 1U, (unsigned int)bytes_pp, handle) != (unsigned int)bytes_pp) break;
                    fi_tga_store_pixel(drow + (size_t)px_x * (size_t)bytes_pp, px, dst_bpp);
                    pos++;
                }
            }
        }
    }

    if (dst_bpp == 32) freeimg_set_transparent(dib, 1);
    return dib;
}

static int fi_tga_save(const freeimg_io *io, freeimg_bitmap *dib,
                       freeimg_handle handle, int page, int flags, void *data)
{
    fi_u8 h[18];
    unsigned int w, ht, bpp, bytes_pp, y, x;
    int is_pal, is_rle;
    fi_u8 *row;
    (void)page; (void)data;

    if (dib == NULL || !freeimg_has_pixels(dib) || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    bpp = freeimg_get_bpp(dib);
    if (!fi_tga_supports_bpp((int)bpp)) return 0;
    w  = freeimg_get_width(dib);
    ht = freeimg_get_height(dib);
    bytes_pp = bpp / 8U;
    is_pal   = (bpp == 8U && freeimg_get_color_type(dib) == FREEIMG_COLOR_PALETTE);
    is_rle   = ((flags & FREEIMG_TARGA_SAVE_RLE) != 0);

    memset(h, 0, sizeof(h));
    if (is_pal) {
        h[1] = 1U;
        h[2] = is_rle ? 9U : 1U;
        fi_write_le16(h + 5, 256U);
        h[7] = 24U;
    } else if (bpp == 8U) {
        h[2] = is_rle ? 11U : 3U;
    } else {
        h[2] = is_rle ? 10U : 2U;
    }
    fi_write_le16(h + 12, (fi_u16)w);
    fi_write_le16(h + 14, (fi_u16)ht);
    h[16] = (fi_u8)bpp;
    h[17] = (bpp == 32U) ? 8U : 0U;
    if (io->write_proc(h, 1U, 18U, handle) != 18U) return 0;

    if (is_pal) {
        const freeimg_rgbquad *pal = freeimg_get_palette(dib);
        for (x = 0; x < 256U; x++) {
            fi_u8 bgr[3];
            bgr[0] = pal[x].blue; bgr[1] = pal[x].green; bgr[2] = pal[x].red;
            if (io->write_proc(bgr, 1U, 3U, handle) != 3U) return 0;
        }
    }

    row = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)w * (size_t)bytes_pp);
    if (row == NULL) return 0;

    for (y = 0; y < ht; y++) {
        const fi_u8 *s = freeimg_get_scanline(dib, (int)y);
        for (x = 0; x < w; x++) {
            fi_u8 *d = row + (size_t)x * bytes_pp;
            const fi_u8 *p = s + (size_t)x * bytes_pp;
            if (bpp == 8U) {
                d[0] = p[0];
            } else if (bpp == 16U) {
                fi_write_le16(d, *(const fi_u16 *)p);
            } else if (bpp == 24U) {
                d[0] = p[FREEIMG_RGBA_BLUE]; d[1] = p[FREEIMG_RGBA_GREEN]; d[2] = p[FREEIMG_RGBA_RED];
            } else {
                d[0] = p[FREEIMG_RGBA_BLUE]; d[1] = p[FREEIMG_RGBA_GREEN];
                d[2] = p[FREEIMG_RGBA_RED];  d[3] = p[FREEIMG_RGBA_ALPHA];
            }
        }
        if (!is_rle) {
            if (io->write_proc(row, 1U, (unsigned int)((size_t)w * bytes_pp), handle) !=
                (unsigned int)((size_t)w * bytes_pp)) {
                g_freeimg_alloc.free_fn(row); return 0;
            }
        } else {
            unsigned int i = 0;
            while (i < w) {
                unsigned int run = 1;
                while (i + run < w && run < 128U &&
                       memcmp(row + (size_t)i * bytes_pp, row + (size_t)(i + run) * bytes_pp, bytes_pp) == 0) {
                    run++;
                }
                if (run > 1U) {
                    fi_u8 pkt = (fi_u8)(0x80U | (run - 1U));
                    io->write_proc(&pkt, 1U, 1U, handle);
                    io->write_proc(row + (size_t)i * bytes_pp, 1U, bytes_pp, handle);
                    i += run;
                } else {
                    unsigned int raw_n = 1;
                    while (i + raw_n < w && raw_n < 128U) {
                        if (i + raw_n + 1U < w &&
                            memcmp(row + (size_t)(i + raw_n) * bytes_pp,
                                   row + (size_t)(i + raw_n + 1U) * bytes_pp, bytes_pp) == 0) {
                            break;
                        }
                        raw_n++;
                    }
                    {
                        fi_u8 pkt = (fi_u8)(raw_n - 1U);
                        io->write_proc(&pkt, 1U, 1U, handle);
                        io->write_proc(row + (size_t)i * bytes_pp, 1U, raw_n * bytes_pp, handle);
                    }
                    i += raw_n;
                }
            }
        }
    }

    g_freeimg_alloc.free_fn(row);
    return 1;
}

void fi_init_targa(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc               = fi_tga_format;
    plugin->description_proc          = fi_tga_desc;
    plugin->extension_proc            = fi_tga_ext;
    plugin->mime_proc                 = fi_tga_mime;
    plugin->validate_proc             = fi_tga_validate;
    plugin->load_proc                 = fi_tga_load;
    plugin->save_proc                 = fi_tga_save;
    plugin->supports_export_bpp_proc  = fi_tga_supports_bpp;
    plugin->supports_export_type_proc = fi_tga_supports_type;
}
