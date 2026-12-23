/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file fi_bmp.c
 * @brief Windows / OS2 BMP format plugin (1/4/8/16/24/32 bpp, BI_RGB,
 *        BI_RLE4, BI_RLE8, BI_BITFIELDS read & write).
 */

#include "../freeimg_plugin.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_alloc.h"
#include "../freeimg_log.h"
#include "../core/fi_sbuf.h"
#include <string.h>

#define FI_BMP_BI_RGB       0UL
#define FI_BMP_BI_RLE8      1UL
#define FI_BMP_BI_RLE4      2UL
#define FI_BMP_BI_BITFIELDS 3UL

static const char *fi_bmp_format(void) { return "BMP"; }
static const char *fi_bmp_desc(void)   { return "Windows or OS/2 Bitmap"; }
static const char *fi_bmp_ext(void)    { return "bmp"; }
static const char *fi_bmp_mime(void)   { return "image/bmp"; }
static int fi_bmp_supports_bpp(int bpp)
{
    return (bpp == 1 || bpp == 4 || bpp == 8 || bpp == 16 || bpp == 24 || bpp == 32);
}
static int fi_bmp_supports_type(freeimg_type t) { return (t == FREEIMG_TYPE_BITMAP); }
static int fi_bmp_supports_nopix(void) { return 1; }

static int fi_bmp_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 sig[2];
    if (io->read_proc(sig, 1U, 2U, handle) != 2U) return 0;
    return (sig[0] == 'B' && sig[1] == 'M');
}

static unsigned int fi_mask_shift(fi_u32 mask)
{
    unsigned int s = 0U;
    if (mask == 0UL) return 0U;
    while ((mask & 1UL) == 0UL) { mask >>= 1; s++; }
    return s;
}

static unsigned int fi_mask_bits(fi_u32 mask)
{
    unsigned int c = 0U;
    while (mask != 0UL) {
        if (mask & 1UL) c++;
        mask >>= 1;
    }
    return c;
}

static fi_u8 fi_extract_masked(fi_u32 v, fi_u32 mask, unsigned int shift, unsigned int bits)
{
    fi_u32 raw;
    if (mask == 0UL || bits == 0U) return 0U;
    raw = (v & mask) >> shift;
    if (bits >= 8U) return (fi_u8)(raw >> (bits - 8U));
    return (fi_u8)((raw * 255UL) / ((1UL << bits) - 1UL));
}

static int fi_bmp_decode_rle8(const freeimg_io *io, freeimg_handle handle,
                              freeimg_bitmap *dib, int topdown)
{
    int w = (int)freeimg_get_width(dib);
    int h = (int)freeimg_get_height(dib);
    int x = 0, y = 0;
    fi_u8 pair[2];

    while (y < h && io->read_proc(pair, 1U, 2U, handle) == 2U) {
        if (pair[0] > 0U) {
            fi_u8 *row = freeimg_get_scanline(dib, topdown ? (h - 1 - y) : y);
            int cnt = (int)pair[0];
            while (cnt-- > 0 && x < w) {
                row[x++] = pair[1];
            }
        } else {
            if (pair[1] == 0U) {
                x = 0; y++;
            } else if (pair[1] == 1U) {
                break;
            } else if (pair[1] == 2U) {
                fi_u8 delta[2];
                if (io->read_proc(delta, 1U, 2U, handle) != 2U) break;
                x += (int)delta[0];
                y += (int)delta[1];
            } else {
                fi_u8 *row = freeimg_get_scanline(dib, topdown ? (h - 1 - y) : y);
                int cnt = (int)pair[1];
                int i;
                for (i = 0; i < cnt; i++) {
                    fi_u8 b = 0;
                    if (io->read_proc(&b, 1U, 1U, handle) != 1U) return 1;
                    if (x < w) row[x++] = b;
                }
                if (cnt & 1) {
                    fi_u8 pad;
                    (void)io->read_proc(&pad, 1U, 1U, handle);
                }
            }
        }
    }
    return 1;
}

