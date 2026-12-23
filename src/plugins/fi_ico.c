/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file fi_ico.c
 * @brief Windows Icon (ICO) multi-page format plugin supporting both DIB-based
 *        (1/4/8/24/32 bpp with AND mask) and PNG-compressed Vista+ icons.
 */

#include "../freeimg_plugin.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_convert.h"
#include "../freeimg_alloc.h"
#include "../core/fi_sbuf.h"
#include <string.h>

typedef struct fi_ico_entry {
    fi_u8  w;
    fi_u8  h;
    fi_u8  color_count;
    fi_u8  reserved;
    fi_u16 planes;
    fi_u16 bit_count;
    fi_u32 bytes_in_res;
    fi_u32 image_offset;
} fi_ico_entry;

typedef struct fi_ico_write_page {
    fi_u8  w;
    fi_u8  h;
    fi_u16 bpp;
    fi_u8 *blob;
    fi_u32 blob_len;
} fi_ico_write_page;

typedef struct fi_ico_ctx {
    long start_pos;
    int  read_mode;
    int  count;
    fi_ico_entry *entries;
    fi_ico_write_page *wpages;
    int  wcap;
} fi_ico_ctx;

static const char *fi_ico_format(void) { return "ICO"; }
static const char *fi_ico_desc(void)   { return "Windows Icon"; }
static const char *fi_ico_ext(void)    { return "ico"; }
static const char *fi_ico_mime(void)   { return "image/vnd.microsoft.icon"; }
static int fi_ico_supports_bpp(int bpp)
{
    return (bpp == 1 || bpp == 4 || bpp == 8 || bpp == 24 || bpp == 32);
}
static int fi_ico_supports_type(freeimg_type t) { return (t == FREEIMG_TYPE_BITMAP); }

static int fi_ico_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 hdr[6];
    if (io->read_proc(hdr, 1U, 6U, handle) != 6U) return 0;
    return (fi_read_le16(hdr) == 0U && fi_read_le16(hdr + 2) == 1U && fi_read_le16(hdr + 4) > 0U);
}

static void *fi_ico_open(const freeimg_io *io, freeimg_handle handle, int read)
{
    fi_ico_ctx *ctx = (fi_ico_ctx *)g_freeimg_alloc.calloc_fn(1, sizeof(fi_ico_ctx));
    if (ctx == NULL) return NULL;
    ctx->start_pos = io->tell_proc(handle);
    ctx->read_mode = read;
    if (read) {
        fi_u8 hdr[6];
        int i;
        if (io->read_proc(hdr, 1U, 6U, handle) != 6U ||
            fi_read_le16(hdr) != 0U || fi_read_le16(hdr + 2) != 1U) {
            g_freeimg_alloc.free_fn(ctx);
            return NULL;
        }
        ctx->count = (int)fi_read_le16(hdr + 4);
        if (ctx->count <= 0 || ctx->count > 256) {
            g_freeimg_alloc.free_fn(ctx);
            return NULL;
        }
        ctx->entries = (fi_ico_entry *)g_freeimg_alloc.calloc_fn((size_t)ctx->count, sizeof(fi_ico_entry));
        if (ctx->entries == NULL) {
            g_freeimg_alloc.free_fn(ctx);
            return NULL;
        }
        for (i = 0; i < ctx->count; i++) {
            fi_u8 e[16];
            if (io->read_proc(e, 1U, 16U, handle) != 16U) {
                ctx->count = i;
                break;
            }
            ctx->entries[i].w            = e[0];
            ctx->entries[i].h            = e[1];
            ctx->entries[i].color_count  = e[2];
            ctx->entries[i].reserved     = e[3];
            ctx->entries[i].planes       = fi_read_le16(e + 4);
            ctx->entries[i].bit_count    = fi_read_le16(e + 6);
            ctx->entries[i].bytes_in_res = fi_read_le32(e + 8);
            ctx->entries[i].image_offset = fi_read_le32(e + 12);
        }
    }
    return ctx;
}

static void fi_ico_close(const freeimg_io *io, freeimg_handle handle, void *data)
{
    fi_ico_ctx *ctx = (fi_ico_ctx *)data;
    int i;
    if (ctx == NULL) return;

    if (!ctx->read_mode && ctx->count > 0 && ctx->wpages != NULL) {
        fi_u8 hdr[6];
        fi_u32 offset = 6UL + (fi_u32)ctx->count * 16UL;
        fi_write_le16(hdr + 0, 0U);
        fi_write_le16(hdr + 2, 1U);
        fi_write_le16(hdr + 4, (fi_u16)ctx->count);
        io->write_proc(hdr, 1U, 6U, handle);
        for (i = 0; i < ctx->count; i++) {
            fi_u8 e[16];
            memset(e, 0, 16);
            e[0] = ctx->wpages[i].w;
            e[1] = ctx->wpages[i].h;
            fi_write_le16(e + 4, 1U);
            fi_write_le16(e + 6, ctx->wpages[i].bpp);
            fi_write_le32(e + 8, ctx->wpages[i].blob_len);
            fi_write_le32(e + 12, offset);
            io->write_proc(e, 1U, 16U, handle);
            offset += ctx->wpages[i].blob_len;
        }
        for (i = 0; i < ctx->count; i++) {
            io->write_proc(ctx->wpages[i].blob, 1U, ctx->wpages[i].blob_len, handle);
        }
    }

    if (ctx->wpages != NULL) {
        for (i = 0; i < ctx->count; i++) {
            g_freeimg_alloc.free_fn(ctx->wpages[i].blob);
        }
        g_freeimg_alloc.free_fn(ctx->wpages);
    }
    g_freeimg_alloc.free_fn(ctx->entries);
    g_freeimg_alloc.free_fn(ctx);
}

