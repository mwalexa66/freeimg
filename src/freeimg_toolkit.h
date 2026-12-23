/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_toolkit.h
 * @brief Parallelized image manipulation toolkit: 6-filter separable rescaling,
 *        rotation, flipping, color adjustments/LUTs/histograms, channel
 *        extraction/insertion, copy/paste/composite/views/canvas, and lossless
 *        JPEG transformations.
 */

#ifndef FREEIMG_TOOLKIT_H
#define FREEIMG_TOOLKIT_H

#include "freeimg_types.h"
#include "freeimg_io.h"
#include <stdio.h>
#include <wchar.h>

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Parallel Geometry Transforms (Rescale, Rotate, Flip)
 * ========================================================================= */
freeimg_bitmap EXPORT *freeimg_rescale(freeimg_bitmap *dib, int dst_width, int dst_height, freeimg_filter filter);
freeimg_bitmap EXPORT *freeimg_rescale_rect(freeimg_bitmap *dib, int dst_width, int dst_height,
                                            int left, int top, int right, int bottom,
                                            freeimg_filter filter, unsigned int flags);
freeimg_bitmap EXPORT *freeimg_make_thumbnail(freeimg_bitmap *dib, int max_pixel_size, int convert);

freeimg_bitmap EXPORT *freeimg_rotate(freeimg_bitmap *dib, double angle, const void *bkcolor);
freeimg_bitmap EXPORT *freeimg_rotate_ex(freeimg_bitmap *dib, double angle,
                                         double x_shift, double y_shift,
                                         double x_origin, double y_origin, int use_mask);

int EXPORT freeimg_flip_horizontal(freeimg_bitmap *dib);
int EXPORT freeimg_flip_vertical(freeimg_bitmap *dib);

/* =========================================================================
 * Color Adjustments, Curves, LUTs & Histograms
 * ========================================================================= */
int EXPORT freeimg_adjust_curve(freeimg_bitmap *dib, const fi_u8 *lut, freeimg_channel channel);
int EXPORT freeimg_adjust_gamma(freeimg_bitmap *dib, double gamma);
int EXPORT freeimg_adjust_brightness(freeimg_bitmap *dib, double percentage);
int EXPORT freeimg_adjust_contrast(freeimg_bitmap *dib, double percentage);
int EXPORT freeimg_invert(freeimg_bitmap *dib);
int EXPORT freeimg_get_histogram(const freeimg_bitmap *dib, fi_u32 *histo, freeimg_channel channel);
int EXPORT freeimg_get_adjust_colors_lut(fi_u8 *lut, double brightness, double contrast, double gamma, int invert);
int EXPORT freeimg_adjust_colors(freeimg_bitmap *dib, double brightness, double contrast, double gamma, int invert);

unsigned int EXPORT freeimg_apply_color_mapping(freeimg_bitmap *dib,
                                                const freeimg_rgbquad *src_colors,
                                                const freeimg_rgbquad *dst_colors,
                                                unsigned int count,
                                                int ignore_alpha,
                                                int swap);
unsigned int EXPORT freeimg_swap_colors(freeimg_bitmap *dib,
                                        const freeimg_rgbquad *color_a,
                                        const freeimg_rgbquad *color_b,
                                        int ignore_alpha);
unsigned int EXPORT freeimg_apply_palette_index_mapping(freeimg_bitmap *dib,
                                                        const fi_u8 *src_indices,
                                                        const fi_u8 *dst_indices,
                                                        unsigned int count,
                                                        int swap);
unsigned int EXPORT freeimg_swap_palette_indices(freeimg_bitmap *dib,
                                                 const fi_u8 *index_a,
                                                 const fi_u8 *index_b);

/* =========================================================================
 * Channel Extraction / Insertion
 * ========================================================================= */
freeimg_bitmap EXPORT *freeimg_get_channel(freeimg_bitmap *dib, freeimg_channel channel);
int            EXPORT  freeimg_set_channel(freeimg_bitmap *dst, freeimg_bitmap *src, freeimg_channel channel);
freeimg_bitmap EXPORT *freeimg_get_complex_channel(freeimg_bitmap *src, freeimg_channel channel);
int            EXPORT  freeimg_set_complex_channel(freeimg_bitmap *dst, freeimg_bitmap *src, freeimg_channel channel);

