/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file fi_gif.c
 * @brief Multi-page Animated GIF87a / GIF89a LZW decoder and hash-accelerated
 *        LZW encoder with transparency and animation metadata.
 */

#include "../freeimg_plugin.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_metadata.h"
#include "../freeimg_alloc.h"
#include "../core/fi_sbuf.h"
#include <string.h>

typedef struct fi_gif_frame {
    long   img_offset;
    int    left, top, w, h;
    int    interlaced;
    int    has_lct;
    int    lct_size;
    fi_u8  lct[256 * 3];
    int    delay_ms;
    int    disposal;
    int    trans_idx;
} fi_gif_frame;

typedef struct fi_gif_ctx {
    int   read_mode;
    int   screen_w, screen_h;
    int   has_gct;
    int   gct_size;
    fi_u8 gct[256 * 3];
    fi_u8 bg_index;
    int   loop_count;
    int   frame_count;
    int   frame_cap;
    fi_gif_frame *frames;
    int   header_written;
} fi_gif_ctx;

static const char *fi_gif_format(void) { return "GIF"; }
static const char *fi_gif_desc(void)   { return "Graphics Interchange Format"; }
static const char *fi_gif_ext(void)    { return "gif"; }
static const char *fi_gif_mime(void)   { return "image/gif"; }
static int fi_gif_supports_bpp(int bpp)  { return (bpp == 8); }
static int fi_gif_supports_type(freeimg_type t) { return (t == FREEIMG_TYPE_BITMAP); }

static int fi_gif_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 sig[6];
    if (io->read_proc(sig, 1U, 6U, handle) != 6U) return 0;
    return (memcmp(sig, "GIF87a", 6) == 0 || memcmp(sig, "GIF89a", 6) == 0);
}

static void fi_gif_skip_subblocks(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 sz = 0;
    while (io->read_proc(&sz, 1U, 1U, handle) == 1U && sz > 0U) {
        io->seek_proc(handle, (long)sz, SEEK_CUR);
    }
}

static void *fi_gif_open(const freeimg_io *io, freeimg_handle handle, int read)
{
    fi_gif_ctx *ctx = (fi_gif_ctx *)g_freeimg_alloc.calloc_fn(1, sizeof(fi_gif_ctx));
    if (ctx == NULL) return NULL;
    ctx->read_mode = read;

    if (read) {
        fi_u8 hdr[13];
        int delay_ms = 0, disposal = 0, trans_idx = -1;
        fi_u8 sep;

        if (io->read_proc(hdr, 1U, 13U, handle) != 13U ||
            (memcmp(hdr, "GIF87a", 6) != 0 && memcmp(hdr, "GIF89a", 6) != 0)) {
            g_freeimg_alloc.free_fn(ctx);
            return NULL;
        }
        ctx->screen_w = (int)fi_read_le16(hdr + 6);
        ctx->screen_h = (int)fi_read_le16(hdr + 8);
        ctx->has_gct  = (hdr[10] & 0x80U) ? 1 : 0;
        ctx->gct_size = 1 << ((hdr[10] & 0x07U) + 1);
        ctx->bg_index = hdr[11];

        if (ctx->has_gct) {
            io->read_proc(ctx->gct, 1U, (unsigned int)(ctx->gct_size * 3), handle);
        }

        while (io->read_proc(&sep, 1U, 1U, handle) == 1U) {
            if (sep == 0x3BU) {
                break; /* Trailer */
            } else if (sep == 0x21U) {
                fi_u8 label = 0;
                if (io->read_proc(&label, 1U, 1U, handle) != 1U) break;
                if (label == 0xF9U) {
                    fi_u8 gce[6];
                    if (io->read_proc(gce, 1U, 6U, handle) == 6U && gce[0] == 4U) {
                        disposal  = (gce[1] >> 2) & 7;
                        delay_ms  = (int)fi_read_le16(gce + 2) * 10;
                        trans_idx = (gce[1] & 1U) ? (int)gce[4] : -1;
                    }
                } else {
                    fi_gif_skip_subblocks(io, handle);
                }
            } else if (sep == 0x2CU) {
                fi_u8 desc[9];
                fi_gif_frame *fr;
                fi_u8 min_code = 0;
                if (io->read_proc(desc, 1U, 9U, handle) != 9U) break;
                if (ctx->frame_count >= ctx->frame_cap) {
                    int nc = (ctx->frame_cap == 0) ? 8 : ctx->frame_cap * 2;
                    fi_gif_frame *nf = (fi_gif_frame *)g_freeimg_alloc.realloc_fn(
                        ctx->frames, (size_t)nc * sizeof(fi_gif_frame));
                    if (nf == NULL) break;
                    ctx->frames    = nf;
                    ctx->frame_cap = nc;
                }
                fr = &ctx->frames[ctx->frame_count++];
                memset(fr, 0, sizeof(*fr));
                fr->left       = (int)fi_read_le16(desc + 0);
                fr->top        = (int)fi_read_le16(desc + 2);
                fr->w          = (int)fi_read_le16(desc + 4);
                fr->h          = (int)fi_read_le16(desc + 6);
                fr->has_lct    = (desc[8] & 0x80U) ? 1 : 0;
                fr->interlaced = (desc[8] & 0x40U) ? 1 : 0;
                fr->lct_size   = 1 << ((desc[8] & 0x07U) + 1);
                fr->delay_ms   = delay_ms;
                fr->disposal   = disposal;
                fr->trans_idx  = trans_idx;
                if (fr->has_lct) {
                    io->read_proc(fr->lct, 1U, (unsigned int)(fr->lct_size * 3), handle);
                }
                fr->img_offset = io->tell_proc(handle);
                if (io->read_proc(&min_code, 1U, 1U, handle) != 1U) break;
                fi_gif_skip_subblocks(io, handle);
                delay_ms = 0; disposal = 0; trans_idx = -1;
            }
        }
    }
    return ctx;
}

