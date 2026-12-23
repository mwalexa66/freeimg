/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file fi_mng_jng.c
 * @brief JNG (JPEG Network Graphics) and MNG (Multiple-image Network Graphics)
 *        format plugins leveraging bundled JPEG + PNG + ZLib codecs.
 */

#include "../freeimg_plugin.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_convert.h"
#include "../freeimg_alloc.h"
#include "../core/fi_sbuf.h"
#include <string.h>

static const fi_u8 g_jng_sig[8] = { 0x8BU, 0x4AU, 0x4EU, 0x47U, 0x0DU, 0x0AU, 0x1AU, 0x0AU };
static const fi_u8 g_mng_sig[8] = { 0x8AU, 0x4DU, 0x4EU, 0x47U, 0x0DU, 0x0AU, 0x1AU, 0x0AU };

static const char *fi_jng_format(void) { return "JNG"; }
static const char *fi_jng_desc(void)   { return "JPEG Network Graphics"; }
static const char *fi_jng_ext(void)    { return "jng"; }
static const char *fi_jng_mime(void)   { return "image/x-jng"; }

static int fi_jng_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 s[8];
    if (io->read_proc(s, 1U, 8U, handle) != 8U) return 0;
    return (memcmp(s, g_jng_sig, 8) == 0);
}

static freeimg_bitmap *fi_jng_load_chunks(const freeimg_io *io, freeimg_handle handle, int flags)
{
    fi_sbuf jdat;
    fi_u8 chdr[8];
    freeimg_bitmap *dib = NULL;
    freeimg_memory *mem;

    fi_sbuf_init(&jdat);
    while (io->read_proc(chdr, 1U, 8U, handle) == 8U) {
        fi_u32 len = fi_read_be32(chdr);
        if (memcmp(chdr + 4, "JDAT", 4) == 0 && len > 0U) {
            fi_u8 *tmp = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)len);
            if (tmp == NULL) break;
            if (io->read_proc(tmp, 1U, len, handle) == len) {
                fi_sbuf_append(&jdat, (const char *)tmp, (size_t)len);
            }
            g_freeimg_alloc.free_fn(tmp);
            io->seek_proc(handle, 4L, SEEK_CUR); /* CRC */
        } else if (memcmp(chdr + 4, "IEND", 4) == 0 || memcmp(chdr + 4, "MEND", 4) == 0) {
            io->seek_proc(handle, (long)len + 4L, SEEK_CUR);
            break;
        } else {
            io->seek_proc(handle, (long)len + 4L, SEEK_CUR);
        }
    }

    if (jdat.len > 0) {
        mem = freeimg_open_memory((fi_u8 *)jdat.data, (fi_u32)jdat.len);
        if (mem != NULL) {
            dib = freeimg_load_from_memory(FREEIMG_FIF_JPEG, mem, flags);
            freeimg_close_memory(mem);
        }
    }
    fi_sbuf_free(&jdat);
    return dib;
}

static freeimg_bitmap *fi_jng_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    fi_u8 sig[8];
    (void)page; (void)data;
    if (io->read_proc(sig, 1U, 8U, handle) != 8U || memcmp(sig, g_jng_sig, 8) != 0) {
        return NULL;
    }
    return fi_jng_load_chunks(io, handle, flags);
}

void fi_init_jng(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc      = fi_jng_format;
    plugin->description_proc = fi_jng_desc;
    plugin->extension_proc   = fi_jng_ext;
    plugin->mime_proc        = fi_jng_mime;
    plugin->validate_proc    = fi_jng_validate;
    plugin->load_proc        = fi_jng_load;
}

/* MNG Plugin */
static const char *fi_mng_format(void) { return "MNG"; }
static const char *fi_mng_desc(void)   { return "Multiple-image Network Graphics"; }
static const char *fi_mng_ext(void)    { return "mng"; }
static const char *fi_mng_mime(void)   { return "video/x-mng"; }

static int fi_mng_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 s[8];
    if (io->read_proc(s, 1U, 8U, handle) != 8U) return 0;
    return (memcmp(s, g_mng_sig, 8) == 0);
}

static freeimg_bitmap *fi_mng_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    static const fi_u8 png_sig[8] = { 0x89U, 'P', 'N', 'G', 0x0DU, 0x0AU, 0x1AU, 0x0AU };
    fi_u8 sig[8], chdr[8];
    fi_sbuf png_buf;
    int in_png = 0;
    freeimg_bitmap *dib = NULL;
    (void)page; (void)data;

    if (io->read_proc(sig, 1U, 8U, handle) != 8U || memcmp(sig, g_mng_sig, 8) != 0) {
        return NULL;
    }
    fi_sbuf_init(&png_buf);

    while (io->read_proc(chdr, 1U, 8U, handle) == 8U) {
        fi_u32 len = fi_read_be32(chdr);
        if (memcmp(chdr + 4, "IHDR", 4) == 0) {
            in_png = 1;
            fi_sbuf_append(&png_buf, (const char *)png_sig, 8);
        }
        if (in_png) {
            fi_u8 *body = (fi_u8 *)g_freeimg_alloc.malloc_fn((size_t)len + 4);
            if (body == NULL) break;
            if (io->read_proc(body, 1U, len + 4U, handle) == len + 4U) {
                fi_sbuf_append(&png_buf, (const char *)chdr, 8);
                fi_sbuf_append(&png_buf, (const char *)body, (size_t)len + 4);
            }
            g_freeimg_alloc.free_fn(body);
            if (memcmp(chdr + 4, "IEND", 4) == 0) {
                freeimg_memory *mem = freeimg_open_memory((fi_u8 *)png_buf.data, (fi_u32)png_buf.len);
                if (mem != NULL) {
                    dib = freeimg_load_from_memory(FREEIMG_FIF_PNG, mem, flags);
                    freeimg_close_memory(mem);
                }
                break;
            }
        } else if (memcmp(chdr + 4, "JHDR", 4) == 0) {
            io->seek_proc(handle, (long)len + 4L, SEEK_CUR);
            dib = fi_jng_load_chunks(io, handle, flags);
            break;
        } else if (memcmp(chdr + 4, "MEND", 4) == 0) {
            break;
        } else {
            io->seek_proc(handle, (long)len + 4L, SEEK_CUR);
        }
    }

    fi_sbuf_free(&png_buf);
    return dib;
}

void fi_init_mng(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc      = fi_mng_format;
    plugin->description_proc = fi_mng_desc;
    plugin->extension_proc   = fi_mng_ext;
    plugin->mime_proc        = fi_mng_mime;
    plugin->validate_proc    = fi_mng_validate;
    plugin->load_proc        = fi_mng_load;
}
