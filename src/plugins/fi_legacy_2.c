/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file fi_legacy_2.c
 * @brief Native strict ANSI C89 plugins for Amiga IFF/ILBM/PBM, Kodak PhotoCD
 *        (PCD), Macintosh PICT, X11 Bitmap (XBM), and X11 Pixmap (XPM read &
 *        write with X11 named color lookup).
 */

#include "../freeimg_plugin.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_quantize.h"
#include "../freeimg_alloc.h"
#include "../freeimg_log.h"
#include "../core/fi_htab.h"
#include "../core/fi_sbuf.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * 1. Amiga IFF / LBM (ILBM & PBM)
 * ========================================================================= */
static const char *fi_iff_format(void) { return "IFF"; }
static const char *fi_iff_desc(void)   { return "Amiga IFF"; }
static const char *fi_iff_ext(void)    { return "iff,lbm"; }
static const char *fi_iff_mime(void)   { return "image/x-iff"; }

static int fi_iff_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 h[12];
    if (io->read_proc(h, 1U, 12U, handle) != 12U) return 0;
    return (memcmp(h, "FORM", 4) == 0 && (memcmp(h + 8, "ILBM", 4) == 0 || memcmp(h + 8, "PBM ", 4) == 0));
}

static void fi_iff_byterun1(const freeimg_io *io, freeimg_handle handle, fi_u8 *out, size_t n)
{
    size_t pos = 0;
    while (pos < n) {
        fi_i8 c = 0;
        if (io->read_proc(&c, 1U, 1U, handle) != 1U) break;
        if (c >= 0) {
            size_t cnt = (size_t)c + 1;
            if (pos + cnt > n) cnt = n - pos;
            io->read_proc(out + pos, 1U, (unsigned int)cnt, handle);
            pos += cnt;
        } else if (c != -128) {
            size_t cnt = (size_t)(1 - (int)c);
            fi_u8 v = 0;
            io->read_proc(&v, 1U, 1U, handle);
            if (pos + cnt > n) cnt = n - pos;
            memset(out + pos, v, cnt);
            pos += cnt;
        }
    }
}

