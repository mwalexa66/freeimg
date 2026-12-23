/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_multipage.h
 * @brief Multi-page bitmap container (TIFF, GIF, ICO) with intrusive page
 *        lists, slab-pooled page nodes, and narrow / wide / FILE* / void* /
 *        memory stream support.
 */

#ifndef FREEIMG_MULTIPAGE_H
#define FREEIMG_MULTIPAGE_H

#include "freeimg_types.h"
#include "freeimg_io.h"
#include <stdio.h>
#include <wchar.h>

#ifdef __cplusplus
extern "C" {
#endif

freeimg_multibitmap EXPORT *freeimg_open_multibitmap(freeimg_format fif,
                                                     const char *filename,
                                                     int create_new,
                                                     int read_only,
                                                     int keep_cache_in_memory,
                                                     int flags);

freeimg_multibitmap EXPORT *freeimg_open_multibitmap_w(freeimg_format fif,
                                                       const wchar_t *filename,
                                                       int create_new,
                                                       int read_only,
                                                       int keep_cache_in_memory,
                                                       int flags);

freeimg_multibitmap EXPORT *freeimg_open_multibitmap_from_fp(freeimg_format fif,
                                                             FILE *fp,
                                                             int flags);

freeimg_multibitmap EXPORT *freeimg_open_multibitmap_from_handle(freeimg_format fif,
                                                                 const freeimg_io *io,
                                                                 freeimg_handle handle,
                                                                 int flags);

freeimg_multibitmap EXPORT *freeimg_load_multibitmap_from_memory(freeimg_format fif,
                                                                 freeimg_memory *stream,
                                                                 int flags);

int EXPORT freeimg_save_multibitmap_to_fp(freeimg_format fif,
                                          freeimg_multibitmap *bitmap,
                                          FILE *fp,
                                          int flags);

int EXPORT freeimg_save_multibitmap_to_handle(freeimg_format fif,
                                              freeimg_multibitmap *bitmap,
                                              const freeimg_io *io,
                                              freeimg_handle handle,
                                              int flags);

int EXPORT freeimg_save_multibitmap_to_memory(freeimg_format fif,
                                              freeimg_multibitmap *bitmap,
                                              freeimg_memory *stream,
                                              int flags);

int EXPORT freeimg_close_multibitmap(freeimg_multibitmap *bitmap, int flags);

int             EXPORT  freeimg_get_page_count(const freeimg_multibitmap *bitmap);
void            EXPORT  freeimg_append_page(freeimg_multibitmap *bitmap, freeimg_bitmap *data);
void            EXPORT  freeimg_insert_page(freeimg_multibitmap *bitmap, int page, freeimg_bitmap *data);
void            EXPORT  freeimg_delete_page(freeimg_multibitmap *bitmap, int page);
freeimg_bitmap  EXPORT *freeimg_lock_page(freeimg_multibitmap *bitmap, int page);
void            EXPORT  freeimg_unlock_page(freeimg_multibitmap *bitmap, freeimg_bitmap *data, int changed);
int             EXPORT  freeimg_move_page(freeimg_multibitmap *bitmap, int target, int source);
int             EXPORT  freeimg_get_locked_page_numbers(const freeimg_multibitmap *bitmap, int *pages, int *count);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_MULTIPAGE_H */
