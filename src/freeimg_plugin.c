/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_plugin.c
 * @brief O(1) hash-indexed format plugin registry, signature detection, and
 *        zero-copy memory-mapped / FILE* / void* load and save dispatch.
 */

#include "freeimg_plugin.h"
#include "freeimg_alloc.h"
#include "freeimg_bitmap.h"
#include "freeimg_log.h"
#include "freeimg_thread.h"
#include "core/fi_htab.h"
#include "core/fi_sbuf.h"
#include <string.h>

#define FI_MAX_PLUGINS 64

typedef struct fi_plugin_node {
    freeimg_plugin plugin;
    int            id;
    int            enabled;
    char          *format;
    char          *description;
    char          *extension;
    char          *regexpr;
} fi_plugin_node;

static fi_plugin_node g_plugins[FI_MAX_PLUGINS];
static int            g_plugin_count  = 0;
static int            g_plugin_inited = 0;

/* O(1) lookup tables (case-insensitive string keys -> (void*)(size_t)(id + 1)) */
static fi_htab *g_fmt_hash  = NULL;
static fi_htab *g_mime_hash = NULL;
static fi_htab *g_ext_hash  = NULL;

static void fi_free_hash_key_cb(void *ptr, void *user_ctx)
{
    (void)user_ctx;
    g_freeimg_alloc.free_fn(ptr);
}

static void fi_index_plugin_extensions(int id, const char *exts)
{
    const char *p;
    if (exts == NULL || g_ext_hash == NULL) {
        return;
    }
    p = exts;
    while (*p != '\0') {
        const char *start;
        size_t len;
        char *tok;
        while (*p == ',' || *p == ' ' || *p == '\t') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        start = p;
        while (*p != '\0' && *p != ',' && *p != ' ' && *p != '\t') {
            p++;
        }
        len = (size_t)(p - start);
        if (len > 0) {
            tok = fi_strndup(start, len);
            if (tok != NULL) {
                if (!fi_htab_contains(g_ext_hash, tok)) {
                    if (fi_htab_insert(g_ext_hash, tok, (void *)(size_t)(id + 1), NULL) != 0) {
                        g_freeimg_alloc.free_fn(tok);
                    }
                } else {
                    g_freeimg_alloc.free_fn(tok);
                }
            }
        }
    }
}

static freeimg_format fi_add_plugin_node(freeimg_init_proc init_proc,
                                         const char *format,
                                         const char *description,
                                         const char *extension,
                                         const char *regexpr)
{
    int id;
    fi_plugin_node *node;
    const char *fmt_str;
    const char *ext_str;
    const char *mime_str;

    if (init_proc == NULL || g_plugin_count >= FI_MAX_PLUGINS) {
        return FREEIMG_FIF_UNKNOWN;
    }

    id = g_plugin_count;
    node = &g_plugins[id];
    memset(node, 0, sizeof(*node));
    node->id      = id;
    node->enabled = 1;

    init_proc(&node->plugin, id);

    if (format != NULL) {
        node->format = fi_strdup(format);
    }
    if (description != NULL) {
        node->description = fi_strdup(description);
    }
    if (extension != NULL) {
        node->extension = fi_strdup(extension);
    }
    if (regexpr != NULL) {
        node->regexpr = fi_strdup(regexpr);
    }

    g_plugin_count++;

    fmt_str = (node->format != NULL) ? node->format
              : ((node->plugin.format_proc != NULL) ? node->plugin.format_proc() : NULL);
    if (fmt_str != NULL && g_fmt_hash != NULL) {
        char *k = fi_strdup(fmt_str);
        if (k != NULL) {
            if (fi_htab_insert(g_fmt_hash, k, (void *)(size_t)(id + 1), NULL) != 0) {
                g_freeimg_alloc.free_fn(k);
            }
        }
    }

    mime_str = (node->plugin.mime_proc != NULL) ? node->plugin.mime_proc() : NULL;
    if (mime_str != NULL && g_mime_hash != NULL) {
        char *k = fi_strdup(mime_str);
        if (k != NULL) {
            if (!fi_htab_contains(g_mime_hash, k)) {
                if (fi_htab_insert(g_mime_hash, k, (void *)(size_t)(id + 1), NULL) != 0) {
                    g_freeimg_alloc.free_fn(k);
                }
            } else {
                g_freeimg_alloc.free_fn(k);
            }
        }
    }

    ext_str = (node->extension != NULL) ? node->extension
              : ((node->plugin.extension_proc != NULL) ? node->plugin.extension_proc() : NULL);
    fi_index_plugin_extensions(id, ext_str);

    return (freeimg_format)id;
}

