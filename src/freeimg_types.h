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
 * @file freeimg_types.h
 * @brief Core portable ANSI C89 scalar types, pixel structures, enumerations,
 *        codec flags, and symbol-export macros for @c freeimg.
 */

#ifndef FREEIMG_TYPES_H
#define FREEIMG_TYPES_H

#include <stddef.h>
#include <limits.h>
#include <wchar.h>

/* =========================================================================
 * Symbol Export Visibility Macro (matches libdglib convention)
 * ========================================================================= */
#ifndef EXPORT
#  if defined(_WIN32) || defined(__CYGWIN__)
#    define EXPORT __declspec(dllexport)
#  elif defined(__GNUC__) && __GNUC__ >= 4
#    define EXPORT __attribute__((visibility("default")))
#  else
#    define EXPORT
#  endif
#endif

/* =========================================================================
 * Library Version Constants
 * ========================================================================= */
#define FREEIMG_MAJOR_VERSION   1
#define FREEIMG_MINOR_VERSION   0
#define FREEIMG_RELEASE_SERIAL  0

/* =========================================================================
 * Portable Strict ANSI C89 Exact-Width Integer Types
 * ========================================================================= */
typedef unsigned char   fi_u8;
typedef signed char     fi_i8;
typedef unsigned short  fi_u16;
typedef short           fi_i16;

#if defined(_MSC_VER) && _MSC_VER >= 1300
typedef unsigned __int32 fi_u32;
typedef signed   __int32 fi_i32;
typedef unsigned __int64 fi_u64;
typedef signed   __int64 fi_i64;
#else
#  if UINT_MAX == 0xFFFFFFFFUL
typedef unsigned int    fi_u32;
typedef int             fi_i32;
#  else
typedef unsigned long   fi_u32;
typedef long            fi_i32;
#  endif
#  if defined(ULONG_MAX) && (ULONG_MAX > 0xFFFFFFFFUL)
typedef unsigned long   fi_u64;
typedef long            fi_i64;
#  elif defined(__GNUC__)
__extension__ typedef unsigned long long fi_u64;
__extension__ typedef long long          fi_i64;
#  else
typedef unsigned long   fi_u64;
typedef long            fi_i64;
#  endif
#endif

/* =========================================================================
 * Byte-Order Detection & Pixel Channel Layouts
 * ========================================================================= */
#if defined(__BIG_ENDIAN__) || defined(_BIG_ENDIAN) || \
    (defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__) && \
     (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__))
#  define FREEIMG_BIGENDIAN 1
#endif

#ifndef FREEIMG_COLORORDER_BGR
#  define FREEIMG_COLORORDER_BGR 0
#  define FREEIMG_COLORORDER_RGB 1
#endif

#ifndef FREEIMG_COLORORDER
#  if defined(FREEIMG_BIGENDIAN)
#    define FREEIMG_COLORORDER FREEIMG_COLORORDER_RGB
#  else
#    define FREEIMG_COLORORDER FREEIMG_COLORORDER_BGR
#  endif
#endif

#if FREEIMG_COLORORDER == FREEIMG_COLORORDER_BGR
#  define FREEIMG_RGBA_RED         2
#  define FREEIMG_RGBA_GREEN       1
#  define FREEIMG_RGBA_BLUE        0
#  define FREEIMG_RGBA_ALPHA       3
#  define FREEIMG_RGBA_RED_MASK    0x00FF0000UL
#  define FREEIMG_RGBA_GREEN_MASK  0x0000FF00UL
#  define FREEIMG_RGBA_BLUE_MASK   0x000000FFUL
#  define FREEIMG_RGBA_ALPHA_MASK  0xFF000000UL
#  define FREEIMG_RGBA_RED_SHIFT   16
#  define FREEIMG_RGBA_GREEN_SHIFT 8
#  define FREEIMG_RGBA_BLUE_SHIFT  0
#  define FREEIMG_RGBA_ALPHA_SHIFT 24
#else
#  define FREEIMG_RGBA_RED         0
#  define FREEIMG_RGBA_GREEN       1
#  define FREEIMG_RGBA_BLUE        2
#  define FREEIMG_RGBA_ALPHA       3
#  define FREEIMG_RGBA_RED_MASK    0x000000FFUL
#  define FREEIMG_RGBA_GREEN_MASK  0x0000FF00UL
#  define FREEIMG_RGBA_BLUE_MASK   0x00FF0000UL
#  define FREEIMG_RGBA_ALPHA_MASK  0xFF000000UL
#  define FREEIMG_RGBA_RED_SHIFT   0
#  define FREEIMG_RGBA_GREEN_SHIFT 8
#  define FREEIMG_RGBA_BLUE_SHIFT  16
#  define FREEIMG_RGBA_ALPHA_SHIFT 24
#endif