static void fi_gif_close(const freeimg_io *io, freeimg_handle handle, void *data)
{
    fi_gif_ctx *ctx = (fi_gif_ctx *)data;
    if (ctx == NULL) return;
    if (!ctx->read_mode && ctx->header_written) {
        fi_u8 trailer = 0x3BU;
        io->write_proc(&trailer, 1U, 1U, handle);
    }
    g_freeimg_alloc.free_fn(ctx->frames);
    g_freeimg_alloc.free_fn(ctx);
}

static int fi_gif_page_count(const freeimg_io *io, freeimg_handle handle, void *data)
{
    fi_gif_ctx *ctx = (fi_gif_ctx *)data;
    (void)io;
    (void)handle;
    return (ctx != NULL) ? ctx->frame_count : 0;
}

/* GIF LZW Decoder */
static int fi_gif_lzw_decode(const freeimg_io *io, freeimg_handle handle,
                             fi_u8 *out, size_t out_len)
{
    fi_u8 min_code_size = 0;
    fi_u16 prefix[4096];
    fi_u8  suffix[4096];
    fi_u8  stack[4096];
    fi_u8  sub[256];
    int sub_len = 0, sub_pos = 0;
    fi_u32 bit_buf = 0UL;
    int bit_cnt = 0;
    int clear_code, eoi_code, next_code, code_size, code_mask;
    int old_code = -1, first_ch = 0;
    size_t out_pos = 0;
    int i;

    if (io->read_proc(&min_code_size, 1U, 1U, handle) != 1U || min_code_size < 2U || min_code_size > 8U) {
        return 0;
    }
    clear_code = 1 << min_code_size;
    eoi_code   = clear_code + 1;
    next_code  = eoi_code + 1;
    code_size  = (int)min_code_size + 1;
    code_mask  = (1 << code_size) - 1;

    for (i = 0; i < clear_code; i++) {
        prefix[i] = 0U;
        suffix[i] = (fi_u8)i;
    }

    while (out_pos < out_len) {
        int code;
        while (bit_cnt < code_size) {
            if (sub_pos >= sub_len) {
                fi_u8 bsz = 0;
                if (io->read_proc(&bsz, 1U, 1U, handle) != 1U || bsz == 0U) {
                    return 1;
                }
                if (io->read_proc(sub, 1U, (unsigned int)bsz, handle) != (unsigned int)bsz) {
                    return 1;
                }
                sub_len = (int)bsz;
                sub_pos = 0;
            }
            bit_buf |= ((fi_u32)sub[sub_pos++]) << bit_cnt;
            bit_cnt += 8;
        }
        code = (int)(bit_buf & (fi_u32)code_mask);
        bit_buf >>= code_size;
        bit_cnt -= code_size;

        if (code == clear_code) {
            code_size = (int)min_code_size + 1;
            code_mask = (1 << code_size) - 1;
            next_code = eoi_code + 1;
            old_code  = -1;
            continue;
        }
        if (code == eoi_code) {
            break;
        }
        if (old_code < 0) {
            if (code >= clear_code) return 0;
            out[out_pos++] = (fi_u8)code;
            old_code = code;
            first_ch = code;
            continue;
        }

        {
            int cur = code;
            int sp = 0;
            if (cur >= next_code) {
                if (cur > next_code) return 0;
                stack[sp++] = (fi_u8)first_ch;
                cur = old_code;
            }
            while (cur >= clear_code && sp < 4096) {
                stack[sp++] = suffix[cur];
                cur = (int)prefix[cur];
            }
            first_ch = (int)suffix[cur];
            stack[sp++] = (fi_u8)first_ch;

            while (sp > 0 && out_pos < out_len) {
                out[out_pos++] = stack[--sp];
            }

            if (next_code < 4096) {
                prefix[next_code] = (fi_u16)old_code;
                suffix[next_code] = (fi_u8)first_ch;
                next_code++;
                if (next_code > code_mask && code_size < 12) {
                    code_size++;
                    code_mask = (1 << code_size) - 1;
                }
            }
            old_code = code;
        }
    }
    return 1;
}