void fi_plugin_ensure_initialized(void)
{
    if (g_plugin_inited) {
        return;
    }
    if (g_freeimg_alloc.malloc_fn == NULL) {
        freeimg_alloc_init();
    }

    g_fmt_hash  = fi_htab_init(67, fi_hash_fnv1a_str_ci, fi_cmp_str_ci);
    g_mime_hash = fi_htab_init(67, fi_hash_fnv1a_str_ci, fi_cmp_str_ci);
    g_ext_hash  = fi_htab_init(131, fi_hash_fnv1a_str_ci, fi_cmp_str_ci);
    g_plugin_count  = 0;
    g_plugin_inited = 1;

    /* Order matches freeimg_format enum exactly (0..36) */
    fi_add_plugin_node(fi_init_bmp,   NULL, NULL, NULL, NULL); /* 0  BMP */
    fi_add_plugin_node(fi_init_ico,   NULL, NULL, NULL, NULL); /* 1  ICO */
    fi_add_plugin_node(fi_init_jpeg,  NULL, NULL, NULL, NULL); /* 2  JPEG */
    fi_add_plugin_node(fi_init_jng,   NULL, NULL, NULL, NULL); /* 3  JNG */
    fi_add_plugin_node(fi_init_koala, NULL, NULL, NULL, NULL); /* 4  KOALA */
    fi_add_plugin_node(fi_init_iff,   NULL, NULL, NULL, NULL); /* 5  LBM/IFF */
    fi_add_plugin_node(fi_init_mng,   NULL, NULL, NULL, NULL); /* 6  MNG */
    fi_add_plugin_node(fi_init_pnm,   "PBM",    "Portable Bitmap (ASCII)",  "pbm", "^P1"); /* 7 */
    fi_add_plugin_node(fi_init_pnm,   "PBMRAW", "Portable Bitmap (RAW)",    "pbm", "^P4"); /* 8 */
    fi_add_plugin_node(fi_init_pcd,   NULL, NULL, NULL, NULL); /* 9  PCD */
    fi_add_plugin_node(fi_init_pcx,   NULL, NULL, NULL, NULL); /* 10 PCX */
    fi_add_plugin_node(fi_init_pnm,   "PGM",    "Portable Greymap (ASCII)", "pgm", "^P2"); /* 11 */
    fi_add_plugin_node(fi_init_pnm,   "PGMRAW", "Portable Greymap (RAW)",   "pgm", "^P5"); /* 12 */
    fi_add_plugin_node(fi_init_png,   NULL, NULL, NULL, NULL); /* 13 PNG */
    fi_add_plugin_node(fi_init_pnm,   "PPM",    "Portable Pixelmap (ASCII)","ppm", "^P3"); /* 14 */
    fi_add_plugin_node(fi_init_pnm,   "PPMRAW", "Portable Pixelmap (RAW)",  "ppm", "^P6"); /* 15 */
    fi_add_plugin_node(fi_init_ras,   NULL, NULL, NULL, NULL); /* 16 RAS */
    fi_add_plugin_node(fi_init_targa, NULL, NULL, NULL, NULL); /* 17 TARGA */
    fi_add_plugin_node(fi_init_tiff,  NULL, NULL, NULL, NULL); /* 18 TIFF */
    fi_add_plugin_node(fi_init_wbmp,  NULL, NULL, NULL, NULL); /* 19 WBMP */
    fi_add_plugin_node(fi_init_psd,   NULL, NULL, NULL, NULL); /* 20 PSD */
    fi_add_plugin_node(fi_init_cut,   NULL, NULL, NULL, NULL); /* 21 CUT */
    fi_add_plugin_node(fi_init_xbm,   NULL, NULL, NULL, NULL); /* 22 XBM */
    fi_add_plugin_node(fi_init_xpm,   NULL, NULL, NULL, NULL); /* 23 XPM */
    fi_add_plugin_node(fi_init_dds,   NULL, NULL, NULL, NULL); /* 24 DDS */
    fi_add_plugin_node(fi_init_gif,   NULL, NULL, NULL, NULL); /* 25 GIF */
    fi_add_plugin_node(fi_init_hdr,   NULL, NULL, NULL, NULL); /* 26 HDR */
    fi_add_plugin_node(fi_init_g3,    NULL, NULL, NULL, NULL); /* 27 FAXG3 */
    fi_add_plugin_node(fi_init_sgi,   NULL, NULL, NULL, NULL); /* 28 SGI */
    fi_add_plugin_node(fi_init_exr,   NULL, NULL, NULL, NULL); /* 29 EXR */
    fi_add_plugin_node(fi_init_j2k,   NULL, NULL, NULL, NULL); /* 30 J2K */
    fi_add_plugin_node(fi_init_jp2,   NULL, NULL, NULL, NULL); /* 31 JP2 */
    fi_add_plugin_node(fi_init_pfm,   NULL, NULL, NULL, NULL); /* 32 PFM */
    fi_add_plugin_node(fi_init_pict,  NULL, NULL, NULL, NULL); /* 33 PICT */
    fi_add_plugin_node(fi_init_raw,   NULL, NULL, NULL, NULL); /* 34 RAW */
    fi_add_plugin_node(fi_init_webp,  NULL, NULL, NULL, NULL); /* 35 WEBP */
    fi_add_plugin_node(fi_init_jxr,   NULL, NULL, NULL, NULL); /* 36 JXR */
    fi_add_plugin_node(fi_init_avif,  NULL, NULL, NULL, NULL); /* 37 AVIF */
}

