/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file fi_png.c
 * @brief PNG format plugin backed by bundled pure-C LibPNG with custom
 *        allocator hooks, custom I/O, silent error routing, ICC/tEXt/iTXt,
 *        and PNG @c eXIf chunk read/write for full EXIF + GPS geotagging.
 */

#include "../freeimg_plugin.h"
#include "../freeimg_bitmap.h"
#include "../freeimg_metadata.h"
#include "../freeimg_exif.h"
#include "../freeimg_alloc.h"
#include "../freeimg_log.h"
#include "../third_party/zlib/zlib.h"
#include "../third_party/libpng/png.h"
#include <setjmp.h>
#include <string.h>

typedef struct fi_png_io {
    const freeimg_io *io;
    freeimg_handle    handle;
    freeimg_bitmap   *dib;
} fi_png_io;

static png_voidp fi_png_malloc_cb(png_structp p, png_alloc_size_t sz)
{
    (void)p;
    return g_freeimg_alloc.malloc_fn((size_t)sz);
}

static void fi_png_free_cb(png_structp p, png_voidp ptr)
{
    (void)p;
    g_freeimg_alloc.free_fn(ptr);
}

static void fi_png_error_cb(png_structp png_ptr, png_const_charp msg)
{
    freeimg_log_puts(FREEIMG_FIF_PNG, FREEIMG_LOG_ERROR, msg);
    longjmp(png_jmpbuf(png_ptr), 1);
}

static void fi_png_warn_cb(png_structp png_ptr, png_const_charp msg)
{
    (void)png_ptr;
    freeimg_log_puts(FREEIMG_FIF_PNG, FREEIMG_LOG_WARNING, msg);
}

static void fi_png_read_cb(png_structp png_ptr, png_bytep data, png_size_t length)
{
    fi_png_io *pio = (fi_png_io *)png_get_io_ptr(png_ptr);
    if (pio->io->read_proc(data, 1U, (unsigned int)length, pio->handle) != (unsigned int)length) {
        png_error(png_ptr, "PNG read error");
    }
}

static void fi_png_write_cb(png_structp png_ptr, png_bytep data, png_size_t length)
{
    fi_png_io *pio = (fi_png_io *)png_get_io_ptr(png_ptr);
    if (pio->io->write_proc(data, 1U, (unsigned int)length, pio->handle) != (unsigned int)length) {
        png_error(png_ptr, "PNG write error");
    }
}

static void fi_png_flush_cb(png_structp png_ptr) { (void)png_ptr; }

/* PNG 1.5 eXIf unknown-chunk handler for EXIF + GPS geotagging */
static int fi_png_unknown_chunk_cb(png_structp png_ptr, png_unknown_chunkp chunk)
{
    fi_png_io *pio = (fi_png_io *)png_get_user_chunk_ptr(png_ptr);
    if (pio != NULL && pio->dib != NULL && chunk != NULL && chunk->size > 8 &&
        memcmp(chunk->name, "eXIf", 4) == 0) {
        freeimg_exif_read_profile(pio->dib, (const fi_u8 *)chunk->data, (size_t)chunk->size);
        return 1;
    }
    return 0;
}

static const char *fi_png_format(void) { return "PNG"; }
static const char *fi_png_desc(void)   { return "Portable Network Graphics"; }
static const char *fi_png_ext(void)    { return "png"; }
static const char *fi_png_mime(void)   { return "image/png"; }
static int fi_png_supports_bpp(int bpp)
{
    return (bpp == 1 || bpp == 4 || bpp == 8 || bpp == 24 || bpp == 32);
}
static int fi_png_supports_type(freeimg_type t)
{
    return (t == FREEIMG_TYPE_BITMAP || t == FREEIMG_TYPE_UINT16 ||
            t == FREEIMG_TYPE_RGB16  || t == FREEIMG_TYPE_RGBA16);
}
static int fi_png_supports_icc(void)   { return 1; }
static int fi_png_supports_nopix(void) { return 1; }