static freeimg_bitmap *fi_gif_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    fi_gif_ctx *ctx = (fi_gif_ctx *)data;
    const fi_gif_frame *fr;
    freeimg_bitmap *dib;
    freeimg_rgbquad *pal;
    const fi_u8 *ct;
    int ct_size, i, y;
    fi_u8 *idx_buf;
    (void)flags;

    if (ctx == NULL || ctx->frame_count <= 0) return NULL;
    if (page < 0) page = 0;
    if (page >= ctx->frame_count) return NULL;
    fr = &ctx->frames[page];
    if (fr->w <= 0 || fr->h <= 0) return NULL;

    dib = freeimg_allocate(fr->w, fr->h, 8, 0, 0, 0);
    if (dib == NULL) return NULL;

    ct      = fr->has_lct ? fr->lct : ctx->gct;
    ct_size = fr->has_lct ? fr->lct_size : ctx->gct_size;
    pal     = freeimg_get_palette(dib);
    for (i = 0; i < ct_size && i < 256; i++) {
        pal[i].red      = ct[i * 3 + 0];
        pal[i].green    = ct[i * 3 + 1];
        pal[i].blue     = ct[i * 3 + 2];
        pal[i].reserved = 0U;
    }

    if (fr->trans_idx >= 0 && fr->trans_idx < 256) {
        freeimg_set_transparent_index(dib, fr->trans_idx);
    }

    idx_buf = (fi_u8 *)g_freeimg_alloc.calloc_fn((size_t)fr->w * (size_t)fr->h, 1);
    if (idx_buf == NULL) {
        freeimg_unload(dib);
        return NULL;
    }

    io->seek_proc(handle, fr->img_offset, SEEK_SET);
    fi_gif_lzw_decode(io, handle, idx_buf, (size_t)fr->w * (size_t)fr->h);

    if (!fr->interlaced) {
        for (y = 0; y < fr->h; y++) {
            memcpy(freeimg_get_scanline(dib, fr->h - 1 - y),
                   idx_buf + (size_t)y * (size_t)fr->w, (size_t)fr->w);
        }
    } else {
        static const int starts[4] = { 0, 4, 2, 1 };
        static const int steps[4]  = { 8, 8, 4, 2 };
        int pass, src_y = 0;
        for (pass = 0; pass < 4; pass++) {
            for (y = starts[pass]; y < fr->h && src_y < fr->h; y += steps[pass], src_y++) {
                memcpy(freeimg_get_scanline(dib, fr->h - 1 - y),
                       idx_buf + (size_t)src_y * (size_t)fr->w, (size_t)fr->w);
            }
        }
    }
    g_freeimg_alloc.free_fn(idx_buf);

    /* Attach animation metadata */
    {
        freeimg_tag *t = freeimg_create_tag();
        if (t != NULL) {
            fi_u32 ft = (fi_u32)fr->delay_ms;
            freeimg_set_tag_key(t, "FrameTime");
            freeimg_set_tag_type(t, FREEIMG_MDT_LONG);
            freeimg_set_tag_count(t, 1U);
            freeimg_set_tag_length(t, 4U);
            freeimg_set_tag_value(t, &ft);
            freeimg_set_metadata(FREEIMG_MD_ANIMATION, dib, "FrameTime", t);
            freeimg_delete_tag(t);
        }
    }

    return dib;
}