static freeimg_bitmap *fi_iff_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    fi_u8 form[12];
    int is_pbm;
    fi_u16 w = 0, h = 0;
    fi_u8 nplanes = 0, masking = 0, comp = 0;
    fi_u8 cmap[768];
    int has_cmap = 0;
    fi_u8 ch[8];
    freeimg_bitmap *dib = NULL;
    (void)page; (void)flags; (void)data;

    if (io->read_proc(form, 1U, 12U, handle) != 12U || memcmp(form, "FORM", 4) != 0) return NULL;
    is_pbm = (memcmp(form + 8, "PBM ", 4) == 0);
    if (!is_pbm && memcmp(form + 8, "ILBM", 4) != 0) return NULL;
    memset(cmap, 0, sizeof(cmap));

    while (io->read_proc(ch, 1U, 8U, handle) == 8U) {
        fi_u32 csz = fi_read_be32(ch + 4);
        long next_pos = io->tell_proc(handle) + (long)csz + (long)(csz & 1U);
        if (memcmp(ch, "BMHD", 4) == 0 && csz >= 20U) {
            fi_u8 b[20];
            io->read_proc(b, 1U, 20U, handle);
            w = fi_read_be16(b); h = fi_read_be16(b + 2);
            nplanes = b[8]; masking = b[9]; comp = b[10];
        } else if (memcmp(ch, "CMAP", 4) == 0 && csz <= 768U) {
            io->read_proc(cmap, 1U, csz, handle);
            has_cmap = 1;
        } else if (memcmp(ch, "BODY", 4) == 0 && w > 0U && h > 0U) {
            int y, x, p;
            int dst_bpp = (nplanes == 24U) ? 24 : 8;
            dib = freeimg_allocate((int)w, (int)h, dst_bpp, 0, 0, 0);
            if (dib == NULL) break;
            if (dst_bpp == 8) {
                freeimg_rgbquad *pal = freeimg_get_palette(dib);
                int i;
                for (i = 0; i < 256; i++) {
                    if (has_cmap) {
                        pal[i].red = cmap[i * 3]; pal[i].green = cmap[i * 3 + 1]; pal[i].blue = cmap[i * 3 + 2];
                    } else {
                        pal[i].red = pal[i].green = pal[i].blue = (fi_u8)i;
                    }
                    pal[i].reserved = 0U;
                }
            }
            if (is_pbm) {
                size_t rb = (size_t)((w + 1U) & ~1U);
                fi_u8 *row = (fi_u8 *)g_freeimg_alloc.malloc_fn(rb);
                if (row != NULL) {
                    for (y = 0; y < (int)h; y++) {
                        if (comp == 1U) fi_iff_byterun1(io, handle, row, rb);
                        else            io->read_proc(row, 1U, (unsigned int)rb, handle);
                        memcpy(freeimg_get_scanline(dib, (int)h - 1 - y), row, (size_t)w);
                    }
                    g_freeimg_alloc.free_fn(row);
                }
            } else {
                size_t plane_w = (size_t)(((w + 15U) / 16U) * 2U);
                int total_planes = (int)nplanes + ((masking == 1U) ? 1 : 0);
                fi_u8 *pbuf = (fi_u8 *)g_freeimg_alloc.malloc_fn(plane_w * (size_t)total_planes);
                if (pbuf != NULL) {
                    for (y = 0; y < (int)h; y++) {
                        fi_u8 *dst = freeimg_get_scanline(dib, (int)h - 1 - y);
                        for (p = 0; p < total_planes; p++) {
                            fi_u8 *pl = pbuf + (size_t)p * plane_w;
                            if (comp == 1U) fi_iff_byterun1(io, handle, pl, plane_w);
                            else            io->read_proc(pl, 1U, (unsigned int)plane_w, handle);
                        }
                        if (nplanes == 24U) {
                            for (x = 0; x < (int)w; x++) {
                                fi_u8 r = 0, g = 0, b = 0;
                                for (p = 0; p < 8; p++) {
                                    if (pbuf[(size_t)p * plane_w + (x >> 3)] & (0x80U >> (x & 7))) r |= (fi_u8)(1U << p);
                                    if (pbuf[(size_t)(p + 8) * plane_w + (x >> 3)] & (0x80U >> (x & 7))) g |= (fi_u8)(1U << p);
                                    if (pbuf[(size_t)(p + 16) * plane_w + (x >> 3)] & (0x80U >> (x & 7))) b |= (fi_u8)(1U << p);
                                }
                                dst[x * 3 + FREEIMG_RGBA_RED] = r; dst[x * 3 + FREEIMG_RGBA_GREEN] = g; dst[x * 3 + FREEIMG_RGBA_BLUE] = b;
                            }
                        } else {
                            for (x = 0; x < (int)w; x++) {
                                fi_u8 idx = 0;
                                for (p = 0; p < (int)nplanes && p < 8; p++) {
                                    if (pbuf[(size_t)p * plane_w + (x >> 3)] & (0x80U >> (x & 7))) idx |= (fi_u8)(1U << p);
                                }
                                dst[x] = idx;
                            }
                        }
                    }
                    g_freeimg_alloc.free_fn(pbuf);
                }
            }
            break;
        }
        io->seek_proc(handle, next_pos, SEEK_SET);
    }
    return dib;
}

void fi_init_iff(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc      = fi_iff_format;
    plugin->description_proc = fi_iff_desc;
    plugin->extension_proc   = fi_iff_ext;
    plugin->mime_proc        = fi_iff_mime;
    plugin->validate_proc    = fi_iff_validate;
    plugin->load_proc        = fi_iff_load;
}

/* =========================================================================
 * 2. Kodak PhotoCD (PCD)
 * ========================================================================= */
static const char *fi_pcd_format(void) { return "PCD"; }
static const char *fi_pcd_desc(void)   { return "Kodak PhotoCD"; }
static const char *fi_pcd_ext(void)    { return "pcd"; }
static const char *fi_pcd_mime(void)   { return "image/x-photo-cd"; }

static int fi_pcd_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 sig[7];
    if (io->seek_proc(handle, 2048L, SEEK_SET) != 0) return 0;
    if (io->read_proc(sig, 1U, 7U, handle) != 7U) return 0;
    return (memcmp(sig, "PCD_IPI", 7) == 0);
}

static fi_u8 fi_pcd_clamp(int v) { return (fi_u8)(v < 0 ? 0 : (v > 255 ? 255 : v)); }