static int fi_png_validate(const freeimg_io *io, freeimg_handle handle)
{
    fi_u8 sig[8];
    if (io->read_proc(sig, 1U, 8U, handle) != 8U) return 0;
    return (png_sig_cmp(sig, 0, 8) == 0);
}

static freeimg_bitmap *fi_png_load(const freeimg_io *io, freeimg_handle handle,
                                   int page, int flags, void *data)
{
    png_structp png_ptr = NULL;
    png_infop   info_ptr = NULL;
    fi_png_io   pio;
    freeimg_bitmap * volatile dib = NULL;
    png_bytep * volatile row_ptrs = NULL;
    png_uint_32 w, h, y;
    int bit_depth, color_type;
    int header_only = ((flags & FREEIMG_LOAD_NOPIXELS) != 0);
    (void)page;
    (void)data;

    png_ptr = png_create_read_struct_2(PNG_LIBPNG_VER_STRING,
                                       NULL, fi_png_error_cb, fi_png_warn_cb,
                                       NULL, fi_png_malloc_cb, fi_png_free_cb);
    if (png_ptr == NULL) return NULL;
    info_ptr = png_create_info_struct(png_ptr);
    if (info_ptr == NULL) {
        png_destroy_read_struct(&png_ptr, NULL, NULL);
        return NULL;
    }

    if (setjmp(png_jmpbuf(png_ptr)) != 0) {
        g_freeimg_alloc.free_fn(row_ptrs);
        if (dib != NULL) freeimg_unload(dib);
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return NULL;
    }

    pio.io     = io;
    pio.handle = handle;
    pio.dib    = NULL;
    png_set_read_fn(png_ptr, &pio, fi_png_read_cb);
    png_set_keep_unknown_chunks(png_ptr, PNG_HANDLE_CHUNK_ALWAYS, (const png_byte *)"eXIf\0", 1);

    png_read_info(png_ptr, info_ptr);
    png_get_IHDR(png_ptr, info_ptr, &w, &h, &bit_depth, &color_type, NULL, NULL, NULL);

    /* Expand 2-bit to 4-bit; grey+alpha to RGBA */
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth == 2) {
        png_set_expand_gray_1_2_4_to_8(png_ptr);
    } else if (color_type == PNG_COLOR_TYPE_PALETTE && bit_depth == 2) {
        png_set_packing(png_ptr);
    } else if (color_type == PNG_COLOR_TYPE_GRAY_ALPHA) {
        png_set_gray_to_rgb(png_ptr);
    }

#if FREEIMG_COLORORDER == FREEIMG_COLORORDER_BGR
    if ((color_type == PNG_COLOR_TYPE_RGB || color_type == PNG_COLOR_TYPE_RGB_ALPHA ||
         color_type == PNG_COLOR_TYPE_GRAY_ALPHA) && bit_depth <= 8) {
        png_set_bgr(png_ptr);
    }