/* Hash-accelerated GIF LZW Encoder */
typedef struct fi_gif_bitw {
    const freeimg_io *io;
    freeimg_handle    handle;
    fi_u8             sub[256];
    int               sub_len;
    fi_u32            bit_buf;
    int               bit_cnt;
} fi_gif_bitw;

static void fi_gif_bw_flush_sub(fi_gif_bitw *bw)
{
    if (bw->sub_len > 0) {
        fi_u8 len = (fi_u8)bw->sub_len;
        bw->io->write_proc(&len, 1U, 1U, bw->handle);
        bw->io->write_proc(bw->sub, 1U, (unsigned int)bw->sub_len, bw->handle);
        bw->sub_len = 0;
    }
}

static void fi_gif_bw_put(fi_gif_bitw *bw, int code, int bits)
{
    bw->bit_buf |= ((fi_u32)code) << bw->bit_cnt;
    bw->bit_cnt += bits;
    while (bw->bit_cnt >= 8) {
        bw->sub[bw->sub_len++] = (fi_u8)(bw->bit_buf & 0xFFUL);
        bw->bit_buf >>= 8;
        bw->bit_cnt -= 8;
        if (bw->sub_len == 255) {
            fi_gif_bw_flush_sub(bw);
        }
    }
}

static void fi_gif_bw_finish(fi_gif_bitw *bw)
{
    fi_u8 zero = 0U;
    if (bw->bit_cnt > 0) {
        bw->sub[bw->sub_len++] = (fi_u8)(bw->bit_buf & 0xFFUL);
        bw->bit_buf = 0UL;
        bw->bit_cnt = 0;
    }
    fi_gif_bw_flush_sub(bw);
    bw->io->write_proc(&zero, 1U, 1U, bw->handle);
}

#define FI_GIF_HTSIZE 5003