static int fi_bmp_decode_rle4(const freeimg_io *io, freeimg_handle handle,
                              freeimg_bitmap *dib, int topdown)
{
    int w = (int)freeimg_get_width(dib);
    int h = (int)freeimg_get_height(dib);
    int x = 0, y = 0;
    fi_u8 pair[2];

    while (y < h && io->read_proc(pair, 1U, 2U, handle) == 2U) {
        if (pair[0] > 0U) {
            int dy = topdown ? (h - 1 - y) : y;
            int cnt = (int)pair[0];
            int i;
            for (i = 0; i < cnt && x < w; i++, x++) {
                fi_u8 idx = (fi_u8)((i & 1) ? (pair[1] & 0x0FU) : (pair[1] >> 4));
                freeimg_set_pixel_index(dib, (unsigned int)x, (unsigned int)dy, &idx);
            }
        } else {
            if (pair[1] == 0U) {
                x = 0; y++;
            } else if (pair[1] == 1U) {
                break;
            } else if (pair[1] == 2U) {
                fi_u8 delta[2];
                if (io->read_proc(delta, 1U, 2U, handle) != 2U) break;
                x += (int)delta[0];
                y += (int)delta[1];
            } else {
                int dy = topdown ? (h - 1 - y) : y;
                int cnt = (int)pair[1];
                int bytes = (cnt + 1) / 2;
                int i;
                for (i = 0; i < bytes; i++) {
                    fi_u8 b = 0;
                    fi_u8 hi, lo;
                    if (io->read_proc(&b, 1U, 1U, handle) != 1U) return 1;
                    hi = (fi_u8)(b >> 4);
                    lo = (fi_u8)(b & 0x0FU);
                    if (x < w && (i * 2) < cnt) {
                        freeimg_set_pixel_index(dib, (unsigned int)x++, (unsigned int)dy, &hi);
                    }
                    if (x < w && (i * 2 + 1) < cnt) {
                        freeimg_set_pixel_index(dib, (unsigned int)x++, (unsigned int)dy, &lo);
                    }
                }
                if (bytes & 1) {
                    fi_u8 pad;
                    (void)io->read_proc(&pad, 1U, 1U, handle);
                }
            }
        }
    }
    return 1;
}

