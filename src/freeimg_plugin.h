/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_plugin.h
 * @brief O(1) hash-indexed image format plugin registry, file-type detection,
 *        and unified narrow / wide (@c wchar_t) / @c FILE* / opaque @c void* /
 *        memory / memory-mapped load and save APIs.
 */

#ifndef FREEIMG_PLUGIN_H
#define FREEIMG_PLUGIN_H

#include "freeimg_types.h"
#include "freeimg_io.h"
#include "freeimg_filemap.h"
#include <stdio.h>
#include <wchar.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct freeimg_plugin freeimg_plugin;

typedef const char     *(*freeimg_format_proc)(void);
typedef const char     *(*freeimg_description_proc)(void);
typedef const char     *(*freeimg_extension_list_proc)(void);
typedef const char     *(*freeimg_regexpr_proc)(void);
typedef void           *(*freeimg_open_proc)(const freeimg_io *io, freeimg_handle handle, int read);
typedef void            (*freeimg_close_proc)(const freeimg_io *io, freeimg_handle handle, void *data);
typedef int             (*freeimg_page_count_proc)(const freeimg_io *io, freeimg_handle handle, void *data);
typedef freeimg_bitmap *(*freeimg_load_proc)(const freeimg_io *io, freeimg_handle handle, int page, int flags, void *data);
typedef int             (*freeimg_save_proc)(const freeimg_io *io, freeimg_bitmap *dib, freeimg_handle handle, int page, int flags, void *data);
typedef int             (*freeimg_validate_proc)(const freeimg_io *io, freeimg_handle handle);
typedef const char     *(*freeimg_mime_proc)(void);
typedef int             (*freeimg_supports_export_bpp_proc)(int bpp);
typedef int             (*freeimg_supports_export_type_proc)(freeimg_type type);
typedef int             (*freeimg_supports_icc_proc)(void);
typedef int             (*freeimg_supports_no_pixels_proc)(void);

struct freeimg_plugin {
    freeimg_format_proc               format_proc;
    freeimg_description_proc          description_proc;
    freeimg_extension_list_proc       extension_proc;
    freeimg_regexpr_proc              regexpr_proc;
    freeimg_open_proc                 open_proc;
    freeimg_close_proc                close_proc;
    freeimg_page_count_proc           pagecount_proc;
    freeimg_load_proc                 load_proc;
    freeimg_save_proc                 save_proc;
    freeimg_validate_proc             validate_proc;
    freeimg_mime_proc                 mime_proc;
    freeimg_supports_export_bpp_proc  supports_export_bpp_proc;
    freeimg_supports_export_type_proc supports_export_type_proc;
    freeimg_supports_icc_proc         supports_icc_profiles_proc;
    freeimg_supports_no_pixels_proc   supports_no_pixels_proc;
};

typedef void (*freeimg_init_proc)(freeimg_plugin *plugin, int format_id);

/* =========================================================================
 * Library Init / Shutdown & Plugin Registry
 * ========================================================================= */
void EXPORT freeimg_init(int load_local_plugins_only);
void EXPORT freeimg_shutdown(void);

freeimg_format EXPORT freeimg_register_local_plugin(freeimg_init_proc init_proc,
                                                    const char *format,
                                                    const char *description,
                                                    const char *extension,
                                                    const char *regexpr);

int            EXPORT freeimg_get_fif_count(void);
int            EXPORT freeimg_set_plugin_enabled(freeimg_format fif, int enable);
int            EXPORT freeimg_is_plugin_enabled(freeimg_format fif);
freeimg_format EXPORT freeimg_get_fif_from_format(const char *format);
freeimg_format EXPORT freeimg_get_fif_from_mime(const char *mime);
const char     EXPORT *freeimg_get_format_from_fif(freeimg_format fif);
const char     EXPORT *freeimg_get_fif_extension_list(freeimg_format fif);
const char     EXPORT *freeimg_get_fif_description(freeimg_format fif);
const char     EXPORT *freeimg_get_fif_reg_expr(freeimg_format fif);
const char     EXPORT *freeimg_get_fif_mime_type(freeimg_format fif);
freeimg_format EXPORT freeimg_get_fif_from_filename(const char *filename);
freeimg_format EXPORT freeimg_get_fif_from_filename_w(const wchar_t *filename);
int            EXPORT freeimg_fif_supports_reading(freeimg_format fif);
int            EXPORT freeimg_fif_supports_writing(freeimg_format fif);
int            EXPORT freeimg_fif_supports_export_bpp(freeimg_format fif, int bpp);
int            EXPORT freeimg_fif_supports_export_type(freeimg_format fif, freeimg_type type);
int            EXPORT freeimg_fif_supports_icc_profiles(freeimg_format fif);
int            EXPORT freeimg_fif_supports_no_pixels(freeimg_format fif);

/* =========================================================================
 * File Type Detection & Validation (Narrow, Wide, FILE*, void*, Memory, MMap)
 * ========================================================================= */
freeimg_format EXPORT freeimg_get_file_type(const char *filename, int size);
freeimg_format EXPORT freeimg_get_file_type_w(const wchar_t *filename, int size);
freeimg_format EXPORT freeimg_get_file_type_from_fp(FILE *fp, int size);
freeimg_format EXPORT freeimg_get_file_type_from_handle(const freeimg_io *io, freeimg_handle handle, int size);
freeimg_format EXPORT freeimg_get_file_type_from_memory(freeimg_memory *stream, int size);
freeimg_format EXPORT freeimg_get_file_type_from_mmap(freeimg_filemap *fm, int size);