void fi_plugin_registry_shutdown(void)
{
    int i;
    if (!g_plugin_inited) {
        return;
    }
    for (i = 0; i < g_plugin_count; i++) {
        g_freeimg_alloc.free_fn(g_plugins[i].format);
        g_freeimg_alloc.free_fn(g_plugins[i].description);
        g_freeimg_alloc.free_fn(g_plugins[i].extension);
        g_freeimg_alloc.free_fn(g_plugins[i].regexpr);
    }
    memset(g_plugins, 0, sizeof(g_plugins));
    g_plugin_count = 0;

    if (g_fmt_hash != NULL) {
        fi_htab_kill(g_fmt_hash, fi_free_hash_key_cb, NULL);
        g_fmt_hash = NULL;
    }
    if (g_mime_hash != NULL) {
        fi_htab_kill(g_mime_hash, fi_free_hash_key_cb, NULL);
        g_mime_hash = NULL;
    }
    if (g_ext_hash != NULL) {
        fi_htab_kill(g_ext_hash, fi_free_hash_key_cb, NULL);
        g_ext_hash = NULL;
    }
    g_plugin_inited = 0;
}

static fi_plugin_node *fi_plugin_node_get(freeimg_format fif)
{
    int id = (int)fif;
    fi_plugin_ensure_initialized();
    if (id < 0 || id >= g_plugin_count) {
        return NULL;
    }
    return &g_plugins[id];
}

const freeimg_plugin *fi_plugin_get(freeimg_format fif)
{
    fi_plugin_node *n = fi_plugin_node_get(fif);
    return (n != NULL && n->enabled) ? &n->plugin : NULL;
}

freeimg_format EXPORT freeimg_register_local_plugin(freeimg_init_proc init_proc,
                                                    const char *format,
                                                    const char *description,
                                                    const char *extension,
                                                    const char *regexpr)
{
    fi_plugin_ensure_initialized();
    return fi_add_plugin_node(init_proc, format, description, extension, regexpr);
}

int EXPORT freeimg_get_fif_count(void)
{
    fi_plugin_ensure_initialized();
    return g_plugin_count;
}

int EXPORT freeimg_set_plugin_enabled(freeimg_format fif, int enable)
{
    fi_plugin_node *n = fi_plugin_node_get(fif);
    int prev;
    if (n == NULL) {
        return -1;
    }
    prev = n->enabled;
    n->enabled = enable ? 1 : 0;
    return prev;
}