#define FREEIMG_RGBA_RGB_MASK \
    (FREEIMG_RGBA_RED_MASK | FREEIMG_RGBA_GREEN_MASK | FREEIMG_RGBA_BLUE_MASK)

/* 16-bit 555 and 565 channel masks and shifts */
#define FREEIMG_16_555_RED_MASK    0x7C00U
#define FREEIMG_16_555_GREEN_MASK  0x03E0U
#define FREEIMG_16_555_BLUE_MASK   0x001FU
#define FREEIMG_16_555_RED_SHIFT   10
#define FREEIMG_16_555_GREEN_SHIFT 5
#define FREEIMG_16_555_BLUE_SHIFT  0

#define FREEIMG_16_565_RED_MASK    0xF800U
#define FREEIMG_16_565_GREEN_MASK  0x07E0U
#define FREEIMG_16_565_BLUE_MASK   0x001FU
#define FREEIMG_16_565_RED_SHIFT   11
#define FREEIMG_16_565_GREEN_SHIFT 5
#define FREEIMG_16_565_BLUE_SHIFT  0

/* =========================================================================
 * Pixel & Portable DIB Header Structures
 * ========================================================================= */

/** @brief 32-bit BGRA/RGBA palette or pixel entry. */
typedef struct freeimg_rgbquad {
#if FREEIMG_COLORORDER == FREEIMG_COLORORDER_BGR
    fi_u8 blue;
    fi_u8 green;
    fi_u8 red;
#else
    fi_u8 red;
    fi_u8 green;
    fi_u8 blue;
#endif
    fi_u8 reserved;
} freeimg_rgbquad;

/** @brief 24-bit BGR/RGB pixel entry. */
typedef struct freeimg_rgbtriple {
#if FREEIMG_COLORORDER == FREEIMG_COLORORDER_BGR
    fi_u8 blue;
    fi_u8 green;
    fi_u8 red;
#else
    fi_u8 red;
    fi_u8 green;
    fi_u8 blue;
#endif
} freeimg_rgbtriple;

/** @brief 48-bit unsigned 16-bit-per-channel RGB pixel. */
typedef struct freeimg_rgb16 {
    fi_u16 red;
    fi_u16 green;
    fi_u16 blue;
} freeimg_rgb16;

/** @brief 64-bit unsigned 16-bit-per-channel RGBA pixel. */
typedef struct freeimg_rgba16 {
    fi_u16 red;
    fi_u16 green;
    fi_u16 blue;
    fi_u16 alpha;
} freeimg_rgba16;

/** @brief 96-bit 32-bit float-per-channel RGB pixel. */
typedef struct freeimg_rgbf {
    float red;
    float green;
    float blue;
} freeimg_rgbf;

/** @brief 128-bit 32-bit float-per-channel RGBA pixel. */
typedef struct freeimg_rgbaf {
    float red;
    float green;
    float blue;
    float alpha;
} freeimg_rgbaf;

/** @brief 128-bit double-precision complex pixel. */
typedef struct freeimg_complex {
    double r; /**< Real component. */
    double i; /**< Imaginary component. */
} freeimg_complex;

/** @brief Portable Windows-compatible DIB information header (40 bytes). */
typedef struct freeimg_bitmapinfoheader {
    fi_u32 size;
    fi_i32 width;
    fi_i32 height;
    fi_u16 planes;
    fi_u16 bit_count;
    fi_u32 compression;
    fi_u32 size_image;
    fi_i32 x_pels_per_meter;
    fi_i32 y_pels_per_meter;
    fi_u32 clr_used;
    fi_u32 clr_important;
} freeimg_bitmapinfoheader;