/* =========================================================================
 * Copy, Paste, Views, Compositing, Background & Canvas Operations
 * ========================================================================= */
freeimg_bitmap EXPORT *freeimg_copy(freeimg_bitmap *dib, int left, int top, int right, int bottom);
int            EXPORT  freeimg_paste(freeimg_bitmap *dst, freeimg_bitmap *src, int left, int top, int alpha);
freeimg_bitmap EXPORT *freeimg_create_view(freeimg_bitmap *dib, unsigned int left, unsigned int top,
                                           unsigned int right, unsigned int bottom);
freeimg_bitmap EXPORT *freeimg_composite(freeimg_bitmap *fg, int use_file_bkg,
                                         const freeimg_rgbquad *app_bk_color,
                                         freeimg_bitmap *bg);
int            EXPORT  freeimg_premultiply_alpha(freeimg_bitmap *dib);
int            EXPORT  freeimg_fill_background(freeimg_bitmap *dib, const void *color, int options);
freeimg_bitmap EXPORT *freeimg_enlarge_canvas(freeimg_bitmap *src,
                                              int left, int top, int right, int bottom,
                                              const void *color, int options);
freeimg_bitmap EXPORT *freeimg_allocate_ex(int width, int height, int bpp,
                                           const freeimg_rgbquad *color, int options,
                                           const freeimg_rgbquad *palette,
                                           unsigned int red_mask,
                                           unsigned int green_mask,
                                           unsigned int blue_mask);
freeimg_bitmap EXPORT *freeimg_allocate_ex_t(freeimg_type type, int width, int height, int bpp,
                                             const void *color, int options,
                                             const freeimg_rgbquad *palette,
                                             unsigned int red_mask,
                                             unsigned int green_mask,
                                             unsigned int blue_mask);

/* =========================================================================
 * Lossless JPEG Transformations (Narrow, Wide, FILE*, void* Handle, Memory)
 * ========================================================================= */
int EXPORT freeimg_jpeg_transform(const char *src_file, const char *dst_file,
                                  freeimg_jpeg_op operation, int perfect);
int EXPORT freeimg_jpeg_transform_w(const wchar_t *src_file, const wchar_t *dst_file,
                                    freeimg_jpeg_op operation, int perfect);
int EXPORT freeimg_jpeg_crop(const char *src_file, const char *dst_file,
                             int left, int top, int right, int bottom);
int EXPORT freeimg_jpeg_crop_w(const wchar_t *src_file, const wchar_t *dst_file,
                               int left, int top, int right, int bottom);
int EXPORT freeimg_jpeg_transform_from_handle(const freeimg_io *src_io, freeimg_handle src_handle,
                                              const freeimg_io *dst_io, freeimg_handle dst_handle,
                                              freeimg_jpeg_op operation,
                                              int *left, int *top, int *right, int *bottom,
                                              int perfect);
int EXPORT freeimg_jpeg_transform_from_fp(FILE *src_fp, FILE *dst_fp,
                                          freeimg_jpeg_op operation,
                                          int *left, int *top, int *right, int *bottom,
                                          int perfect);
int EXPORT freeimg_jpeg_transform_combined(const char *src_file, const char *dst_file,
                                           freeimg_jpeg_op operation,
                                           int *left, int *top, int *right, int *bottom,
                                           int perfect);
int EXPORT freeimg_jpeg_transform_combined_w(const wchar_t *src_file, const wchar_t *dst_file,
                                             freeimg_jpeg_op operation,
                                             int *left, int *top, int *right, int *bottom,
                                             int perfect);
int EXPORT freeimg_jpeg_transform_combined_from_memory(freeimg_memory *src_stream,
                                                       freeimg_memory *dst_stream,
                                                       freeimg_jpeg_op operation,
                                                       int *left, int *top, int *right, int *bottom,
                                                       int perfect);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_TOOLKIT_H */