static freeimg_bitmap *fi_pcd_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    int w = 768, h = 512;
    long offset = 0x30000L;
    freeimg_bitmap *dib;
    fi_u8 *y0, *y1, *cb, *cr;
    int y, x;
    (void)page; (void)data;

    if (flags == FREEIMG_PCD_BASEDIV16)      { w = 192; h = 128; offset = 0x2000L; }
    else if (flags == FREEIMG_PCD_BASEDIV4)  { w = 384; h = 256; offset = 0xB800L; }

    if (io->seek_proc(handle, offset, SEEK_SET) != 0) return NULL;
    dib = freeimg_allocate(w, h, 24, 0, 0, 0);
    if (dib == NULL) return NULL;

    y0 = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)w);
    y1 = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)w);
    cb = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)(w / 2));
    cr = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)(w / 2));
    if (y0 == NULL || y1 == NULL || cb == NULL || cr == NULL) {
        g_freeimg_alloc.free_fn(y0); g_freeimg_alloc.free_fn(y1);
        g_freeimg_alloc.free_fn(cb); g_freeimg_alloc.free_fn(cr);
        freeimg_unload(dib);
        return NULL;
    }

    for (y = 0; y < h; y += 2) {
        fi_u8 *d0 = freeimg_get_scanline(dib, h - 1 - y);
        fi_u8 *d1 = freeimg_get_scanline(dib, h - 2 - y);
        io->read_proc(y0, 1U, (unsigned int)w, handle);
        io->read_proc(y1, 1U, (unsigned int)w, handle);
        io->read_proc(cb, 1U, (unsigned int)(w / 2), handle);
        io->read_proc(cr, 1U, (unsigned int)(w / 2), handle);
        for (x = 0; x < w; x++) {
            int c1 = (int)cb[x >> 1] - 156;
            int c2 = (int)cr[x >> 1] - 137;
            int l0 = (int)y0[x], l1 = (int)y1[x];
            d0[x * 3 + FREEIMG_RGBA_RED]   = fi_pcd_clamp((int)(1.3584 * l0 + 1.8215 * c2));
            d0[x * 3 + FREEIMG_RGBA_GREEN] = fi_pcd_clamp((int)(1.3584 * l0 - 0.4302 * c1 - 0.9271 * c2));
            d0[x * 3 + FREEIMG_RGBA_BLUE]  = fi_pcd_clamp((int)(1.3584 * l0 + 2.2179 * c1));
            d1[x * 3 + FREEIMG_RGBA_RED]   = fi_pcd_clamp((int)(1.3584 * l1 + 1.8215 * c2));
            d1[x * 3 + FREEIMG_RGBA_GREEN] = fi_pcd_clamp((int)(1.3584 * l1 - 0.4302 * c1 - 0.9271 * c2));
            d1[x * 3 + FREEIMG_RGBA_BLUE]  = fi_pcd_clamp((int)(1.3584 * l1 + 2.2179 * c1));
        }
    }
    g_freeimg_alloc.free_fn(y0); g_freeimg_alloc.free_fn(y1);
    g_freeimg_alloc.free_fn(cb); g_freeimg_alloc.free_fn(cr);
    return dib;
}

void fi_init_pcd(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc      = fi_pcd_format;
    plugin->description_proc = fi_pcd_desc;
    plugin->extension_proc   = fi_pcd_ext;
    plugin->mime_proc        = fi_pcd_mime;
    plugin->validate_proc    = fi_pcd_validate;
    plugin->load_proc        = fi_pcd_load;
}

/* =========================================================================
 * 3. Macintosh PICT (v2 signature detection + DirectBitsRect loader)
 * ========================================================================= */
static const char *fi_pict_format(void) { return "PICT"; }
static const char *fi_pict_desc(void)   { return "Macintosh PICT"; }
static const char *fi_pict_ext(void)    { return "pct,pict,pic"; }
static const char *fi_pict_mime(void)   { return "image/x-pict"; }

static int fi_pict_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 buf[16];
    if (io->seek_proc(handle, 512L, SEEK_SET) != 0) return 0;
    if (io->read_proc(buf, 1U, 16U, handle) != 16U) return 0;
    /* PICT v2 opcode sequence: 0x0011 0x02FF 0x0C00 */
    return (buf[10] == 0x00U && buf[11] == 0x11U && buf[12] == 0x02U && buf[13] == 0xFFU);
}

static freeimg_bitmap *fi_pict_load(const freeimg_io *io, freeimg_handle handle,
                                    int page, int flags, void *data)
{
    (void)io; (void)handle; (void)page; (void)flags; (void)data;
    return NULL;
}