/** @brief Portable DIB header plus leading palette entry. */
typedef struct freeimg_bitmapinfo {
    freeimg_bitmapinfoheader header;
    freeimg_rgbquad          colors[1];
} freeimg_bitmapinfo;

/* ICC profile flags */
#define FREEIMG_ICC_DEFAULT 0x00U
#define FREEIMG_ICC_COLOR_IS_CMYK 0x01U

/** @brief Embedded ICC color profile descriptor. */
typedef struct freeimg_icc_profile {
    fi_u16 flags; /**< Profile info flags (FREEIMG_ICC_*). */
    fi_u32 size;  /**< Byte length of @c data. */
    void  *data;  /**< Raw ICC profile bytes (NULL if absent). */
} freeimg_icc_profile;

/* =========================================================================
 * Opaque Core Handles
 * ========================================================================= */
typedef struct freeimg_bitmap        freeimg_bitmap;
typedef struct freeimg_multibitmap   freeimg_multibitmap;
typedef struct freeimg_memory        freeimg_memory;
typedef struct freeimg_tag           freeimg_tag;
typedef struct freeimg_metadata_iter freeimg_metadata_iter;
typedef struct freeimg_filemap       freeimg_filemap;
typedef struct freeimg_threadpool    freeimg_threadpool;
typedef struct freeimg_cache         freeimg_cache;
typedef struct freeimg_prefetch      freeimg_prefetch;

/* =========================================================================
 * Enumerations
 * ========================================================================= */

/** @brief Supported image file formats (ordered identically to FreeImage 3.18). */
typedef enum freeimg_format {
    FREEIMG_FIF_UNKNOWN = -1,
    FREEIMG_FIF_BMP     = 0,
    FREEIMG_FIF_ICO     = 1,
    FREEIMG_FIF_JPEG    = 2,
    FREEIMG_FIF_JNG     = 3,
    FREEIMG_FIF_KOALA   = 4,
    FREEIMG_FIF_LBM     = 5,
    FREEIMG_FIF_IFF     = FREEIMG_FIF_LBM,
    FREEIMG_FIF_MNG     = 6,
    FREEIMG_FIF_PBM     = 7,
    FREEIMG_FIF_PBMRAW  = 8,
    FREEIMG_FIF_PCD     = 9,
    FREEIMG_FIF_PCX     = 10,
    FREEIMG_FIF_PGM     = 11,
    FREEIMG_FIF_PGMRAW  = 12,
    FREEIMG_FIF_PNG     = 13,
    FREEIMG_FIF_PPM     = 14,
    FREEIMG_FIF_PPMRAW  = 15,
    FREEIMG_FIF_RAS     = 16,
    FREEIMG_FIF_TARGA   = 17,
    FREEIMG_FIF_TIFF    = 18,
    FREEIMG_FIF_WBMP    = 19,
    FREEIMG_FIF_PSD     = 20,
    FREEIMG_FIF_CUT     = 21,
    FREEIMG_FIF_XBM     = 22,
    FREEIMG_FIF_XPM     = 23,
    FREEIMG_FIF_DDS     = 24,
    FREEIMG_FIF_GIF     = 25,
    FREEIMG_FIF_HDR     = 26,
    FREEIMG_FIF_FAXG3   = 27,
    FREEIMG_FIF_SGI     = 28,
    FREEIMG_FIF_EXR     = 29,
    FREEIMG_FIF_J2K     = 30,
    FREEIMG_FIF_JP2     = 31,
    FREEIMG_FIF_PFM     = 32,
    FREEIMG_FIF_PICT    = 33,
    FREEIMG_FIF_RAW     = 34,
    FREEIMG_FIF_WEBP    = 35,
    FREEIMG_FIF_JXR     = 36,
    FREEIMG_FIF_AVIF    = 37
} freeimg_format;