static int fi_gif_save(const freeimg_io *io, freeimg_bitmap *dib,
                       freeimg_handle handle, int page, int flags, void *data)
{
    fi_gif_ctx *ctx = (fi_gif_ctx *)data;
    unsigned int w, h, y, x;
    const freeimg_rgbquad *pal;
    int trans_idx;
    fi_u8 desc[10];
    fi_u8 min_code = 8U;
    fi_gif_bitw bw;
    int *ht_key;
    fi_i16 *ht_val;
    int clear_code = 256, eoi_code = 257, next_code = 258, code_size = 9;
    int prefix = -1;
    (void)page;
    (void)flags;

    if (ctx == NULL || dib == NULL || freeimg_get_image_type(dib) != FREEIMG_TYPE_BITMAP ||
        freeimg_get_bpp(dib) != 8U) {
        return 0;
    }
    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    pal = freeimg_get_palette(dib);

    if (!ctx->header_written) {
        fi_u8 hdr[13];
        fi_u8 pal_rgb[256 * 3];
        unsigned int i;
        memcpy(hdr, "GIF89a", 6);
        fi_write_le16(hdr + 6, (fi_u16)w);
        fi_write_le16(hdr + 8, (fi_u16)h);
        hdr[10] = 0xF7U; /* GCT=1, 8-bit color, 256 entries */
        hdr[11] = 0U;
        hdr[12] = 0U;
        if (io->write_proc(hdr, 1U, 13U, handle) != 13U) return 0;
        for (i = 0; i < 256U; i++) {
            pal_rgb[i * 3 + 0] = pal[i].red;
            pal_rgb[i * 3 + 1] = pal[i].green;
            pal_rgb[i * 3 + 2] = pal[i].blue;
        }
        if (io->write_proc(pal_rgb, 1U, 768U, handle) != 768U) return 0;
        ctx->header_written = 1;
    }

    trans_idx = freeimg_get_transparent_index(dib);
    {
        fi_u8 gce[8];
        fi_u16 delay_cs = 0U;
        freeimg_tag *ft = NULL;
        if (freeimg_get_metadata(FREEIMG_MD_ANIMATION, dib, "FrameTime", &ft) &&
            freeimg_get_tag_value(ft) != NULL) {
            delay_cs = (fi_u16)(*(const fi_u32 *)freeimg_get_tag_value(ft) / 10U);
        }
        if (trans_idx >= 0 || delay_cs > 0U) {
            gce[0] = 0x21U; gce[1] = 0xF9U; gce[2] = 0x04U;
            gce[3] = (trans_idx >= 0) ? 0x01U : 0x00U;
            fi_write_le16(gce + 4, delay_cs);
            gce[6] = (trans_idx >= 0) ? (fi_u8)trans_idx : 0U;
            gce[7] = 0x00U;
            io->write_proc(gce, 1U, 8U, handle);
        }
    }

    desc[0] = 0x2CU;
    fi_write_le16(desc + 1, 0U);
    fi_write_le16(desc + 3, 0U);
    fi_write_le16(desc + 5, (fi_u16)w);
    fi_write_le16(desc + 7, (fi_u16)h);
    desc[9] = 0x00U;
    if (io->write_proc(desc, 1U, 10U, handle) != 10U) return 0;
    if (io->write_proc(&min_code, 1U, 1U, handle) != 1U) return 0;

    ht_key = (int *)g_freeimg_alloc.malloc_fn(FI_GIF_HTSIZE * sizeof(int));
    ht_val = (fi_i16 *)g_freeimg_alloc.malloc_fn(FI_GIF_HTSIZE * sizeof(fi_i16));
    if (ht_key == NULL || ht_val == NULL) {
        g_freeimg_alloc.free_fn(ht_key);
        g_freeimg_alloc.free_fn(ht_val);
        return 0;
    }
    memset(ht_key, -1, FI_GIF_HTSIZE * sizeof(int));

    memset(&bw, 0, sizeof(bw));
    bw.io     = io;
    bw.handle = handle;
    fi_gif_bw_put(&bw, clear_code, code_size);

    for (y = 0; y < h; y++) {
        const fi_u8 *row = freeimg_get_scanline(dib, (int)(h - 1U - y));
        for (x = 0; x < w; x++) {
            int ch = (int)row[x];
            if (prefix < 0) {
                prefix = ch;
            } else {
                int fcode = (ch << 12) | prefix;
                int slot  = ((ch << 4) ^ prefix) % FI_GIF_HTSIZE;
                int found = 0;
                while (ht_key[slot] != -1) {
                    if (ht_key[slot] == fcode) {
                        prefix = (int)ht_val[slot];
                        found = 1;
                        break;
                    }
                    slot++;
                    if (slot >= FI_GIF_HTSIZE) slot = 0;
                }
                if (!found) {
                    fi_gif_bw_put(&bw, prefix, code_size);
                    if (next_code < 4096) {
                        ht_key[slot] = fcode;
                        ht_val[slot] = (fi_i16)next_code++;
                        if (next_code > (1 << code_size) && code_size < 12) {
                            code_size++;
                        }
                    } else {
                        fi_gif_bw_put(&bw, clear_code, code_size);
                        memset(ht_key, -1, FI_GIF_HTSIZE * sizeof(int));
                        next_code = eoi_code + 1;
                        code_size = 9;
                    }
                    prefix = ch;
                }
            }
        }
    }
    if (prefix >= 0) {
        fi_gif_bw_put(&bw, prefix, code_size);
    }
    fi_gif_bw_put(&bw, eoi_code, code_size);
    fi_gif_bw_finish(&bw);

    g_freeimg_alloc.free_fn(ht_key);
    g_freeimg_alloc.free_fn(ht_val);
    return 1;
}

void fi_init_gif(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc               = fi_gif_format;
    plugin->description_proc          = fi_gif_desc;
    plugin->extension_proc            = fi_gif_ext;
    plugin->mime_proc                 = fi_gif_mime;
    plugin->open_proc                 = fi_gif_open;
    plugin->close_proc                = fi_gif_close;
    plugin->pagecount_proc            = fi_gif_page_count;
    plugin->validate_proc             = fi_gif_validate;
    plugin->load_proc                 = fi_gif_load;
    plugin->save_proc                 = fi_gif_save;
    plugin->supports_export_bpp_proc  = fi_gif_supports_bpp;
    plugin->supports_export_type_proc = fi_gif_supports_type;
}