static int fi_ico_page_count(const freeimg_io *io, freeimg_handle handle, void *data)
{
    fi_ico_ctx *ctx = (fi_ico_ctx *)data;
    (void)io;
    (void)handle;
    return (ctx != NULL) ? ctx->count : 0;
}

static freeimg_bitmap *fi_ico_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    fi_ico_ctx *ctx = (fi_ico_ctx *)data;
    const fi_ico_entry *ent;
    fi_u8 sig[8];
    fi_u8 bih[40];
    int w, h, bpp, y;
    unsigned int pitch, ncolors;
    freeimg_bitmap *dib;
    (void)flags;

    if (ctx == NULL || ctx->entries == NULL || ctx->count <= 0) return NULL;
    if (page < 0) page = 0;
    if (page >= ctx->count) return NULL;

    ent = &ctx->entries[page];
    io->seek_proc(handle, ctx->start_pos + (long)ent->image_offset, SEEK_SET);
    if (io->read_proc(sig, 1U, 8U, handle) != 8U) return NULL;
    io->seek_proc(handle, ctx->start_pos + (long)ent->image_offset, SEEK_SET);

    /* PNG-compressed Vista+ icon */
    if (sig[0] == 0x89U && sig[1] == 'P' && sig[2] == 'N' && sig[3] == 'G') {
        fi_u8 *buf = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)ent->bytes_in_res);
        freeimg_memory *mem;
        if (buf == NULL) return NULL;
        if (io->read_proc(buf, 1U, ent->bytes_in_res, handle) != ent->bytes_in_res) {
            g_freeimg_alloc.free_fn(buf);
            return NULL;
        }
        mem = freeimg_open_memory(buf, ent->bytes_in_res);
        dib = (mem != NULL) ? freeimg_load_from_memory(FREEIMG_FIF_PNG, mem, 0) : NULL;
        freeimg_close_memory(mem);
        g_freeimg_alloc.free_fn(buf);
        return dib;
    }

    /* DIB icon */
    if (io->read_proc(bih, 1U, 40U, handle) != 40U) return NULL;
    w   = (int)fi_read_le32(bih + 4);
    h   = (int)fi_read_le32(bih + 8) / 2; /* XOR + AND height */
    bpp = (int)fi_read_le16(bih + 14);
    if (w <= 0 || h <= 0 || !fi_ico_supports_bpp(bpp)) return NULL;

    dib = freeimg_allocate(w, h, bpp, 0, 0, 0);
    if (dib == NULL) return NULL;

    ncolors = (bpp <= 8) ? (1U << bpp) : 0U;
    if (ncolors > 0U) {
        freeimg_rgbquad *pal = freeimg_get_palette(dib);
        unsigned int i;
        for (i = 0; i < ncolors; i++) {
            fi_u8 bgra[4];
            if (io->read_proc(bgra, 1U, 4U, handle) != 4U) break;
            pal[i].blue = bgra[0]; pal[i].green = bgra[1]; pal[i].red = bgra[2]; pal[i].reserved = 0U;
        }
    }

    pitch = freeimg_get_pitch(dib);
    for (y = 0; y < h; y++) {
        io->read_proc(freeimg_get_scanline(dib, y), 1U, pitch, handle);
    }

    /* Apply AND mask for 32-bit icons if alpha is zero, or if ICO_MAKEALPHA */
    if (bpp == 32) {
        unsigned int and_pitch = fi_calc_pitch(fi_calc_line((unsigned int)w, 1U));
        fi_u8 *and_row = (fi_u8 *)g_freeimg_alloc.malloc_fn(and_pitch);
        if (and_row != NULL) {
            int has_alpha = 0, x;
            for (y = 0; y < h && !has_alpha; y++) {
                const fi_u8 *r = freeimg_get_scanline(dib, y);
                for (x = 0; x < w; x++) {
                    if (r[x * 4 + FREEIMG_RGBA_ALPHA] != 0U) { has_alpha = 1; break; }
                }
            }
            for (y = 0; y < h; y++) {
                if (io->read_proc(and_row, 1U, and_pitch, handle) != and_pitch) break;
                if (!has_alpha) {
                    fi_u8 *r = freeimg_get_scanline(dib, y);
                    for (x = 0; x < w; x++) {
                        int masked = (and_row[x >> 3] & (0x80U >> (x & 7))) ? 1 : 0;
                        r[x * 4 + FREEIMG_RGBA_ALPHA] = masked ? 0U : 255U;
                    }
                }
            }
            g_freeimg_alloc.free_fn(and_row);
        }
        freeimg_set_transparent(dib, 1);
    }

    return dib;
}