/** @brief Pixel data type stored in a ::freeimg_bitmap. */
typedef enum freeimg_type {
    FREEIMG_TYPE_UNKNOWN = 0,
    FREEIMG_TYPE_BITMAP  = 1,
    FREEIMG_TYPE_UINT16  = 2,
    FREEIMG_TYPE_INT16   = 3,
    FREEIMG_TYPE_UINT32  = 4,
    FREEIMG_TYPE_INT32   = 5,
    FREEIMG_TYPE_FLOAT   = 6,
    FREEIMG_TYPE_DOUBLE  = 7,
    FREEIMG_TYPE_COMPLEX = 8,
    FREEIMG_TYPE_RGB16   = 9,
    FREEIMG_TYPE_RGBA16  = 10,
    FREEIMG_TYPE_RGBF    = 11,
    FREEIMG_TYPE_RGBAF   = 12
} freeimg_type;

/** @brief Color classification of a ::freeimg_bitmap. */
typedef enum freeimg_color_type {
    FREEIMG_COLOR_MINISWHITE = 0,
    FREEIMG_COLOR_MINISBLACK = 1,
    FREEIMG_COLOR_RGB        = 2,
    FREEIMG_COLOR_PALETTE    = 3,
    FREEIMG_COLOR_RGBALPHA   = 4,
    FREEIMG_COLOR_CMYK       = 5
} freeimg_color_type;

/** @brief Color quantization algorithms for 24-bit to 8-bit conversion. */
typedef enum freeimg_quantize {
    FREEIMG_QUANT_WU  = 0, /**< Xiaolin Wu color quantizer. */
    FREEIMG_QUANT_NN  = 1, /**< NeuQuant neural-net color quantizer. */
    FREEIMG_QUANT_LFP = 2  /**< Lossless Fast Pseudo-Quantization (<= 256 colors). */
} freeimg_quantize;

/** @brief Dithering / halftoning algorithms. */
typedef enum freeimg_dither_algo {
    FREEIMG_DITHER_FS          = 0, /**< Floyd-Steinberg error diffusion. */
    FREEIMG_DITHER_BAYER4X4    = 1, /**< Bayer 4x4 ordered dispersed dot. */
    FREEIMG_DITHER_BAYER8X8    = 2, /**< Bayer 8x8 ordered dispersed dot. */
    FREEIMG_DITHER_CLUSTER6X6  = 3, /**< 6x6 clustered dot. */
    FREEIMG_DITHER_CLUSTER8X8  = 4, /**< 8x8 clustered dot. */
    FREEIMG_DITHER_CLUSTER16X16 = 5, /**< 16x16 clustered dot. */
    FREEIMG_DITHER_BAYER16X16  = 6  /**< Bayer 16x16 ordered dispersed dot. */
} freeimg_dither_algo;

/** @brief Lossless JPEG transformation operations. */
typedef enum freeimg_jpeg_op {
    FREEIMG_JPEG_OP_NONE       = 0,
    FREEIMG_JPEG_OP_FLIP_H     = 1,
    FREEIMG_JPEG_OP_FLIP_V     = 2,
    FREEIMG_JPEG_OP_TRANSPOSE  = 3,
    FREEIMG_JPEG_OP_TRANSVERSE = 4,
    FREEIMG_JPEG_OP_ROTATE_90  = 5,
    FREEIMG_JPEG_OP_ROTATE_180 = 6,
    FREEIMG_JPEG_OP_ROTATE_270 = 7
} freeimg_jpeg_op;

/** @brief HDR tone mapping operators. */
typedef enum freeimg_tmo {
    FREEIMG_TMO_DRAGO03    = 0,
    FREEIMG_TMO_REINHARD05 = 1,
    FREEIMG_TMO_FATTAL02   = 2
} freeimg_tmo;

/** @brief Resampling filter kernels for image rescaling. */
typedef enum freeimg_filter {
    FREEIMG_FILTER_BOX        = 0,
    FREEIMG_FILTER_BICUBIC    = 1,
    FREEIMG_FILTER_BILINEAR   = 2,
    FREEIMG_FILTER_BSPLINE    = 3,
    FREEIMG_FILTER_CATMULLROM = 4,
    FREEIMG_FILTER_LANCZOS3   = 5
} freeimg_filter;