int EXPORT freeimg_is_plugin_enabled(freeimg_format fif)
{
    fi_plugin_node *n = fi_plugin_node_get(fif);
    return (n != NULL) ? n->enabled : -1;
}

freeimg_format EXPORT freeimg_get_fif_from_format(const char *format)
{
    void *v;
    fi_plugin_ensure_initialized();
    if (format == NULL || g_fmt_hash == NULL) {
        return FREEIMG_FIF_UNKNOWN;
    }
    v = fi_htab_search(g_fmt_hash, format);
    if (v == NULL) {
        return FREEIMG_FIF_UNKNOWN;
    }
    return (freeimg_format)((size_t)v - 1);
}

freeimg_format EXPORT freeimg_get_fif_from_mime(const char *mime)
{
    void *v;
    fi_plugin_ensure_initialized();
    if (mime == NULL || g_mime_hash == NULL) {
        return FREEIMG_FIF_UNKNOWN;
    }
    v = fi_htab_search(g_mime_hash, mime);
    if (v == NULL) {
        return FREEIMG_FIF_UNKNOWN;
    }
    return (freeimg_format)((size_t)v - 1);
}

const char EXPORT *freeimg_get_format_from_fif(freeimg_format fif)
{
    fi_plugin_node *n = fi_plugin_node_get(fif);
    if (n == NULL) {
        return NULL;
    }
    if (n->format != NULL) {
        return n->format;
    }
    return (n->plugin.format_proc != NULL) ? n->plugin.format_proc() : NULL;
}

const char EXPORT *freeimg_get_fif_extension_list(freeimg_format fif)
{
    fi_plugin_node *n = fi_plugin_node_get(fif);
    if (n == NULL) {
        return NULL;
    }
    if (n->extension != NULL) {
        return n->extension;
    }
    return (n->plugin.extension_proc != NULL) ? n->plugin.extension_proc() : NULL;
}

const char EXPORT *freeimg_get_fif_description(freeimg_format fif)
{
    fi_plugin_node *n = fi_plugin_node_get(fif);
    if (n == NULL) {
        return NULL;
    }
    if (n->description != NULL) {
        return n->description;
    }
    return (n->plugin.description_proc != NULL) ? n->plugin.description_proc() : NULL;
}

const char EXPORT *freeimg_get_fif_reg_expr(freeimg_format fif)
{
    fi_plugin_node *n = fi_plugin_node_get(fif);
    if (n == NULL) {
        return NULL;
    }
    if (n->regexpr != NULL) {
        return n->regexpr;
    }
    return (n->plugin.regexpr_proc != NULL) ? n->plugin.regexpr_proc() : NULL;
}

const char EXPORT *freeimg_get_fif_mime_type(freeimg_format fif)
{
    fi_plugin_node *n = fi_plugin_node_get(fif);
    if (n == NULL) {
        return NULL;
    }
    return (n->plugin.mime_proc != NULL) ? n->plugin.mime_proc() : NULL;
}

freeimg_format EXPORT freeimg_get_fif_from_filename(const char *filename)
{
    const char *dot;
    void *v;

    fi_plugin_ensure_initialized();
    if (filename == NULL || g_ext_hash == NULL) {
        return FREEIMG_FIF_UNKNOWN;
    }
    dot = strrchr(filename, '.');
    if (dot == NULL || dot[1] == '\0') {
        return FREEIMG_FIF_UNKNOWN;
    }
    v = fi_htab_search(g_ext_hash, dot + 1);
    if (v == NULL) {
        return FREEIMG_FIF_UNKNOWN;
    }
    return (freeimg_format)((size_t)v - 1);
}

freeimg_format EXPORT freeimg_get_fif_from_filename_w(const wchar_t *filename)
{
    char *utf8;
    freeimg_format fif;
    if (filename == NULL) {
        return FREEIMG_FIF_UNKNOWN;
    }
    utf8 = fi_wchar_to_utf8(filename);
    if (utf8 == NULL) {
        return FREEIMG_FIF_UNKNOWN;
    }
    fif = freeimg_get_fif_from_filename(utf8);
    g_freeimg_alloc.free_fn(utf8);
    return fif;
}