static int fi_ico_save(const freeimg_io *io, freeimg_bitmap *dib,
                       freeimg_handle handle, int page, int flags, void *data)
{
    fi_ico_ctx *ctx = (fi_ico_ctx *)data;
    unsigned int w, h, bpp, pitch, and_pitch, ncolors, pal_bytes, blob_len;
    fi_u8 *blob;
    fi_u8 *p;
    int y;
    (void)io;
    (void)handle;
    (void)page;
    (void)flags;

    if (ctx == NULL || dib == NULL || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP) return 0;
    w   = freeimg_get_width(dib);
    h   = freeimg_get_height(dib);
    bpp = freeimg_get_bpp(dib);
    if (w == 0U || h == 0U || w > 256U || h > 256U || !fi_ico_supports_bpp((int)bpp)) return 0;

    if (ctx->count >= ctx->wcap) {
        int nc = (ctx->wcap == 0) ? 8 : ctx->wcap * 2;
        fi_ico_write_page *nw = (fi_ico_write_page *)g_freeimg_alloc.realloc_fn(
            ctx->wpages, (size_t)nc * sizeof(fi_ico_write_page));
        if (nw == NULL) return 0;
        ctx->wpages = nw;
        ctx->wcap   = nc;
    }

    pitch     = freeimg_get_pitch(dib);
    and_pitch = fi_calc_pitch(fi_calc_line(w, 1U));
    ncolors   = (bpp <= 8U) ? (1U << bpp) : 0U;
    pal_bytes = ncolors * 4U;
    blob_len  = 40U + pal_bytes + pitch * h + and_pitch * h;

    blob = (fi_u8 *)g_freeimg_alloc.calloc_fn(1, (size_t)blob_len);
    if (blob == NULL) return 0;

    fi_write_le32(blob + 0,  40UL);
    fi_write_le32(blob + 4,  (fi_u32)w);
    fi_write_le32(blob + 8,  (fi_u32)(h * 2U));
    fi_write_le16(blob + 12, 1U);
    fi_write_le16(blob + 14, (fi_u16)bpp);
    fi_write_le32(blob + 20, (fi_u32)(pitch * h + and_pitch * h));
    p = blob + 40;

    if (ncolors > 0U) {
        const freeimg_rgbquad *pal = freeimg_get_palette(dib);
        unsigned int i;
        for (i = 0; i < ncolors; i++, p += 4) {
            p[0] = pal[i].blue; p[1] = pal[i].green; p[2] = pal[i].red; p[3] = 0U;
        }
    }
    for (y = 0; y < (int)h; y++, p += pitch) {
        memcpy(p, freeimg_get_scanline(dib, y), pitch);
    }
    if (bpp == 32U) {
        for (y = 0; y < (int)h; y++, p += and_pitch) {
            const fi_u8 *r = freeimg_get_scanline(dib, y);
            unsigned int x;
            for (x = 0; x < w; x++) {
                if (r[x * 4U + FREEIMG_RGBA_ALPHA] == 0U) {
                    p[x >> 3] |= (fi_u8)(0x80U >> (x & 7U));
                }
            }
        }
    }

    ctx->wpages[ctx->count].w        = (w == 256U) ? 0U : (fi_u8)w;
    ctx->wpages[ctx->count].h        = (h == 256U) ? 0U : (fi_u8)h;
    ctx->wpages[ctx->count].bpp      = (fi_u16)bpp;
    ctx->wpages[ctx->count].blob     = blob;
    ctx->wpages[ctx->count].blob_len = (fi_u32)blob_len;
    ctx->count++;
    return 1;
}

void fi_init_ico(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc               = fi_ico_format;
    plugin->description_proc          = fi_ico_desc;
    plugin->extension_proc            = fi_ico_ext;
    plugin->mime_proc                 = fi_ico_mime;
    plugin->open_proc                 = fi_ico_open;
    plugin->close_proc                = fi_ico_close;
    plugin->pagecount_proc            = fi_ico_page_count;
    plugin->validate_proc             = fi_ico_validate;
    plugin->load_proc                 = fi_ico_load;
    plugin->save_proc                 = fi_ico_save;
    plugin->supports_export_bpp_proc  = fi_ico_supports_bpp;
    plugin->supports_export_type_proc = fi_ico_supports_type;
}