#endif
    if (bit_depth == 16 && freeimg_is_little_endian()) {
        png_set_swap(png_ptr);
    }

    png_read_update_info(png_ptr, info_ptr);
    png_get_IHDR(png_ptr, info_ptr, &w, &h, &bit_depth, &color_type, NULL, NULL, NULL);

    if (bit_depth == 16) {
        freeimg_type ft = FREEIMG_TYPE_UINT16;
        if (color_type == PNG_COLOR_TYPE_RGB)       ft = FREEIMG_TYPE_RGB16;
        else if (color_type == PNG_COLOR_TYPE_RGB_ALPHA) ft = FREEIMG_TYPE_RGBA16;
        dib = freeimg_allocate_header_t(header_only, ft, (int)w, (int)h, 0, 0, 0, 0);
    } else {
        int bpp = bit_depth;
        if (color_type == PNG_COLOR_TYPE_RGB)       bpp = 24;
        else if (color_type == PNG_COLOR_TYPE_RGB_ALPHA) bpp = 32;
        dib = freeimg_allocate_header(header_only, (int)w, (int)h, bpp, 0, 0, 0);
    }
    if (dib == NULL) {
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return NULL;
    }
    pio.dib = dib;
    png_set_read_user_chunk_fn(png_ptr, &pio, fi_png_unknown_chunk_cb);

    /* Palette & greyscale palette */
    if (freeimg_get_image_type(dib) == FREEIMG_TYPE_BITMAP && freeimg_get_bpp(dib) <= 8U) {
        freeimg_rgbquad *pal = freeimg_get_palette(dib);
        unsigned int n = freeimg_get_colors_used(dib);
        if (color_type == PNG_COLOR_TYPE_PALETTE) {
            png_colorp pp = NULL;
            int np = 0, i;
            if (png_get_PLTE(png_ptr, info_ptr, &pp, &np) == PNG_INFO_PLTE) {
                for (i = 0; i < np && (unsigned int)i < n; i++) {
                    pal[i].red = pp[i].red; pal[i].green = pp[i].green;
                    pal[i].blue = pp[i].blue; pal[i].reserved = 0U;
                }
            }
        } else {
            unsigned int i;
            for (i = 0; i < n; i++) {
                fi_u8 v = (n > 1U) ? (fi_u8)((i * 255U) / (n - 1U)) : 0U;
                pal[i].red = pal[i].green = pal[i].blue = v; pal[i].reserved = 0U;
            }
        }
    }

    /* Transparency */
    if (png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS)) {
        png_bytep trans_alpha = NULL;
        int num_trans = 0;
        png_color_16p trans_color = NULL;
        png_get_tRNS(png_ptr, info_ptr, &trans_alpha, &num_trans, &trans_color);
        if (color_type == PNG_COLOR_TYPE_PALETTE && trans_alpha != NULL && num_trans > 0) {
            freeimg_set_transparency_table(dib, trans_alpha, num_trans);
        }
    }
    if (color_type == PNG_COLOR_TYPE_RGB_ALPHA) {
        freeimg_set_transparent(dib, 1);
    }

    /* Resolution pHYs */
    {
        png_uint_32 res_x = 0, res_y = 0;
        int unit_type = 0;
        if (png_get_pHYs(png_ptr, info_ptr, &res_x, &res_y, &unit_type) == PNG_INFO_pHYs &&
            unit_type == PNG_RESOLUTION_METER) {
            freeimg_set_dots_per_meter_x(dib, (unsigned int)res_x);
            freeimg_set_dots_per_meter_y(dib, (unsigned int)res_y);
        }
    }

    /* ICC profile */
    {
        png_charp name;
        int comp_type;
        png_bytep prof;
        png_uint_32 plen;
        if (png_get_iCCP(png_ptr, info_ptr, &name, &comp_type, &prof, &plen) == PNG_INFO_iCCP) {
            freeimg_create_icc_profile(dib, prof, (long)plen);
        }
    }

    if (!header_only) {
        row_ptrs = (png_bytep *)g_freeimg_alloc.malloc_fn((size_t)h * sizeof(png_bytep));
        if (row_ptrs == NULL) {
            freeimg_unload(dib);
            png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
            return NULL;
        }
        for (y = 0; y < h; y++) {
            row_ptrs[y] = (png_bytep)freeimg_get_scanline(dib, (int)(h - 1U - y));
        }
        png_read_image(png_ptr, row_ptrs);
        png_read_end(png_ptr, info_ptr);
        g_freeimg_alloc.free_fn(row_ptrs);
        row_ptrs = NULL;
    }

    /* Check stored unknown chunks (e.g. eXIf chunk before IDAT or after IDAT) */
    {
        png_unknown_chunkp unknowns = NULL;
        int n_unk = png_get_unknown_chunks(png_ptr, info_ptr, &unknowns);
        int i;
        for (i = 0; i < n_unk; i++) {
            if (memcmp(unknowns[i].name, "eXIf", 4) == 0 && unknowns[i].size > 8) {
                freeimg_exif_read_profile(dib, (const fi_u8 *)unknowns[i].data, (size_t)unknowns[i].size);
            }
        }
    }

    /* Text comments */
    {
        png_textp texts = NULL;
        int ntext = 0, i;
        if (png_get_text(png_ptr, info_ptr, &texts, &ntext) > 0) {
            for (i = 0; i < ntext; i++) {
                if (texts[i].key != NULL && texts[i].text != NULL) {
                    freeimg_set_metadata_key_value(FREEIMG_MD_COMMENTS, dib, texts[i].key, texts[i].text);
                }
            }
        }
    }

    png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
    return dib;
}