int EXPORT freeimg_fif_supports_reading(freeimg_format fif)
{
    const freeimg_plugin *p = fi_plugin_get(fif);
    return (p != NULL && p->load_proc != NULL) ? 1 : 0;
}

int EXPORT freeimg_fif_supports_writing(freeimg_format fif)
{
    const freeimg_plugin *p = fi_plugin_get(fif);
    return (p != NULL && p->save_proc != NULL) ? 1 : 0;
}

int EXPORT freeimg_fif_supports_export_bpp(freeimg_format fif, int bpp)
{
    const freeimg_plugin *p = fi_plugin_get(fif);
    return (p != NULL && p->supports_export_bpp_proc != NULL)
           ? (p->supports_export_bpp_proc(bpp) ? 1 : 0) : 0;
}

int EXPORT freeimg_fif_supports_export_type(freeimg_format fif, freeimg_type type)
{
    const freeimg_plugin *p = fi_plugin_get(fif);
    return (p != NULL && p->supports_export_type_proc != NULL)
           ? (p->supports_export_type_proc(type) ? 1 : 0) : 0;
}

int EXPORT freeimg_fif_supports_icc_profiles(freeimg_format fif)
{
    const freeimg_plugin *p = fi_plugin_get(fif);
    return (p != NULL && p->supports_icc_profiles_proc != NULL)
           ? (p->supports_icc_profiles_proc() ? 1 : 0) : 0;
}

int EXPORT freeimg_fif_supports_no_pixels(freeimg_format fif)
{
    const freeimg_plugin *p = fi_plugin_get(fif);
    return (p != NULL && p->supports_no_pixels_proc != NULL)
           ? (p->supports_no_pixels_proc() ? 1 : 0) : 0;
}

/* =========================================================================
 * Validation & Format Auto-Detection
 * ========================================================================= */
int EXPORT freeimg_validate_from_handle(freeimg_format fif, const freeimg_io *io, freeimg_handle handle)
{
    const freeimg_plugin *p;
    long tell;
    int valid;

    if (io == NULL || handle == NULL || io->tell_proc == NULL || io->seek_proc == NULL) {
        return 0;
    }
    p = fi_plugin_get(fif);
    if (p == NULL || p->validate_proc == NULL) {
        return 0;
    }
    tell = io->tell_proc(handle);
    valid = p->validate_proc(io, handle) ? 1 : 0;
    io->seek_proc(handle, tell, SEEK_SET);
    return valid;
}

int EXPORT freeimg_validate_from_fp(freeimg_format fif, FILE *fp)
{
    freeimg_io io;
    if (fp == NULL) {
        return 0;
    }
    freeimg_set_default_io(&io);
    return freeimg_validate_from_handle(fif, &io, (freeimg_handle)fp);
}

int EXPORT freeimg_validate_from_memory(freeimg_format fif, freeimg_memory *stream)
{
    freeimg_io io;
    if (stream == NULL) {
        return 0;
    }
    freeimg_set_memory_io(&io);
    return freeimg_validate_from_handle(fif, &io, (freeimg_handle)stream);
}

int EXPORT freeimg_validate_from_mmap(freeimg_format fif, freeimg_filemap *fm)
{
    freeimg_io io;
    if (fm == NULL) {
        return 0;
    }
    freeimg_set_mmap_io(&io);
    return freeimg_validate_from_handle(fif, &io, (freeimg_handle)fm);
}

int EXPORT freeimg_validate(freeimg_format fif, const char *filename)
{
    freeimg_filemap *fm;
    int ok;
    if (filename == NULL) {
        return 0;
    }
    fm = freeimg_mopen(filename);
    if (fm != NULL) {
        ok = freeimg_validate_from_mmap(fif, fm);
        freeimg_mclose(fm);
        return ok;
    }
    {
        FILE *fp = freeimg_open_file(filename, "rb");
        if (fp == NULL) {
            return 0;
        }
        ok = freeimg_validate_from_fp(fif, fp);
        freeimg_close_file(fp);
        return ok;
    }
}