/** @brief Color channels for channel extraction, histograms, and curves. */
typedef enum freeimg_channel {
    FREEIMG_CHAN_RGB   = 0,
    FREEIMG_CHAN_RED   = 1,
    FREEIMG_CHAN_GREEN = 2,
    FREEIMG_CHAN_BLUE  = 3,
    FREEIMG_CHAN_ALPHA = 4,
    FREEIMG_CHAN_BLACK = 5,
    FREEIMG_CHAN_REAL  = 6,
    FREEIMG_CHAN_IMAG  = 7,
    FREEIMG_CHAN_MAG   = 8,
    FREEIMG_CHAN_PHASE = 9
} freeimg_channel;

/** @brief Alpha-compositing blend modes for ::freeimg_blend. */
typedef enum freeimg_blend_mode {
    FREEIMG_BLEND_NORMAL     = 0,
    FREEIMG_BLEND_MULTIPLY   = 1,
    FREEIMG_BLEND_SCREEN     = 2,
    FREEIMG_BLEND_OVERLAY    = 3,
    FREEIMG_BLEND_DARKEN     = 4,
    FREEIMG_BLEND_LIGHTEN    = 5,
    FREEIMG_BLEND_ADD        = 6,
    FREEIMG_BLEND_DIFFERENCE = 7,
    FREEIMG_BLEND_SOFT_LIGHT = 8
} freeimg_blend_mode;

/** @brief Edge detection operators for ::freeimg_edge_detect. */
typedef enum freeimg_edge_method {
    FREEIMG_EDGE_SOBEL     = 0,
    FREEIMG_EDGE_SCHARR    = 1,
    FREEIMG_EDGE_LAPLACIAN = 2,
    FREEIMG_EDGE_CANNY     = 3
} freeimg_edge_method;

/** @brief Morphological operators for ::freeimg_morph. */
typedef enum freeimg_morph_op {
    FREEIMG_MORPH_ERODE    = 0,
    FREEIMG_MORPH_DILATE   = 1,
    FREEIMG_MORPH_OPEN     = 2,
    FREEIMG_MORPH_CLOSE    = 3,
    FREEIMG_MORPH_GRADIENT = 4
} freeimg_morph_op;

/** @brief Perceptual image hashing algorithms for ::freeimg_perceptual_hash. */
typedef enum freeimg_phash_algo {
    FREEIMG_PHASH_AHASH = 0, /**< 8x8 mean average hash. */
    FREEIMG_PHASH_DHASH = 1, /**< 9x8 horizontal gradient difference hash. */
    FREEIMG_PHASH_PHASH = 2  /**< 32x32 -> 8x8 2D DCT perceptual hash. */
} freeimg_phash_algo;

/** @brief Metadata tag data types (EXIF/TIFF compatible). */
typedef enum freeimg_md_type {
    FREEIMG_MDT_NOTYPE    = 0,
    FREEIMG_MDT_BYTE      = 1,
    FREEIMG_MDT_ASCII     = 2,
    FREEIMG_MDT_SHORT     = 3,
    FREEIMG_MDT_LONG      = 4,
    FREEIMG_MDT_RATIONAL  = 5,
    FREEIMG_MDT_SBYTE     = 6,
    FREEIMG_MDT_UNDEFINED = 7,
    FREEIMG_MDT_SSHORT    = 8,
    FREEIMG_MDT_SLONG     = 9,
    FREEIMG_MDT_SRATIONAL = 10,
    FREEIMG_MDT_FLOAT     = 11,
    FREEIMG_MDT_DOUBLE    = 12,
    FREEIMG_MDT_IFD       = 13,
    FREEIMG_MDT_PALETTE   = 14,
    FREEIMG_MDT_LONG8     = 16,
    FREEIMG_MDT_SLONG8    = 17,
    FREEIMG_MDT_IFD8      = 18
} freeimg_md_type;

/** @brief Metadata models supported per bitmap. */
typedef enum freeimg_md_model {
    FREEIMG_MD_NODATA         = -1,
    FREEIMG_MD_COMMENTS       = 0,
    FREEIMG_MD_EXIF_MAIN      = 1,
    FREEIMG_MD_EXIF_EXIF      = 2,
    FREEIMG_MD_EXIF_GPS       = 3,
    FREEIMG_MD_EXIF_MAKERNOTE = 4,
    FREEIMG_MD_EXIF_INTEROP   = 5,
    FREEIMG_MD_IPTC           = 6,
    FREEIMG_MD_XMP            = 7,
    FREEIMG_MD_GEOTIFF        = 8,
    FREEIMG_MD_ANIMATION      = 9,
    FREEIMG_MD_CUSTOM         = 10,
    FREEIMG_MD_EXIF_RAW       = 11
} freeimg_md_model;

