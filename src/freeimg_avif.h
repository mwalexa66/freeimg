/******************************************************************************
 * MIT License
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 ******************************************************************************/

/**
 * @file freeimg_avif.h
 * @brief Pure ANSI C89 ISOBMFF / MIAF AVIF container demuxer, muxer, and
 *        high-speed 8/10/12-bit YUV/GBR color conversion helpers.
 */

#ifndef FREEIMG_AVIF_H
#define FREEIMG_AVIF_H

#include "freeimg_types.h"
#include "freeimg_io.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Single owned or borrowed binary slice for an AVIF item payload. */
typedef struct fi_avif_blob {
    fi_u8 *data;
    size_t size;
} fi_avif_blob;

/** @brief Extracted primary or auxiliary (alpha) image item (single or tiled grid). */
typedef struct fi_avif_plane_item {
    int           present;
    int           is_grid;
    fi_u32        grid_rows;
    fi_u32        grid_cols;
    fi_u32        output_w;
    fi_u32        output_h;
    fi_avif_blob *tiles;     /* Array of tile_count AV1 OBU blobs */
    size_t        tile_count;
} fi_avif_plane_item;

/** @brief Clean aperture (clap) crop rectangle in pixels. */
typedef struct fi_avif_clap {
    int present;
    int width;
    int height;
    int x_off;
    int y_off;
} fi_avif_clap;

/** @brief Complete demuxed AVIF container description. */
typedef struct fi_avif_container {
    fi_u32             width;
    fi_u32             height;
    fi_u8              bit_depth;
    int                has_alpha;
    int                alpha_premultiplied;
    int                is_monochrome;

    /* CICP (colr nclx) values (2 = unspecified) */
    fi_u16             color_primaries;
    fi_u16             transfer_chars;
    fi_u16             matrix_coeffs;
    int                full_range;
    int                has_nclx;

    /* Geometric transforms (applied in MIAF order: clap -> irot -> imir) */
    fi_avif_clap       clap;
    int                irot_angle; /* 0, 90, 180, 270 CCW */
    int                imir_axis;  /* -1 = none, 0 = vertical (top-bottom), 1 = horizontal (left-right) */

    fi_avif_plane_item color;
    fi_avif_plane_item alpha;

    /* Optional metadata payloads */
    fi_avif_blob       icc;
    fi_avif_blob       exif;       /* Raw TIFF header bytes (II* / MM*) ready for freeimg_exif_read_profile */
    fi_avif_blob       xmp;
} fi_avif_container;

/** @brief Input parameters for writing a MIAF-compliant AVIF container. */
typedef struct fi_avif_mux_params {
    fi_u32       width;
    fi_u32       height;
    fi_u8        bit_depth;          /* 8, 10, or 12 */
    fi_u8        seq_profile;        /* 0 (4:2:0 / 4:0:0), 1 (4:4:4), 2 (4:2:2 / 12-bit) */
    fi_u8        seq_level_idx;      /* e.g. 0..13 */
    int          monochrome;
    int          subsample_x;        /* 1 for 4:2:0 / 4:2:2, 0 for 4:4:4 */
    int          subsample_y;        /* 1 for 4:2:0, 0 for 4:4:4 / 4:2:2 */
    fi_u16       color_primaries;    /* 1 = BT.709 */
    fi_u16       transfer_chars;     /* 13 = sRGB */
    fi_u16       matrix_coeffs;      /* 0 = Identity (RGB), 1 = BT.709, 6 = BT.601 */
    int          full_range;

    const fi_u8 *color_obu;
    size_t       color_obu_size;

    const fi_u8 *alpha_obu;          /* Optional auxiliary alpha AV1 OBU payload */
    size_t       alpha_obu_size;

    const fi_u8 *icc_data;           /* Optional ICC profile bytes */
    size_t       icc_size;

    const fi_u8 *exif_tiff_data;     /* Optional TIFF EXIF/GPS blob (II* / MM*) */
    size_t       exif_tiff_size;

    const fi_u8 *xmp_data;           /* Optional XMP UTF-8 XML bytes */
    size_t       xmp_size;
} fi_avif_mux_params;

/** @brief Validate whether an input stream is an AVIF ISOBMFF container. */
int fi_avif_validate_stream(const freeimg_io *io, freeimg_handle handle);

/** @brief Demux an in-memory AVIF file into @p out. Free with fi_avif_container_free. */
int fi_avif_demux(const fi_u8 *buf, size_t len, fi_avif_container *out);

/** @brief Release all memory owned by @p c. */
void fi_avif_container_free(fi_avif_container *c);

/** @brief Mux AV1 OBU payloads + optional alpha/ICC/EXIF/XMP into an AVIF stream. */
int fi_avif_mux(const freeimg_io *io, freeimg_handle handle, const fi_avif_mux_params *p);

/**
 * @brief Convert decoded planar YUV / Identity-GBR / Monochrome planes (8/10/12-bit)
 *        plus optional alpha plane into a newly allocated ::freeimg_bitmap.
 *
 * @param y_plane   Plane 0 bytes (uint8_t* for bpc==8, uint16_t* for bpc>8).
 * @param u_plane   Plane 1 bytes (NULL if monochrome).
 * @param v_plane   Plane 2 bytes (NULL if monochrome).
 * @param y_stride  Row stride in bytes of plane 0.
 * @param uv_stride Row stride in bytes of planes 1 & 2.
 * @param a_plane   Optional alpha plane bytes (same bpc as color, or NULL).
 * @param a_stride  Row stride in bytes of alpha plane.
 * @param a_bpc     Bit depth of alpha plane (8/10/12).
 * @param width     Image width in pixels.
 * @param height    Image height in pixels.
 * @param bpc       Color bit depth (8, 10, or 12).
 * @param layout    0 = 4:0:0, 1 = 4:2:0, 2 = 4:2:2, 3 = 4:4:4.
 * @param matrix    CICP matrix coefficients (0=Identity GBR, 1=BT.709, 5/6=BT.601, 9=BT.2020).
 * @param full_range Non-zero for full range [0..max], 0 for studio/limited range.
 * @param premul    Non-zero if RGB was premultiplied by alpha.
 */
freeimg_bitmap *fi_avif_planes_to_bitmap(const fi_u8 *y_plane, const fi_u8 *u_plane, const fi_u8 *v_plane,
                                         size_t y_stride, size_t uv_stride,
                                         const fi_u8 *a_plane, size_t a_stride, int a_bpc,
                                         int width, int height, int bpc, int layout,
                                         int matrix, int full_range, int premul);

/**
 * @brief Convert a ::freeimg_bitmap into planar 8-bit or 10-bit buffers for AV1 encoding.
 *        Allocates @p out_y, optional @p out_u, @p out_v, optional @p out_a via g_freeimg_alloc.
 */
int fi_avif_bitmap_to_planes(freeimg_bitmap *dib, int lossless, int subsample_420,
                             int *out_bpc, int *out_layout, int *out_matrix,
                             fi_u16 **out_y, fi_u16 **out_u, fi_u16 **out_v, fi_u16 **out_a,
                             int *out_uv_w, int *out_uv_h);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_AVIF_H */