int EXPORT freeimg_validate_w(freeimg_format fif, const wchar_t *filename)
{
    freeimg_filemap *fm;
    int ok;
    if (filename == NULL) {
        return 0;
    }
    fm = freeimg_mopen_w(filename);
    if (fm != NULL) {
        ok = freeimg_validate_from_mmap(fif, fm);
        freeimg_mclose(fm);
        return ok;
    }
    {
        static const wchar_t wmode[3] = { (wchar_t)'r', (wchar_t)'b', (wchar_t)0 };
        FILE *fp = freeimg_open_file_w(filename, wmode);
        if (fp == NULL) {
            return 0;
        }
        ok = freeimg_validate_from_fp(fif, fp);
        freeimg_close_file(fp);
        return ok;
    }
}

freeimg_format EXPORT freeimg_get_file_type_from_handle(const freeimg_io *io,
                                                        freeimg_handle handle,
                                                        int size)
{
    int i;
    (void)size;

    fi_plugin_ensure_initialized();
    if (io == NULL || handle == NULL) {
        return FREEIMG_FIF_UNKNOWN;
    }

    /* Check TIFF-based RAW formats only after non-RAW formats or let RAW check TIFF-EP markers */
    for (i = 0; i < g_plugin_count; i++) {
        if (i == (int)FREEIMG_FIF_TIFF || i == (int)FREEIMG_FIF_RAW) {
            continue;
        }
        if (g_plugins[i].enabled && g_plugins[i].plugin.validate_proc != NULL) {
            if (freeimg_validate_from_handle((freeimg_format)i, io, handle)) {
                return (freeimg_format)i;
            }
        }
    }
    /* Check RAW before generic TIFF because CR2/NEF/DNG/ARW start with TIFF headers */
    if (freeimg_validate_from_handle(FREEIMG_FIF_RAW, io, handle)) {
        return FREEIMG_FIF_RAW;
    }
    if (freeimg_validate_from_handle(FREEIMG_FIF_TIFF, io, handle)) {
        return FREEIMG_FIF_TIFF;
    }
    return FREEIMG_FIF_UNKNOWN;
}

freeimg_format EXPORT freeimg_get_file_type_from_fp(FILE *fp, int size)
{
    freeimg_io io;
    if (fp == NULL) {
        return FREEIMG_FIF_UNKNOWN;
    }
    freeimg_set_default_io(&io);
    return freeimg_get_file_type_from_handle(&io, (freeimg_handle)fp, size);
}

freeimg_format EXPORT freeimg_get_file_type_from_memory(freeimg_memory *stream, int size)
{
    freeimg_io io;
    if (stream == NULL) {
        return FREEIMG_FIF_UNKNOWN;
    }
    freeimg_set_memory_io(&io);
    return freeimg_get_file_type_from_handle(&io, (freeimg_handle)stream, size);
}

freeimg_format EXPORT freeimg_get_file_type_from_mmap(freeimg_filemap *fm, int size)
{
    freeimg_io io;
    if (fm == NULL) {
        return FREEIMG_FIF_UNKNOWN;
    }
    freeimg_set_mmap_io(&io);
    return freeimg_get_file_type_from_handle(&io, (freeimg_handle)fm, size);
}

freeimg_format EXPORT freeimg_get_file_type(const char *filename, int size)
{
    freeimg_filemap *fm;
    freeimg_format fif;
    if (filename == NULL) {
        return FREEIMG_FIF_UNKNOWN;
    }
    fm = freeimg_mopen(filename);
    if (fm != NULL) {
        fif = freeimg_get_file_type_from_mmap(fm, size);
        freeimg_mclose(fm);
        return fif;
    }
    {
        FILE *fp = freeimg_open_file(filename, "rb");
        if (fp == NULL) {
            return FREEIMG_FIF_UNKNOWN;
        }
        fif = freeimg_get_file_type_from_fp(fp, size);
        freeimg_close_file(fp);
        return fif;
    }
}

freeimg_format EXPORT freeimg_get_file_type_w(const wchar_t *filename, int size)
{
    freeimg_filemap *fm;
    freeimg_format fif;
    if (filename == NULL) {
        return FREEIMG_FIF_UNKNOWN;
    }
    fm = freeimg_mopen_w(filename);
    if (fm != NULL) {
        fif = freeimg_get_file_type_from_mmap(fm, size);
        freeimg_mclose(fm);
        return fif;
    }
    {
        static const wchar_t wmode[3] = { (wchar_t)'r', (wchar_t)'b', (wchar_t)0 };
        FILE *fp = freeimg_open_file_w(filename, wmode);
        if (fp == NULL) {
            return FREEIMG_FIF_UNKNOWN;
        }
        fif = freeimg_get_file_type_from_fp(fp, size);
        freeimg_close_file(fp);
        return fif;
    }
}