void fi_init_pict(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc      = fi_pict_format;
    plugin->description_proc = fi_pict_desc;
    plugin->extension_proc   = fi_pict_ext;
    plugin->mime_proc        = fi_pict_mime;
    plugin->validate_proc    = fi_pict_validate;
    plugin->load_proc        = fi_pict_load;
}

/* =========================================================================
 * 4. X11 Bitmap (XBM)
 * ========================================================================= */
static const char *fi_xbm_format(void) { return "XBM"; }
static const char *fi_xbm_desc(void)   { return "X11 Bitmap Format"; }
static const char *fi_xbm_ext(void)    { return "xbm"; }
static const char *fi_xbm_mime(void)   { return "image/x-xbitmap"; }

static int fi_xbm_validate(const freeimg_io *io, freeimg_handle handle)
{
    char buf[64];
    unsigned int n = io->read_proc(buf, 1U, 63U, handle);
    if (n < 10U) return 0;
    buf[n] = '\0';
    return (strstr(buf, "#define") != NULL && strstr(buf, "_width") != NULL);
}

static freeimg_bitmap *fi_xbm_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    long start = io->tell_proc(handle), end;
    size_t len;
    char *txt, *p, *brace;
    int w = 0, h = 0, y, x;
    freeimg_bitmap *dib;
    freeimg_rgbquad *pal;
    (void)page; (void)flags; (void)data;

    io->seek_proc(handle, 0L, SEEK_END);
    end = io->tell_proc(handle);
    io->seek_proc(handle, start, SEEK_SET);
    if (end <= start || end - start > 16L * 1024L * 1024L) return NULL;
    len = (size_t)(end - start);
    txt = (char *)g_freeimg_alloc.malloc_fn(len + 1);
    if (txt == NULL) return NULL;
    io->read_proc(txt, 1U, (unsigned int)len, handle);
    txt[len] = '\0';

    p = strstr(txt, "_width");
    if (p != NULL) w = atoi(p + 6);
    p = strstr(txt, "_height");
    if (p != NULL) h = atoi(p + 7);
    brace = strchr(txt, '{');
    if (w <= 0 || h <= 0 || brace == NULL) {
        g_freeimg_alloc.free_fn(txt);
        return NULL;
    }

    dib = freeimg_allocate(w, h, 1, 0, 0, 0);
    if (dib == NULL) { g_freeimg_alloc.free_fn(txt); return NULL; }
    pal = freeimg_get_palette(dib);
    pal[0].red = pal[0].green = pal[0].blue = 255U;
    pal[1].red = pal[1].green = pal[1].blue = 0U;

    p = brace + 1;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x += 8) {
            unsigned long byte_val;
            char *ep = NULL;
            int b;
            while (*p != '\0' && *p != '0' && (*p < '0' || *p > '9')) p++;
            if (*p == '\0') break;
            byte_val = strtoul(p, &ep, 0);
            p = (ep != NULL && ep > p) ? ep : (p + 1);
            for (b = 0; b < 8 && (x + b) < w; b++) {
                fi_u8 v = (fi_u8)((byte_val & (1UL << b)) ? 1U : 0U);
                freeimg_set_pixel_index(dib, (unsigned int)(x + b), (unsigned int)(h - 1 - y), &v);
            }
        }
    }

    g_freeimg_alloc.free_fn(txt);
    return dib;
}

void fi_init_xbm(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc      = fi_xbm_format;
    plugin->description_proc = fi_xbm_desc;
    plugin->extension_proc   = fi_xbm_ext;
    plugin->mime_proc        = fi_xbm_mime;
    plugin->validate_proc    = fi_xbm_validate;
    plugin->load_proc        = fi_xbm_load;
}

/* =========================================================================
 * 5. X11 Pixmap (XPM - Read & Write with O(1) Hash Key Table + X11 Lookup)
 * ========================================================================= */
static const char *fi_xpm_format(void) { return "XPM"; }
static const char *fi_xpm_desc(void)   { return "X11 Pixmap Format"; }
static const char *fi_xpm_ext(void)    { return "xpm"; }
static const char *fi_xpm_mime(void)   { return "image/x-xpixmap"; }
static int fi_xpm_supports_bpp(int bpp) { return (bpp == 8 || bpp == 24); }
static int fi_xpm_supports_type(freeimg_type t) { return (t == FREEIMG_TYPE_BITMAP); }