int EXPORT freeimg_validate(freeimg_format fif, const char *filename);
int EXPORT freeimg_validate_w(freeimg_format fif, const wchar_t *filename);
int EXPORT freeimg_validate_from_fp(freeimg_format fif, FILE *fp);
int EXPORT freeimg_validate_from_handle(freeimg_format fif, const freeimg_io *io, freeimg_handle handle);
int EXPORT freeimg_validate_from_memory(freeimg_format fif, freeimg_memory *stream);
int EXPORT freeimg_validate_from_mmap(freeimg_format fif, freeimg_filemap *fm);

/* =========================================================================
 * High-Speed Load & Save (Zero-Copy MMap, Narrow, Wide, FILE*, void*, Memory)
 * ========================================================================= */
freeimg_bitmap EXPORT *freeimg_load(freeimg_format fif, const char *filename, int flags);
freeimg_bitmap EXPORT *freeimg_load_w(freeimg_format fif, const wchar_t *filename, int flags);
freeimg_bitmap EXPORT *freeimg_load_from_fp(freeimg_format fif, FILE *fp, int flags);
freeimg_bitmap EXPORT *freeimg_load_from_handle(freeimg_format fif, const freeimg_io *io, freeimg_handle handle, int flags);
freeimg_bitmap EXPORT *freeimg_load_from_memory(freeimg_format fif, freeimg_memory *stream, int flags);
freeimg_bitmap EXPORT *freeimg_load_from_mmap(freeimg_format fif, freeimg_filemap *fm, int flags);

/** @brief Auto-detect format and load directly via zero-copy OS memory mapping. */
freeimg_bitmap EXPORT *freeimg_load_auto(const char *filename, int flags);
freeimg_bitmap EXPORT *freeimg_load_auto_w(const wchar_t *filename, int flags);

int EXPORT freeimg_save(freeimg_format fif, freeimg_bitmap *dib, const char *filename, int flags);
int EXPORT freeimg_save_w(freeimg_format fif, freeimg_bitmap *dib, const wchar_t *filename, int flags);
int EXPORT freeimg_save_to_fp(freeimg_format fif, freeimg_bitmap *dib, FILE *fp, int flags);
int EXPORT freeimg_save_to_handle(freeimg_format fif, freeimg_bitmap *dib, const freeimg_io *io, freeimg_handle handle, int flags);
int EXPORT freeimg_save_to_memory(freeimg_format fif, freeimg_bitmap *dib, freeimg_memory *stream, int flags);

/* Internal plugin table accessors for multipage */
const freeimg_plugin *fi_plugin_get(freeimg_format fif);
void                  fi_plugin_ensure_initialized(void);
void                  fi_plugin_registry_shutdown(void);

/* Internal built-in plugin initializers */
void fi_init_bmp(freeimg_plugin *plugin, int format_id);
void fi_init_ico(freeimg_plugin *plugin, int format_id);
void fi_init_jpeg(freeimg_plugin *plugin, int format_id);
void fi_init_jng(freeimg_plugin *plugin, int format_id);
void fi_init_koala(freeimg_plugin *plugin, int format_id);
void fi_init_iff(freeimg_plugin *plugin, int format_id);
void fi_init_mng(freeimg_plugin *plugin, int format_id);
void fi_init_pnm(freeimg_plugin *plugin, int format_id);
void fi_init_pcd(freeimg_plugin *plugin, int format_id);
void fi_init_pcx(freeimg_plugin *plugin, int format_id);
void fi_init_png(freeimg_plugin *plugin, int format_id);
void fi_init_ras(freeimg_plugin *plugin, int format_id);
void fi_init_targa(freeimg_plugin *plugin, int format_id);
void fi_init_tiff(freeimg_plugin *plugin, int format_id);
void fi_init_wbmp(freeimg_plugin *plugin, int format_id);
void fi_init_psd(freeimg_plugin *plugin, int format_id);
void fi_init_cut(freeimg_plugin *plugin, int format_id);
void fi_init_xbm(freeimg_plugin *plugin, int format_id);
void fi_init_xpm(freeimg_plugin *plugin, int format_id);
void fi_init_dds(freeimg_plugin *plugin, int format_id);
void fi_init_gif(freeimg_plugin *plugin, int format_id);
void fi_init_hdr(freeimg_plugin *plugin, int format_id);
void fi_init_g3(freeimg_plugin *plugin, int format_id);
void fi_init_sgi(freeimg_plugin *plugin, int format_id);
void fi_init_exr(freeimg_plugin *plugin, int format_id);
void fi_init_j2k(freeimg_plugin *plugin, int format_id);
void fi_init_jp2(freeimg_plugin *plugin, int format_id);
void fi_init_pfm(freeimg_plugin *plugin, int format_id);
void fi_init_pict(freeimg_plugin *plugin, int format_id);
void fi_init_raw(freeimg_plugin *plugin, int format_id);
void fi_init_webp(freeimg_plugin *plugin, int format_id);
void fi_init_jxr(freeimg_plugin *plugin, int format_id);
void fi_init_avif(freeimg_plugin *plugin, int format_id);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_PLUGIN_H */