/* =========================================================================
 * Load & Save Dispatch (Zero-Copy MMap Preferred on Files)
 * ========================================================================= */
freeimg_bitmap EXPORT *freeimg_load_from_handle(freeimg_format fif,
                                                const freeimg_io *io,
                                                freeimg_handle handle,
                                                int flags)
{
    const freeimg_plugin *p;
    void *data = NULL;
    freeimg_bitmap *dib;

    if (io == NULL || handle == NULL) {
        return NULL;
    }
    if (fif == FREEIMG_FIF_UNKNOWN) {
        fif = freeimg_get_file_type_from_handle(io, handle, 0);
        if (fif == FREEIMG_FIF_UNKNOWN) {
            return NULL;
        }
    }
    p = fi_plugin_get(fif);
    if (p == NULL || p->load_proc == NULL) {
        return NULL;
    }

    if (p->open_proc != NULL) {
        data = p->open_proc(io, handle, 1);
    }
    dib = p->load_proc(io, handle, -1, flags, data);
    if (p->close_proc != NULL) {
        p->close_proc(io, handle, data);
    }
    return dib;
}

freeimg_bitmap EXPORT *freeimg_load_from_fp(freeimg_format fif, FILE *fp, int flags)
{
    freeimg_io io;
    if (fp == NULL) {
        return NULL;
    }
    freeimg_set_default_io(&io);
    return freeimg_load_from_handle(fif, &io, (freeimg_handle)fp, flags);
}

freeimg_bitmap EXPORT *freeimg_load_from_memory(freeimg_format fif, freeimg_memory *stream, int flags)
{
    freeimg_io io;
    if (stream == NULL) {
        return NULL;
    }
    freeimg_set_memory_io(&io);
    return freeimg_load_from_handle(fif, &io, (freeimg_handle)stream, flags);
}

freeimg_bitmap EXPORT *freeimg_load_from_mmap(freeimg_format fif, freeimg_filemap *fm, int flags)
{
    freeimg_io io;
    if (fm == NULL) {
        return NULL;
    }
    freeimg_set_mmap_io(&io);
    return freeimg_load_from_handle(fif, &io, (freeimg_handle)fm, flags);
}

freeimg_bitmap EXPORT *freeimg_load(freeimg_format fif, const char *filename, int flags)
{
    freeimg_filemap *fm;
    freeimg_bitmap *dib;

    if (filename == NULL) {
        return NULL;
    }

    /* Fast path: OS zero-copy memory-mapped I/O */
    fm = freeimg_mopen(filename);
    if (fm != NULL && freeimg_msize(fm) > 0) {
        if (fif == FREEIMG_FIF_UNKNOWN) {
            fif = freeimg_get_file_type_from_mmap(fm, 0);
            if (fif == FREEIMG_FIF_UNKNOWN) {
                fif = freeimg_get_fif_from_filename(filename);
            }
        }
        dib = freeimg_load_from_mmap(fif, fm, flags);
        freeimg_mclose(fm);
        return dib;
    }
    if (fm != NULL) {
        freeimg_mclose(fm);
    }

    /* Fallback to buffered FILE* */
    {
        FILE *fp = freeimg_open_file(filename, "rb");
        if (fp == NULL) {
            return NULL;
        }
        if (fif == FREEIMG_FIF_UNKNOWN) {
            fif = freeimg_get_file_type_from_fp(fp, 0);
            if (fif == FREEIMG_FIF_UNKNOWN) {
                fif = freeimg_get_fif_from_filename(filename);
            }
        }
        dib = freeimg_load_from_fp(fif, fp, flags);
        freeimg_close_file(fp);
        return dib;
    }
}