static int fi_png_save(const freeimg_io *io, freeimg_bitmap *dib,
                       freeimg_handle handle, int page, int flags, void *data)
{
    png_structp png_ptr = NULL;
    png_infop   info_ptr = NULL;
    fi_png_io   pio;
    freeimg_type t;
    unsigned int w, h, bpp, y;
    int bit_depth, color_type;
    volatile int zlevel = Z_DEFAULT_COMPRESSION;
    png_bytep * volatile row_ptrs = NULL;
    fi_u8 * volatile exif_buf = NULL;
    size_t exif_len = 0;
    (void)page;
    (void)data;

    if (dib == NULL || !freeimg_has_pixels(dib)) return 0;
    t = freeimg_get_image_type(dib);
    w = freeimg_get_width(dib);
    h = freeimg_get_height(dib);
    bpp = freeimg_get_bpp(dib);

    if (t == FREEIMG_TYPE_BITMAP) {
        if (bpp == 1U || bpp == 4U || bpp == 8U) {
            bit_depth  = (int)bpp;
            color_type = (freeimg_get_color_type(dib) == FREEIMG_COLOR_PALETTE || freeimg_is_transparent(dib))
                         ? PNG_COLOR_TYPE_PALETTE : PNG_COLOR_TYPE_GRAY;
        } else if (bpp == 24U) {
            bit_depth  = 8;
            color_type = PNG_COLOR_TYPE_RGB;
        } else if (bpp == 32U) {
            bit_depth  = 8;
            color_type = PNG_COLOR_TYPE_RGB_ALPHA;
        } else {
            return 0;
        }
    } else if (t == FREEIMG_TYPE_UINT16) {
        bit_depth = 16; color_type = PNG_COLOR_TYPE_GRAY;
    } else if (t == FREEIMG_TYPE_RGB16) {
        bit_depth = 16; color_type = PNG_COLOR_TYPE_RGB;
    } else if (t == FREEIMG_TYPE_RGBA16) {
        bit_depth = 16; color_type = PNG_COLOR_TYPE_RGB_ALPHA;
    } else {
        return 0;
    }

    if (flags & FREEIMG_PNG_Z_NO_COMPRESSION)        zlevel = Z_NO_COMPRESSION;
    else if ((flags & 0x0F) == FREEIMG_PNG_Z_BEST_SPEED) zlevel = Z_BEST_SPEED;
    else if ((flags & 0x0F) == FREEIMG_PNG_Z_BEST_COMPRESSION) zlevel = Z_BEST_COMPRESSION;

    png_ptr = png_create_write_struct_2(PNG_LIBPNG_VER_STRING,
                                        NULL, fi_png_error_cb, fi_png_warn_cb,
                                        NULL, fi_png_malloc_cb, fi_png_free_cb);
    if (png_ptr == NULL) return 0;
    info_ptr = png_create_info_struct(png_ptr);
    if (info_ptr == NULL) {
        png_destroy_write_struct(&png_ptr, NULL);
        return 0;
    }

    if (setjmp(png_jmpbuf(png_ptr)) != 0) {
        g_freeimg_alloc.free_fn(row_ptrs);
        g_freeimg_alloc.free_fn(exif_buf);
        png_destroy_write_struct(&png_ptr, &info_ptr);
        return 0;
    }

    pio.io = io; pio.handle = handle; pio.dib = dib;
    png_set_write_fn(png_ptr, &pio, fi_png_write_cb, fi_png_flush_cb);
    png_set_compression_level(png_ptr, zlevel);

    png_set_IHDR(png_ptr, info_ptr, (png_uint_32)w, (png_uint_32)h,
                 bit_depth, color_type,
                 (flags & FREEIMG_PNG_INTERLACED) ? PNG_INTERLACE_ADAM7 : PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);

    if (color_type == PNG_COLOR_TYPE_PALETTE) {
        png_color pal[256];
        const freeimg_rgbquad *q = freeimg_get_palette(dib);
        unsigned int n = freeimg_get_colors_used(dib), i;
        for (i = 0; i < n && i < 256U; i++) {
            pal[i].red = q[i].red; pal[i].green = q[i].green; pal[i].blue = q[i].blue;
        }
        png_set_PLTE(png_ptr, info_ptr, pal, (int)n);
        if (freeimg_is_transparent(dib) && freeimg_get_transparency_count(dib) > 0U) {
            png_set_tRNS(png_ptr, info_ptr, freeimg_get_transparency_table(dib),
                         (int)freeimg_get_transparency_count(dib), NULL);
        }
    }

    png_set_pHYs(png_ptr, info_ptr,
                 (png_uint_32)freeimg_get_dots_per_meter_x(dib),
                 (png_uint_32)freeimg_get_dots_per_meter_y(dib),
                 PNG_RESOLUTION_METER);

    /* ICC profile */
    {
        freeimg_icc_profile *icc = freeimg_get_icc_profile(dib);
        if (icc != NULL && icc->data != NULL && icc->size > 0U) {
            png_set_iCCP(png_ptr, info_ptr, "ICC Profile", 0,
                         (png_const_bytep)icc->data, (png_uint_32)icc->size);
        }
    }

    /* Write PNG 1.5 eXIf chunk (raw TIFF/EXIF+GPS without "Exif\0\0" prefix) */
    {
        fi_u8 *tmp_exif = NULL;
        if (freeimg_exif_build_profile(dib, 0, &tmp_exif, &exif_len)) {
            png_unknown_chunk unk;
            exif_buf = tmp_exif;
            memset(&unk, 0, sizeof(unk));
            memcpy(unk.name, "eXIf", 5);
            unk.data     = (png_byte *)tmp_exif;
            unk.size     = exif_len;
            unk.location = PNG_HAVE_IHDR;
            png_set_keep_unknown_chunks(png_ptr, PNG_HANDLE_CHUNK_ALWAYS, (const png_byte *)"eXIf\0", 1);
            png_set_unknown_chunks(png_ptr, info_ptr, &unk, 1);
        }
    }

    png_write_info(png_ptr, info_ptr);

#if FREEIMG_COLORORDER == FREEIMG_COLORORDER_BGR
    if (t == FREEIMG_TYPE_BITMAP && (bpp == 24U || bpp == 32U)) {
        png_set_bgr(png_ptr);
    }
#endif
    if (bit_depth == 16 && freeimg_is_little_endian()) {
        png_set_swap(png_ptr);
    }

    row_ptrs = (png_bytep *)g_freeimg_alloc.malloc_fn((size_t)h * sizeof(png_bytep));
    if (row_ptrs == NULL) {
        g_freeimg_alloc.free_fn(exif_buf);
        png_destroy_write_struct(&png_ptr, &info_ptr);
        return 0;
    }
    for (y = 0; y < h; y++) {
        row_ptrs[y] = (png_bytep)freeimg_get_scanline(dib, (int)(h - 1U - y));
    }

    png_write_image(png_ptr, row_ptrs);
    png_write_end(png_ptr, info_ptr);

    g_freeimg_alloc.free_fn(row_ptrs);
    g_freeimg_alloc.free_fn(exif_buf);
    png_destroy_write_struct(&png_ptr, &info_ptr);
    return 1;
}

void fi_init_png(freeimg_plugin *plugin, int format_id)
{
    (void)format_id;
    plugin->format_proc                = fi_png_format;
    plugin->description_proc           = fi_png_desc;
    plugin->extension_proc             = fi_png_ext;
    plugin->mime_proc                  = fi_png_mime;
    plugin->validate_proc              = fi_png_validate;
    plugin->load_proc                  = fi_png_load;
    plugin->save_proc                  = fi_png_save;
    plugin->supports_export_bpp_proc   = fi_png_supports_bpp;
    plugin->supports_export_type_proc  = fi_png_supports_type;
    plugin->supports_icc_profiles_proc = fi_png_supports_icc;
    plugin->supports_no_pixels_proc    = fi_png_supports_nopix;
}