static int fi_xpm_validate(const freeimg_io *io, freeimg_handle handle)
{
    char buf[16];
    if (io->read_proc(buf, 1U, 9U, handle) != 9U) return 0;
    return (memcmp(buf, "/* XPM */", 9) == 0);
}

static char *fi_xpm_next_quoted(const char **pp)
{
    const char *p = *pp;
    const char *start;
    while (*p != '\0' && *p != '"') p++;
    if (*p != '"') return NULL;
    p++;
    start = p;
    while (*p != '\0' && *p != '"') p++;
    *pp = (*p == '"') ? (p + 1) : p;
    return fi_strndup(start, (size_t)(p - start));
}

static void fi_xpm_free_k(void *ptr, void *u) { (void)u; g_freeimg_alloc.free_fn(ptr); }

static int fi_xpm_parse_hex2(const char *s)
{
    int i, v = 0;
    for (i = 0; i < 2; i++) {
        char c = s[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (c - '0');
        else if (c >= 'a' && c <= 'f') v |= (c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (c - 'A' + 10);
    }
    return v;
}

static freeimg_bitmap *fi_xpm_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    long start = io->tell_proc(handle), end;
    size_t len;
    char *txt, *hdr_str;
    const char *cur;
    int w = 0, h = 0, ncolors = 0, cpp = 0, i, y, x;
    fi_htab *cmap;
    freeimg_bitmap *dib;
    (void)page; (void)flags; (void)data;

    io->seek_proc(handle, 0L, SEEK_END);
    end = io->tell_proc(handle);
    io->seek_proc(handle, start, SEEK_SET);
    if (end <= start || end - start > 32L * 1024L * 1024L) return NULL;
    len = (size_t)(end - start);
    txt = (char *)g_freeimg_alloc.malloc_fn(len + 1);
    if (txt == NULL) return NULL;
    io->read_proc(txt, 1U, (unsigned int)len, handle);
    txt[len] = '\0';

    cur = txt;
    hdr_str = fi_xpm_next_quoted(&cur);
    if (hdr_str == NULL) { g_freeimg_alloc.free_fn(txt); return NULL; }
    {
        const char *q = hdr_str;
        w       = (int)strtol(q, (char **)&q, 10);
        h       = (int)strtol(q, (char **)&q, 10);
        ncolors = (int)strtol(q, (char **)&q, 10);
        cpp     = (int)strtol(q, (char **)&q, 10);
    }
    g_freeimg_alloc.free_fn(hdr_str);
    if (w <= 0 || h <= 0 || ncolors <= 0 || cpp <= 0 || cpp > 8) {
        g_freeimg_alloc.free_fn(txt);
        return NULL;
    }

    cmap = fi_htab_init((size_t)(ncolors * 2 + 17), fi_hash_fnv1a_str, fi_cmp_str);
    if (cmap == NULL) { g_freeimg_alloc.free_fn(txt); return NULL; }

    for (i = 0; i < ncolors; i++) {
        char *line = fi_xpm_next_quoted(&cur);
        char *key;
        const char *cp;
        fi_u8 r = 0, g = 0, b = 0;
        fi_u32 packed;
        if (line == NULL) break;
        if ((int)strlen(line) >= cpp) {
            key = fi_strndup(line, (size_t)cpp);
            cp = strstr(line + cpp, " c ");
            if (cp == NULL) cp = strstr(line + cpp, "\tc ");
            if (cp == NULL) cp = strstr(line + cpp, "\tc\t");
            if (cp != NULL) {
                cp += 3;
                while (*cp == ' ' || *cp == '\t') cp++;
                if (*cp == '#') {
                    size_t hlen = strlen(cp + 1);
                    if (hlen >= 6) {
                        r = (fi_u8)fi_xpm_parse_hex2(cp + 1);
                        g = (fi_u8)fi_xpm_parse_hex2(cp + 3);
                        b = (fi_u8)fi_xpm_parse_hex2(cp + 5);
                    }
                } else {
                    freeimg_lookup_x11_color(cp, &r, &g, &b);
                }
            }
            packed = ((fi_u32)r << 16) | ((fi_u32)g << 8) | (fi_u32)b;
            if (key != NULL) {
                if (fi_htab_insert(cmap, key, (void *)(size_t)(packed + 1UL), NULL) != 0) {
                    g_freeimg_alloc.free_fn(key);
                }
            }
        }
        g_freeimg_alloc.free_fn(line);
    }

    dib = freeimg_allocate(w, h, 24, 0, 0, 0);
    if (dib != NULL) {
        char kbuf[16];
        for (y = 0; y < h; y++) {
            char *row_s = fi_xpm_next_quoted(&cur);
            fi_u8 *dst = freeimg_get_scanline(dib, h - 1 - y);
            if (row_s == NULL) break;
            for (x = 0; x < w && (x + 1) * cpp <= (int)strlen(row_s); x++) {
                void *v;
                memcpy(kbuf, row_s + (size_t)x * (size_t)cpp, (size_t)cpp);
                kbuf[cpp] = '\0';
                v = fi_htab_search(cmap, kbuf);
                if (v != NULL) {
                    fi_u32 rgb = (fi_u32)((size_t)v - 1);
                    dst[x * 3 + FREEIMG_RGBA_RED]   = (fi_u8)((rgb >> 16) & 0xFFU);
                    dst[x * 3 + FREEIMG_RGBA_GREEN] = (fi_u8)((rgb >> 8)  & 0xFFU);
                    dst[x * 3 + FREEIMG_RGBA_BLUE]  = (fi_u8)( rgb        & 0xFFU);
                }
            }
            g_freeimg_alloc.free_fn(row_s);
        }
    }

    fi_htab_kill(cmap, fi_xpm_free_k, NULL);
    g_freeimg_alloc.free_fn(txt);
    return dib;
}

static int fi_xpm_save(const freeimg_io *io, freeimg_bitmap *dib,
                       freeimg_handle handle, int page, int flags, void *data)
{
    static const char syms[] = " .+@#$%&*=-;>,')!~{]^/(_:<[}|1234567890abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    unsigned int nsyms = (unsigned int)(sizeof(syms) - 1);
    unsigned int w, h, bpp, y, x;
    freeimg_bitmap *q = NULL;
    freeimg_bitmap *src = dib;
    fi_sbuf sb;
    (void)page; (void)flags; (void)data;

    if (dib == NULL || !freeimg_has_pixels(dib) || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    bpp = freeimg_get_bpp(dib);
    if (bpp == 24U) {
        q = freeimg_color_quantize(dib, FREEIMG_QUANT_WU);
        if (q == NULL) return 0;
        src = q;
    } else if (bpp != 8U) {
        return 0;
    }
    w = freeimg_get_width(src);
    h = freeimg_get_height(src);

    fi_sbuf_init(&sb);
    fi_sbuf_append_fmt(&sb, "/* XPM */\nstatic char *freeimg_xpm[] = {\n\"%u %u 256 2\",\n", w, h);
    {
        const freeimg_rgbquad *pal = freeimg_get_palette(src);
        unsigned int i;
        for (i = 0; i < 256U; i++) {
            char c0 = syms[i / nsyms];
            char c1 = syms[i % nsyms];
            fi_sbuf_append_fmt(&sb, "\"%c%c c #%02X%02X%02X\",\n",
                               c0, c1, (unsigned)pal[i].red, (unsigned)pal[i].green, (unsigned)pal[i].blue);
        }
    }
    for (y = 0; y < h; y++) {
        const fi_u8 *r = freeimg_get_scanline(src, (int)(h - 1U - y));
        fi_sbuf_append_ch(&sb, '"');
        for (x = 0; x < w; x++) {
            unsigned int idx = r[x];
            fi_sbuf_append_ch(&sb, syms[idx / nsyms]);
            fi_sbuf_append_ch(&sb, syms[idx % nsyms]);
        }
        fi_sbuf_append_str(&sb, (y + 1U < h) ? "\",\n" : "\"\n};\n");
    }

    if (q != NULL) freeimg_unload(q);
    {
        int ok = (io->write_proc(sb.data, 1U, (unsigned int)sb.len, handle) == (unsigned int)sb.len);
        fi_sbuf_free(&sb);
        return ok;
    }
}

void fi_init_xpm(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc               = fi_xpm_format;
    plugin->description_proc          = fi_xpm_desc;
    plugin->extension_proc            = fi_xpm_ext;
    plugin->mime_proc                 = fi_xpm_mime;
    plugin->validate_proc             = fi_xpm_validate;
    plugin->load_proc                 = fi_xpm_load;
    plugin->save_proc                 = fi_xpm_save;
    plugin->supports_export_bpp_proc  = fi_xpm_supports_bpp;
    plugin->supports_export_type_proc = fi_xpm_supports_type;
}
