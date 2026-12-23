/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file fi_dds.c
 * @brief DirectDraw Surface (DDS) loader supporting uncompressed RGB/RGBA
 *        and S3TC DXT1 / DXT3 / DXT5 block decompression.
 */

#include "../freeimg_plugin.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_alloc.h"
#include "../core/fi_sbuf.h"
#include <string.h>

static const char *fi_dds_format(void) { return "DDS"; }
static const char *fi_dds_desc(void)   { return "DirectX Surface"; }
static const char *fi_dds_ext(void)    { return "dds"; }
static const char *fi_dds_mime(void)   { return "image/vnd-ms.dds"; }

static int fi_dds_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 s[4];
    if (io->read_proc(s, 1U, 4U, handle) != 4U) return 0;
    return (memcmp(s, "DDS ", 4) == 0);
}

static void fi_dxt_decode_rgb565(fi_u16 c, fi_u8 rgb[4])
{
    rgb[0] = (fi_u8)((((c >> 11) & 31U) * 255U + 15U) / 31U);
    rgb[1] = (fi_u8)((((c >> 5)  & 63U) * 255U + 31U) / 63U);
    rgb[2] = (fi_u8)((( c        & 31U) * 255U + 15U) / 31U);
    rgb[3] = 255U;
}

static void fi_dxt_decode_color_block(const fi_u8 blk[8], int is_dxt1, fi_u8 rgba[16][4])
{
    fi_u16 c0 = fi_read_le16(blk);
    fi_u16 c1 = fi_read_le16(blk + 2);
    fi_u32 bits = fi_read_le32(blk + 4);
    fi_u8 pal[4][4];
    int i;

    fi_dxt_decode_rgb565(c0, pal[0]);
    fi_dxt_decode_rgb565(c1, pal[1]);
    if (!is_dxt1 || c0 > c1) {
        pal[2][0] = (fi_u8)((2U * pal[0][0] + pal[1][0] + 1U) / 3U);
        pal[2][1] = (fi_u8)((2U * pal[0][1] + pal[1][1] + 1U) / 3U);
        pal[2][2] = (fi_u8)((2U * pal[0][2] + pal[1][2] + 1U) / 3U);
        pal[2][3] = 255U;
        pal[3][0] = (fi_u8)((pal[0][0] + 2U * pal[1][0] + 1U) / 3U);
        pal[3][1] = (fi_u8)((pal[0][1] + 2U * pal[1][1] + 1U) / 3U);
        pal[3][2] = (fi_u8)((pal[0][2] + 2U * pal[1][2] + 1U) / 3U);
        pal[3][3] = 255U;
    } else {
        pal[2][0] = (fi_u8)((pal[0][0] + pal[1][0]) / 2U);
        pal[2][1] = (fi_u8)((pal[0][1] + pal[1][1]) / 2U);
        pal[2][2] = (fi_u8)((pal[0][2] + pal[1][2]) / 2U);
        pal[2][3] = 255U;
        pal[3][0] = pal[3][1] = pal[3][2] = pal[3][3] = 0U;
    }

    for (i = 0; i < 16; i++) {
        unsigned int idx = (bits >> (i * 2)) & 3U;
        rgba[i][0] = pal[idx][0];
        rgba[i][1] = pal[idx][1];
        rgba[i][2] = pal[idx][2];
        rgba[i][3] = pal[idx][3];
    }
}

