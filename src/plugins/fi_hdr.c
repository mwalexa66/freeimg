/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file fi_hdr.c
 * @brief Radiance RGBE High Dynamic Range (HDR) read & write plugin.
 */

#include "../freeimg_plugin.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_alloc.h"
#include "../freeimg_log.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char *fi_hdr_format(void) { return "HDR"; }
static const char *fi_hdr_desc(void)   { return "High Dynamic Range Image"; }
static const char *fi_hdr_ext(void)    { return "hdr"; }
static const char *fi_hdr_mime(void)   { return "image/vnd.radiance"; }
static int fi_hdr_supports_type(freeimg_type t) { return (t == FREEIMG_TYPE_RGBF); }

static int fi_hdr_validate(const freeimg_io *io, freeimg_handle handle)
{
    char sig[10];
    if (io->read_proc(sig, 1U, 10U, handle) != 10U) return 0;
    return (memcmp(sig, "#?RADIANCE", 10) == 0 || memcmp(sig, "#?RGBE", 6) == 0);
}

static int fi_hdr_readline(const freeimg_io *io, freeimg_handle handle, char *buf, size_t cap)
{
    size_t n = 0;
    char ch = 0;
    while (io->read_proc(&ch, 1U, 1U, handle) == 1U) {
        if (ch == '\n') break;
        if (ch != '\r' && n + 1 < cap) buf[n++] = ch;
    }
    buf[n] = '\0';
    return (n > 0 || ch == '\n') ? 1 : 0;
}

static void fi_rgbe_to_float(const fi_u8 rgbe[4], freeimg_rgbf *out)
{
    if (rgbe[3] != 0U) {
        float f = (float)ldexp(1.0, (int)rgbe[3] - (128 + 8));
        out->red   = ((float)rgbe[0] + 0.5f) * f;
        out->green = ((float)rgbe[1] + 0.5f) * f;
        out->blue  = ((float)rgbe[2] + 0.5f) * f;
    } else {
        out->red = out->green = out->blue = 0.0f;
    }
}

static void fi_float_to_rgbe(const freeimg_rgbf *in, fi_u8 rgbe[4])
{
    float v = in->red;
    if (in->green > v) v = in->green;
    if (in->blue  > v) v = in->blue;
    if (v < 1e-32f) {
        rgbe[0] = rgbe[1] = rgbe[2] = rgbe[3] = 0U;
    } else {
        int e = 0;
        float m = (float)(frexp((double)v, &e) * 256.0 / (double)v);
        rgbe[0] = (fi_u8)(in->red   * m);
        rgbe[1] = (fi_u8)(in->green * m);
        rgbe[2] = (fi_u8)(in->blue  * m);
        rgbe[3] = (fi_u8)(e + 128);
    }
}

static freeimg_bitmap *fi_hdr_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    char line[256];
    int w = 0, h = 0, y, x;
    freeimg_bitmap *dib;
    fi_u8 *scan;
    (void)page; (void)flags; (void)data;

    if (!fi_hdr_readline(io, handle, line, sizeof(line)) ||
        (strncmp(line, "#?RADIANCE", 10) != 0 && strncmp(line, "#?RGBE", 6) != 0)) {
        return NULL;
    }

    /* Skip header key=value lines until blank line */
    while (fi_hdr_readline(io, handle, line, sizeof(line))) {
        if (line[0] == '\0') break;
    }
    /* Resolution line: -Y <height> +X <width> */
    if (!fi_hdr_readline(io, handle, line, sizeof(line))) return NULL;
    {
        const char *py = strstr(line, "-Y ");
        const char *px = strstr(line, "+X ");
        if (py == NULL || px == NULL) return NULL;
        h = atoi(py + 3);
        w = atoi(px + 3);
    }
    if (w <= 0 || h <= 0) return NULL;

    dib = freeimg_allocate_t(FREEIMG_TYPE_RGBF, w, h, 96, 0, 0, 0);
    if (dib == NULL) return NULL;

    scan = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)w * 4);
    if (scan == NULL) { freeimg_unload(dib); return NULL; }

    for (y = 0; y < h; y++) {
        fi_u8 hdr4[4];
        freeimg_rgbf *dst = (freeimg_rgbf *)freeimg_get_scanline(dib, h - 1 - y);
        if (io->read_proc(hdr4, 1U, 4U, handle) != 4U) break;
        if (w >= 8 && w <= 32767 && hdr4[0] == 2U && hdr4[1] == 2U &&
            ((int)hdr4[2] << 8 | (int)hdr4[3]) == w) {
            /* New-style adaptive RLE per channel */
            int ch;
            for (ch = 0; ch < 4; ch++) {
                int ptr = 0;
                while (ptr < w) {
                    fi_u8 code = 0;
                    if (io->read_proc(&code, 1U, 1U, handle) != 1U) break;
                    if (code > 128U) {
                        int cnt = (int)code - 128;
                        fi_u8 val = 0;
                        io->read_proc(&val, 1U, 1U, handle);
                        while (cnt-- > 0 && ptr < w) scan[ptr++ * 4 + ch] = val;
                    } else {
                        int cnt = (int)code;
                        while (cnt-- > 0 && ptr < w) {
                            fi_u8 val = 0;
                            io->read_proc(&val, 1U, 1U, handle);
                            scan[ptr++ * 4 + ch] = val;
                        }
                    }
                }
            }
        } else {
            memcpy(scan, hdr4, 4);
            if (w > 1) io->read_proc(scan + 4, 4U, (unsigned int)(w - 1), handle);
        }
        for (x = 0; x < w; x++) {
            fi_rgbe_to_float(scan + (size_t)x * 4, &dst[x]);
        }
    }

    g_freeimg_alloc.free_fn(scan);
    return dib;
}

static int fi_hdr_save(const freeimg_io *io, freeimg_bitmap *dib,
                       freeimg_handle handle, int page, int flags, void *data)
{
    unsigned int w, h, y, x;
    char hdr[128];
    size_t hlen;
    fi_u8 *row;
    (void)page; (void)flags; (void)data;

    if (dib == NULL || !freeimg_has_pixels(dib) || freeimg_get_image_type(dib) != FREEIMG_TYPE_RGBF) return 0;
    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);

    hlen = freeimg_snprintf(hdr, sizeof(hdr),
                            "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y %u +X %u\n", h, w);
    if (io->write_proc(hdr, 1U, (unsigned int)hlen, handle) != (unsigned int)hlen) return 0;

    row = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)w * 4);
    if (row == NULL) return 0;

    for (y = 0; y < h; y++) {
        const freeimg_rgbf *src = (const freeimg_rgbf *)freeimg_get_scanline(dib, (int)(h - 1U - y));
        for (x = 0; x < w; x++) {
            fi_float_to_rgbe(&src[x], row + (size_t)x * 4);
        }
        if (io->write_proc(row, 4U, w, handle) != w) {
            g_freeimg_alloc.free_fn(row);
            return 0;
        }
    }
    g_freeimg_alloc.free_fn(row);
    return 1;
}

void fi_init_hdr(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc               = fi_hdr_format;
    plugin->description_proc          = fi_hdr_desc;
    plugin->extension_proc            = fi_hdr_ext;
    plugin->mime_proc                 = fi_hdr_mime;
    plugin->validate_proc             = fi_hdr_validate;
    plugin->load_proc                 = fi_hdr_load;
    plugin->save_proc                 = fi_hdr_save;
    plugin->supports_export_type_proc = fi_hdr_supports_type;
}