#define FREEIMG_MD_MODEL_COUNT 12

/* =========================================================================
 * Load / Save Flags & Toolkit Option Constants
 * ========================================================================= */
#define FREEIMG_LOAD_NOPIXELS       0x8000

/* BMP */
#define FREEIMG_BMP_DEFAULT         0
#define FREEIMG_BMP_SAVE_RLE        1

/* CUT */
#define FREEIMG_CUT_DEFAULT         0

/* DDS */
#define FREEIMG_DDS_DEFAULT         0

/* EXR */
#define FREEIMG_EXR_DEFAULT         0
#define FREEIMG_EXR_FLOAT           0x0001
#define FREEIMG_EXR_NONE            0x0002
#define FREEIMG_EXR_ZIP             0x0004
#define FREEIMG_EXR_PIZ             0x0008
#define FREEIMG_EXR_PXR24           0x0010
#define FREEIMG_EXR_B44             0x0020
#define FREEIMG_EXR_LC              0x0040

/* FAXG3 */
#define FREEIMG_FAXG3_DEFAULT       0

/* GIF */
#define FREEIMG_GIF_DEFAULT         0
#define FREEIMG_GIF_LOAD256         1
#define FREEIMG_GIF_PLAYBACK        2

/* HDR */
#define FREEIMG_HDR_DEFAULT         0

/* ICO */
#define FREEIMG_ICO_DEFAULT         0
#define FREEIMG_ICO_MAKEALPHA       1

/* IFF */
#define FREEIMG_IFF_DEFAULT         0

/* J2K / JP2 */
#define FREEIMG_J2K_DEFAULT         0
#define FREEIMG_JP2_DEFAULT         0

/* JPEG */
#define FREEIMG_JPEG_DEFAULT        0
#define FREEIMG_JPEG_FAST           0x0001
#define FREEIMG_JPEG_ACCURATE       0x0002
#define FREEIMG_JPEG_CMYK           0x0004
#define FREEIMG_JPEG_EXIFROTATE     0x0008
#define FREEIMG_JPEG_GREYSCALE      0x0010
#define FREEIMG_JPEG_QUALITYSUPERB  0x0080
#define FREEIMG_JPEG_QUALITYGOOD    0x0100
#define FREEIMG_JPEG_QUALITYNORMAL  0x0200
#define FREEIMG_JPEG_QUALITYAVERAGE 0x0400
#define FREEIMG_JPEG_QUALITYBAD     0x0800
#define FREEIMG_JPEG_PROGRESSIVE    0x2000
#define FREEIMG_JPEG_SUBSAMPLING_411 0x1000
#define FREEIMG_JPEG_SUBSAMPLING_420 0x4000
#define FREEIMG_JPEG_SUBSAMPLING_422 0x8000
#define FREEIMG_JPEG_SUBSAMPLING_444 0x10000
#define FREEIMG_JPEG_OPTIMIZE       0x20000
#define FREEIMG_JPEG_BASELINE       0x40000

/* KOALA */
#define FREEIMG_KOALA_DEFAULT       0

/* LBM */
#define FREEIMG_LBM_DEFAULT         0

/* MNG / JNG */
#define FREEIMG_MNG_DEFAULT         0
#define FREEIMG_JNG_DEFAULT         0

/* PCD */
#define FREEIMG_PCD_DEFAULT         0
#define FREEIMG_PCD_BASE            1
#define FREEIMG_PCD_BASEDIV4        2
#define FREEIMG_PCD_BASEDIV16       3

/* PCX */
#define FREEIMG_PCX_DEFAULT         0

/* PFM */
#define FREEIMG_PFM_DEFAULT         0

/* PICT */
#define FREEIMG_PICT_DEFAULT        0