static freeimg_bitmap *fi_bmp_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    long start_pos;
    fi_u8 fhdr[14];
    fi_u8 ihdr[124];
    fi_u32 off_bits, bih_size, comp = FI_BMP_BI_RGB, clr_used = 0U;
    fi_i32 width = 0, height = 0, xppm = 2835, yppm = 2835;
    fi_u16 bpp = 0U;
    int topdown = 0;
    int header_only = ((flags & FREEIMG_LOAD_NOPIXELS) != 0);
    fi_u32 rmask = 0UL, gmask = 0UL, bmask = 0UL, amask = 0UL;
    freeimg_bitmap *dib;
    int y;
    (void)page;
    (void)data;

    start_pos = io->tell_proc(handle);
    if (io->read_proc(fhdr, 1U, 14U, handle) != 14U || fhdr[0] != 'B' || fhdr[1] != 'M') {
        return NULL;
    }
    off_bits = fi_read_le32(fhdr + 10);

    if (io->read_proc(ihdr, 1U, 4U, handle) != 4U) return NULL;
    bih_size = fi_read_le32(ihdr);

    if (bih_size == 12UL) {
        /* OS/2 BITMAPCOREHEADER */
        if (io->read_proc(ihdr + 4, 1U, 8U, handle) != 8U) return NULL;
        width  = (fi_i32)fi_read_le16(ihdr + 4);
        height = (fi_i32)fi_read_le16(ihdr + 6);
        bpp    = fi_read_le16(ihdr + 10);
    } else if (bih_size >= 40UL && bih_size <= 256UL) {
        size_t to_read = (bih_size > sizeof(ihdr)) ? sizeof(ihdr) : (size_t)bih_size;
        if (io->read_proc(ihdr + 4, 1U, (unsigned int)(to_read - 4), handle) != (unsigned int)(to_read - 4)) {
            return NULL;
        }
        if (bih_size > to_read) {
            io->seek_proc(handle, (long)(bih_size - to_read), SEEK_CUR);
        }
        width    = (fi_i32)fi_read_le32(ihdr + 4);
        height   = (fi_i32)fi_read_le32(ihdr + 8);
        bpp      = fi_read_le16(ihdr + 14);
        comp     = fi_read_le32(ihdr + 16);
        xppm     = (fi_i32)fi_read_le32(ihdr + 24);
        yppm     = (fi_i32)fi_read_le32(ihdr + 28);
        clr_used = fi_read_le32(ihdr + 32);

        if (comp == FI_BMP_BI_BITFIELDS) {
            if (bih_size >= 52UL) {
                rmask = fi_read_le32(ihdr + 40);
                gmask = fi_read_le32(ihdr + 44);
                bmask = fi_read_le32(ihdr + 48);
                if (bih_size >= 56UL) amask = fi_read_le32(ihdr + 52);
            } else {
                fi_u8 masks[12];
                if (io->read_proc(masks, 1U, 12U, handle) == 12U) {
                    rmask = fi_read_le32(masks);
                    gmask = fi_read_le32(masks + 4);
                    bmask = fi_read_le32(masks + 8);
                }
            }
        }
    } else {
        return NULL;
    }

    if (height < 0) {
        topdown = 1;
        height = -height;
    }
    if (width <= 0 || height <= 0 || !fi_bmp_supports_bpp((int)bpp)) {
        return NULL;
    }

    dib = freeimg_allocate_header(header_only, (int)width, (int)height, (int)bpp,
                                  (unsigned int)rmask, (unsigned int)gmask, (unsigned int)bmask);
    if (dib == NULL) return NULL;
    freeimg_set_dots_per_meter_x(dib, (unsigned int)(xppm > 0 ? xppm : 2835));
    freeimg_set_dots_per_meter_y(dib, (unsigned int)(yppm > 0 ? yppm : 2835));

    if (bpp <= 8U) {
        unsigned int ncolors = (clr_used > 0U && clr_used <= (1U << bpp)) ? clr_used : (1U << bpp);
        freeimg_rgbquad *pal = freeimg_get_palette(dib);
        unsigned int i;
        if (bih_size == 12UL) {
            for (i = 0; i < ncolors; i++) {
                fi_u8 bgr[3];
                if (io->read_proc(bgr, 1U, 3U, handle) != 3U) break;
                pal[i].blue = bgr[0]; pal[i].green = bgr[1]; pal[i].red = bgr[2]; pal[i].reserved = 0U;
            }
        } else {
            for (i = 0; i < ncolors; i++) {
                fi_u8 bgra[4];
                if (io->read_proc(bgra, 1U, 4U, handle) != 4U) break;
                pal[i].blue = bgra[0]; pal[i].green = bgra[1]; pal[i].red = bgra[2]; pal[i].reserved = 0U;
            }
        }
    }

    if (header_only) {
        return dib;
    }

    if (off_bits > 0UL) {
        io->seek_proc(handle, start_pos + (long)off_bits, SEEK_SET);
    }

    if (comp == FI_BMP_BI_RLE8 && bpp == 8U) {
        fi_bmp_decode_rle8(io, handle, dib, topdown);
    } else if (comp == FI_BMP_BI_RLE4 && bpp == 4U) {
        fi_bmp_decode_rle4(io, handle, dib, topdown);
    } else {
        unsigned int pitch = freeimg_get_pitch(dib);
        for (y = 0; y < height; y++) {
            int dy = topdown ? (height - 1 - y) : y;
            fi_u8 *row = freeimg_get_scanline(dib, dy);
            if (io->read_proc(row, 1U, pitch, handle) != pitch) {
                break;
            }
            if (bpp == 32U && comp == FI_BMP_BI_BITFIELDS && rmask != 0UL) {
                unsigned int rs = fi_mask_shift(rmask), rb = fi_mask_bits(rmask);
                unsigned int gs = fi_mask_shift(gmask), gb = fi_mask_bits(gmask);
                unsigned int bs = fi_mask_shift(bmask), bb = fi_mask_bits(bmask);
                unsigned int as = fi_mask_shift(amask), ab = fi_mask_bits(amask);
                int x;
                for (x = 0; x < width; x++) {
                    fi_u32 px = fi_read_le32(row + (size_t)x * 4);
                    row[x * 4 + FREEIMG_RGBA_RED]   = fi_extract_masked(px, rmask, rs, rb);
                    row[x * 4 + FREEIMG_RGBA_GREEN] = fi_extract_masked(px, gmask, gs, gb);
                    row[x * 4 + FREEIMG_RGBA_BLUE]  = fi_extract_masked(px, bmask, bs, bb);
                    row[x * 4 + FREEIMG_RGBA_ALPHA] = (amask != 0UL) ? fi_extract_masked(px, amask, as, ab) : 255U;
                }
            }
        }
    }

    return dib;
}