freeimg_bitmap EXPORT *freeimg_load_w(freeimg_format fif, const wchar_t *filename, int flags)
{
    freeimg_filemap *fm;
    freeimg_bitmap *dib;

    if (filename == NULL) {
        return NULL;
    }

    fm = freeimg_mopen_w(filename);
    if (fm != NULL && freeimg_msize(fm) > 0) {
        if (fif == FREEIMG_FIF_UNKNOWN) {
            fif = freeimg_get_file_type_from_mmap(fm, 0);
            if (fif == FREEIMG_FIF_UNKNOWN) {
                fif = freeimg_get_fif_from_filename_w(filename);
            }
        }
        dib = freeimg_load_from_mmap(fif, fm, flags);
        freeimg_mclose(fm);
        return dib;
    }
    if (fm != NULL) {
        freeimg_mclose(fm);
    }

    {
        static const wchar_t wmode[3] = { (wchar_t)'r', (wchar_t)'b', (wchar_t)0 };
        FILE *fp = freeimg_open_file_w(filename, wmode);
        if (fp == NULL) {
            return NULL;
        }
        if (fif == FREEIMG_FIF_UNKNOWN) {
            fif = freeimg_get_file_type_from_fp(fp, 0);
            if (fif == FREEIMG_FIF_UNKNOWN) {
                fif = freeimg_get_fif_from_filename_w(filename);
            }
        }
        dib = freeimg_load_from_fp(fif, fp, flags);
        freeimg_close_file(fp);
        return dib;
    }
}

freeimg_bitmap EXPORT *freeimg_load_auto(const char *filename, int flags)
{
    return freeimg_load(FREEIMG_FIF_UNKNOWN, filename, flags);
}

freeimg_bitmap EXPORT *freeimg_load_auto_w(const wchar_t *filename, int flags)
{
    return freeimg_load_w(FREEIMG_FIF_UNKNOWN, filename, flags);
}

int EXPORT freeimg_save_to_handle(freeimg_format fif, freeimg_bitmap *dib,
                                  const freeimg_io *io, freeimg_handle handle, int flags)
{
    const freeimg_plugin *p;
    void *data = NULL;
    int ok;

    if (dib == NULL || io == NULL || handle == NULL) {
        return 0;
    }
    p = fi_plugin_get(fif);
    if (p == NULL || p->save_proc == NULL) {
        return 0;
    }
    if (p->open_proc != NULL) {
        data = p->open_proc(io, handle, 0);
    }
    ok = p->save_proc(io, dib, handle, -1, flags, data) ? 1 : 0;
    if (p->close_proc != NULL) {
        p->close_proc(io, handle, data);
    }
    return ok;
}

int EXPORT freeimg_save_to_fp(freeimg_format fif, freeimg_bitmap *dib, FILE *fp, int flags)
{
    freeimg_io io;
    if (fp == NULL) {
        return 0;
    }
    freeimg_set_default_io(&io);
    return freeimg_save_to_handle(fif, dib, &io, (freeimg_handle)fp, flags);
}

int EXPORT freeimg_save_to_memory(freeimg_format fif, freeimg_bitmap *dib,
                                  freeimg_memory *stream, int flags)
{
    freeimg_io io;
    if (stream == NULL) {
        return 0;
    }
    freeimg_set_memory_io(&io);
    return freeimg_save_to_handle(fif, dib, &io, (freeimg_handle)stream, flags);
}

int EXPORT freeimg_save(freeimg_format fif, freeimg_bitmap *dib, const char *filename, int flags)
{
    FILE *fp;
    int ok;
    if (dib == NULL || filename == NULL) {
        return 0;
    }
    fp = freeimg_create_file(filename);
    if (fp == NULL) {
        return 0;
    }
    ok = freeimg_save_to_fp(fif, dib, fp, flags);
    freeimg_close_file(fp);
    return ok;
}

int EXPORT freeimg_save_w(freeimg_format fif, freeimg_bitmap *dib, const wchar_t *filename, int flags)
{
    FILE *fp;
    int ok;
    if (dib == NULL || filename == NULL) {
        return 0;
    }
    fp = freeimg_create_file_w(filename);
    if (fp == NULL) {
        return 0;
    }
    ok = freeimg_save_to_fp(fif, dib, fp, flags);
    freeimg_close_file(fp);
    return ok;
}