static freeimg_bitmap *fi_dds_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    fi_u8 hdr[128];
    fi_u32 h, w, pf_flags, bpp;
    char fourcc[4];
    freeimg_bitmap *dib;
    (void)page; (void)flags; (void)data;

    if (io->read_proc(hdr, 1U, 128U, handle) != 128U || memcmp(hdr, "DDS ", 4) != 0) return NULL;
    h        = fi_read_le32(hdr + 12);
    w        = fi_read_le32(hdr + 16);
    pf_flags = fi_read_le32(hdr + 80);
    memcpy(fourcc, hdr + 84, 4);
    bpp      = fi_read_le32(hdr + 88);
    if (w == 0U || h == 0U || w > 32768U || h > 32768U) return NULL;

    dib = freeimg_allocate((int)w, (int)h, 32, 0, 0, 0);
    if (dib == NULL) return NULL;

    if ((pf_flags & 0x04UL) != 0UL) {
        /* FourCC compressed: DXT1 / DXT3 / DXT5 */
        int is_dxt1 = (memcmp(fourcc, "DXT1", 4) == 0);
        int is_dxt3 = (memcmp(fourcc, "DXT3", 4) == 0);
        int is_dxt5 = (memcmp(fourcc, "DXT5", 4) == 0);
        unsigned int bx, by, bw = (w + 3U) / 4U, bh = (h + 3U) / 4U;

        if (!is_dxt1 && !is_dxt3 && !is_dxt5) {
            freeimg_unload(dib);
            return NULL;
        }

        for (by = 0; by < bh; by++) {
            for (bx = 0; bx < bw; bx++) {
                fi_u8 blk[16];
                fi_u8 rgba[16][4];
                unsigned int py, px;

                if (is_dxt1) {
                    if (io->read_proc(blk, 1U, 8U, handle) != 8U) break;
                    fi_dxt_decode_color_block(blk, 1, rgba);
                } else {
                    if (io->read_proc(blk, 1U, 16U, handle) != 16U) break;
                    fi_dxt_decode_color_block(blk + 8, 0, rgba);
                    if (is_dxt3) {
                        int i;
                        for (i = 0; i < 16; i++) {
                            fi_u8 a4 = (i & 1) ? (fi_u8)(blk[i >> 1] >> 4) : (fi_u8)(blk[i >> 1] & 0x0FU);
                            rgba[i][3] = (fi_u8)((a4 << 4) | a4);
                        }
                    } else {
                        fi_u8 a[8];
                        fi_u64 abits;
                        int i;
                        a[0] = blk[0]; a[1] = blk[1];
                        if (a[0] > a[1]) {
                            for (i = 1; i <= 6; i++) a[i + 1] = (fi_u8)(((7 - i) * a[0] + i * a[1] + 3) / 7);
                        } else {
                            for (i = 1; i <= 4; i++) a[i + 1] = (fi_u8)(((5 - i) * a[0] + i * a[1] + 2) / 5);
                            a[6] = 0U; a[7] = 255U;
                        }
                        abits = (fi_u64)blk[2] | ((fi_u64)blk[3] << 8) | ((fi_u64)blk[4] << 16) |
                                ((fi_u64)blk[5] << 24) | (((fi_u64)blk[6] << 16) << 16) | (((fi_u64)blk[7] << 20) << 20);
                        for (i = 0; i < 16; i++) {
                            rgba[i][3] = a[(unsigned int)((abits >> (i * 3)) & 7U)];
                        }
                    }
                }

                for (py = 0; py < 4U; py++) {
                    unsigned int dy = by * 4U + py;
                    if (dy >= h) continue;
                    {
                        fi_u8 *row = freeimg_get_scanline(dib, (int)(h - 1U - dy));
                        for (px = 0; px < 4U; px++) {
                            unsigned int dx = bx * 4U + px;
                            if (dx < w) {
                                fi_u8 *d = row + (size_t)dx * 4;
                                unsigned int k = py * 4U + px;
                                d[FREEIMG_RGBA_RED]   = rgba[k][0];
                                d[FREEIMG_RGBA_GREEN] = rgba[k][1];
                                d[FREEIMG_RGBA_BLUE]  = rgba[k][2];
                                d[FREEIMG_RGBA_ALPHA] = rgba[k][3];
                            }
                        }
                    }
                }
            }
        }
    } else if ((bpp == 24U || bpp == 32U)) {
        unsigned int y, x, step = bpp / 8U;
        fi_u8 *tmp = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)w * step);
        if (tmp == NULL) { freeimg_unload(dib); return NULL; }
        for (y = 0; y < h; y++) {
            fi_u8 *row = freeimg_get_scanline(dib, (int)(h - 1U - y));
            if (io->read_proc(tmp, 1U, w * step, handle) != w * step) break;
            for (x = 0; x < w; x++) {
                row[x * 4 + FREEIMG_RGBA_BLUE]  = tmp[x * step + 0];
                row[x * 4 + FREEIMG_RGBA_GREEN] = tmp[x * step + 1];
                row[x * 4 + FREEIMG_RGBA_RED]   = tmp[x * step + 2];
                row[x * 4 + FREEIMG_RGBA_ALPHA] = (step == 4U) ? tmp[x * step + 3] : 255U;
            }
        }
        g_freeimg_alloc.free_fn(tmp);
    } else {
        freeimg_unload(dib);
        return NULL;
    }

    freeimg_set_transparent(dib, 1);
    return dib;
}

void fi_init_dds(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc      = fi_dds_format;
    plugin->description_proc = fi_dds_desc;
    plugin->extension_proc   = fi_dds_ext;
    plugin->mime_proc        = fi_dds_mime;
    plugin->validate_proc    = fi_dds_validate;
    plugin->load_proc        = fi_dds_load;
}