static int fi_bmp_save(const freeimg_io *io, freeimg_bitmap *dib,
                       freeimg_handle handle, int page, int flags, void *data)
{
    fi_u8 fhdr[14];
    fi_u8 ihdr[40];
    unsigned int w, h, bpp, ncolors, pitch, pal_bytes, mask_bytes;
    fi_u32 off_bits, img_bytes, file_size;
    int y;
    (void)page;
    (void)flags;
    (void)data;

    if (dib == NULL || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    bpp = freeimg_get_bpp(dib);
    if (!fi_bmp_supports_bpp((int)bpp)) return 0;

    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    pitch = freeimg_get_pitch(dib);
    ncolors = (bpp <= 8U) ? freeimg_get_colors_used(dib) : 0U;
    pal_bytes = ncolors * 4U;
    mask_bytes = (bpp == 16U && freeimg_get_green_mask(dib) == FREEIMG_16_565_GREEN_MASK) ? 12U : 0U;
    off_bits  = 14UL + 40UL + pal_bytes + mask_bytes;
    img_bytes = (fi_u32)pitch * (fi_u32)h;
    file_size = off_bits + img_bytes;

    memset(fhdr, 0, sizeof(fhdr));
    fhdr[0] = 'B';
    fhdr[1] = 'M';
    fi_write_le32(fhdr + 2, file_size);
    fi_write_le32(fhdr + 10, off_bits);
    if (io->write_proc(fhdr, 1U, 14U, handle) != 14U) return 0;

    memset(ihdr, 0, sizeof(ihdr));
    fi_write_le32(ihdr + 0,  40UL);
    fi_write_le32(ihdr + 4,  (fi_u32)w);
    fi_write_le32(ihdr + 8,  (fi_u32)h);
    fi_write_le16(ihdr + 12, 1U);
    fi_write_le16(ihdr + 14, (fi_u16)bpp);
    fi_write_le32(ihdr + 16, (mask_bytes > 0U) ? FI_BMP_BI_BITFIELDS : FI_BMP_BI_RGB);
    fi_write_le32(ihdr + 20, img_bytes);
    fi_write_le32(ihdr + 24, (fi_u32)freeimg_get_dots_per_meter_x(dib));
    fi_write_le32(ihdr + 28, (fi_u32)freeimg_get_dots_per_meter_y(dib));
    fi_write_le32(ihdr + 32, (fi_u32)ncolors);
    fi_write_le32(ihdr + 36, (fi_u32)ncolors);
    if (io->write_proc(ihdr, 1U, 40U, handle) != 40U) return 0;

    if (mask_bytes > 0U) {
        fi_u8 masks[12];
        fi_write_le32(masks + 0, (fi_u32)freeimg_get_red_mask(dib));
        fi_write_le32(masks + 4, (fi_u32)freeimg_get_green_mask(dib));
        fi_write_le32(masks + 8, (fi_u32)freeimg_get_blue_mask(dib));
        if (io->write_proc(masks, 1U, 12U, handle) != 12U) return 0;
    }

    if (ncolors > 0U) {
        const freeimg_rgbquad *pal = freeimg_get_palette(dib);
        unsigned int i;
        for (i = 0; i < ncolors; i++) {
            fi_u8 bgra[4];
            bgra[0] = pal[i].blue; bgra[1] = pal[i].green; bgra[2] = pal[i].red; bgra[3] = 0U;
            if (io->write_proc(bgra, 1U, 4U, handle) != 4U) return 0;
        }
    }

    for (y = 0; y < (int)h; y++) {
        const fi_u8 *row = freeimg_get_scanline(dib, y);
        if (io->write_proc(row, 1U, pitch, handle) != pitch) return 0;
    }
    return 1;
}

void fi_init_bmp(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc                = fi_bmp_format;
    plugin->description_proc           = fi_bmp_desc;
    plugin->extension_proc             = fi_bmp_ext;
    plugin->mime_proc                  = fi_bmp_mime;
    plugin->validate_proc              = fi_bmp_validate;
    plugin->load_proc                  = fi_bmp_load;
    plugin->save_proc                  = fi_bmp_save;
    plugin->supports_export_bpp_proc   = fi_bmp_supports_bpp;
    plugin->supports_export_type_proc  = fi_bmp_supports_type;
    plugin->supports_no_pixels_proc    = fi_bmp_supports_nopix;
}