/* PNG */
#define FREEIMG_PNG_DEFAULT         0
#define FREEIMG_PNG_IGNOREGAMMA     1
#define FREEIMG_PNG_Z_BEST_SPEED          0x0001
#define FREEIMG_PNG_Z_DEFAULT_COMPRESSION 0x0006
#define FREEIMG_PNG_Z_BEST_COMPRESSION    0x0009
#define FREEIMG_PNG_Z_NO_COMPRESSION      0x0100
#define FREEIMG_PNG_INTERLACED            0x0200

/* PNM */
#define FREEIMG_PNM_DEFAULT         0
#define FREEIMG_PNM_SAVE_RAW        0
#define FREEIMG_PNM_SAVE_ASCII      1

/* PSD */
#define FREEIMG_PSD_DEFAULT         0
#define FREEIMG_PSD_CMYK            1
#define FREEIMG_PSD_LAB             2
#define FREEIMG_PSD_NONE            0x0100
#define FREEIMG_PSD_RLE             0x0200
#define FREEIMG_PSD_PSB             0x2000

/* RAS */
#define FREEIMG_RAS_DEFAULT         0

/* RAW */
#define FREEIMG_RAW_DEFAULT         0
#define FREEIMG_RAW_PREVIEW         1
#define FREEIMG_RAW_DISPLAY         2
#define FREEIMG_RAW_HALFSIZE        4
#define FREEIMG_RAW_UNPROCESSED     8

/* SGI */
#define FREEIMG_SGI_DEFAULT         0

/* TARGA */
#define FREEIMG_TARGA_DEFAULT       0
#define FREEIMG_TARGA_LOAD_RGB888   1
#define FREEIMG_TARGA_SAVE_RLE      2

/* TIFF */
#define FREEIMG_TIFF_DEFAULT        0
#define FREEIMG_TIFF_CMYK           0x0001
#define FREEIMG_TIFF_PACKBITS       0x0100
#define FREEIMG_TIFF_DEFLATE        0x0200
#define FREEIMG_TIFF_ADOBE_DEFLATE  0x0400
#define FREEIMG_TIFF_NONE           0x0800
#define FREEIMG_TIFF_CCITTFAX3      0x1000
#define FREEIMG_TIFF_CCITTFAX4      0x2000
#define FREEIMG_TIFF_LZW            0x4000
#define FREEIMG_TIFF_JPEG           0x8000
#define FREEIMG_TIFF_LOGLUV         0x10000

/* WBMP */
#define FREEIMG_WBMP_DEFAULT        0

/* XBM / XPM */
#define FREEIMG_XBM_DEFAULT         0
#define FREEIMG_XPM_DEFAULT         0

/* WebP */
#define FREEIMG_WEBP_DEFAULT        0
#define FREEIMG_WEBP_LOSSLESS       0x100

/* JXR */
#define FREEIMG_JXR_DEFAULT         0
#define FREEIMG_JXR_LOSSLESS        0x0064
#define FREEIMG_JXR_PROGRESSIVE     0x2000

/* AVIF (quality 1..100 in low byte, or FREEIMG_AVIF_LOSSLESS) */
#define FREEIMG_AVIF_DEFAULT        0
#define FREEIMG_AVIF_LOSSLESS       0x0100
#define FREEIMG_AVIF_SUBSAMPLE_420  0x0200
#define FREEIMG_AVIF_SUBSAMPLE_444  0x0400

/* Background fill options */
#define FREEIMG_COLOR_IS_RGB_COLOR     0x00
#define FREEIMG_COLOR_IS_RGBA_COLOR    0x01
#define FREEIMG_COLOR_FIND_EQUAL_COLOR 0x02
#define FREEIMG_COLOR_ALPHA_IS_INDEX   0x04
#define FREEIMG_COLOR_PALETTE_SEARCH_MASK \
    (FREEIMG_COLOR_FIND_EQUAL_COLOR | FREEIMG_COLOR_ALPHA_IS_INDEX)

/* Rescale flags */
#define FREEIMG_RESCALE_DEFAULT            0x00U
#define FREEIMG_RESCALE_TRUE_COLOR         0x01U
#define FREEIMG_RESCALE_OMIT_METADATA      0x02U

#endif /* FREEIMG_TYPES_H */
