//! Raw `extern "C"` FFI declarations matching `src/freeimg.h` (ABI 1.0.0).

#![allow(non_camel_case_types, non_snake_case, dead_code)]

use std::ffi::{c_char, c_double, c_float, c_int, c_long, c_uchar, c_uint, c_ulong, c_ushort, c_void};

#[cfg(windows)]
pub type WChar = u16;
#[cfg(not(windows))]
pub type WChar = u32;

/* Opaque C handles */
#[repr(C)] pub struct freeimg_bitmap { _priv: [u8; 0] }
#[repr(C)] pub struct freeimg_multibitmap { _priv: [u8; 0] }
#[repr(C)] pub struct freeimg_memory { _priv: [u8; 0] }
#[repr(C)] pub struct freeimg_tag { _priv: [u8; 0] }
#[repr(C)] pub struct freeimg_filemap { _priv: [u8; 0] }
#[repr(C)] pub struct freeimg_threadpool { _priv: [u8; 0] }
#[repr(C)] pub struct freeimg_cache { _priv: [u8; 0] }
#[repr(C)] pub struct freeimg_prefetch { _priv: [u8; 0] }

/* Format constants */
pub const FREEIMG_FIF_UNKNOWN: c_int = -1;
pub const FREEIMG_FIF_BMP: c_int     = 0;
pub const FREEIMG_FIF_ICO: c_int     = 1;
pub const FREEIMG_FIF_JPEG: c_int    = 2;
pub const FREEIMG_FIF_JNG: c_int     = 3;
pub const FREEIMG_FIF_KOALA: c_int   = 4;
pub const FREEIMG_FIF_LBM: c_int     = 5;
pub const FREEIMG_FIF_MNG: c_int     = 6;
pub const FREEIMG_FIF_PBM: c_int     = 7;
pub const FREEIMG_FIF_PBMRAW: c_int  = 8;
pub const FREEIMG_FIF_PCD: c_int     = 9;
pub const FREEIMG_FIF_PCX: c_int     = 10;
pub const FREEIMG_FIF_PGM: c_int     = 11;
pub const FREEIMG_FIF_PGMRAW: c_int  = 12;
pub const FREEIMG_FIF_PNG: c_int     = 13;
pub const FREEIMG_FIF_PPM: c_int     = 14;
pub const FREEIMG_FIF_PPMRAW: c_int  = 15;
pub const FREEIMG_FIF_RAS: c_int     = 16;
pub const FREEIMG_FIF_TARGA: c_int   = 17;
pub const FREEIMG_FIF_TIFF: c_int    = 18;
pub const FREEIMG_FIF_WBMP: c_int    = 19;
pub const FREEIMG_FIF_PSD: c_int     = 20;
pub const FREEIMG_FIF_CUT: c_int     = 21;
pub const FREEIMG_FIF_XBM: c_int     = 22;
pub const FREEIMG_FIF_XPM: c_int     = 23;
pub const FREEIMG_FIF_DDS: c_int     = 24;
pub const FREEIMG_FIF_GIF: c_int     = 25;
pub const FREEIMG_FIF_HDR: c_int     = 26;
pub const FREEIMG_FIF_FAXG3: c_int   = 27;
pub const FREEIMG_FIF_SGI: c_int     = 28;
pub const FREEIMG_FIF_EXR: c_int     = 29;
pub const FREEIMG_FIF_J2K: c_int     = 30;
pub const FREEIMG_FIF_JP2: c_int     = 31;
pub const FREEIMG_FIF_PFM: c_int     = 32;
pub const FREEIMG_FIF_PICT: c_int    = 33;
pub const FREEIMG_FIF_RAW: c_int     = 34;
pub const FREEIMG_FIF_WEBP: c_int    = 35;
pub const FREEIMG_FIF_JXR: c_int     = 36;
pub const FREEIMG_FIF_AVIF: c_int    = 37;

/* Image types */
pub const FREEIMG_TYPE_BITMAP: c_int = 1;
pub const FREEIMG_TYPE_UINT16: c_int = 2;
pub const FREEIMG_TYPE_FLOAT: c_int  = 6;
pub const FREEIMG_TYPE_RGB16: c_int  = 9;
pub const FREEIMG_TYPE_RGBA16: c_int = 10;
pub const FREEIMG_TYPE_RGBF: c_int   = 11;
pub const FREEIMG_TYPE_RGBAF: c_int  = 12;

/* Filters, quantizers, dithering, TMO, metadata models */
pub const FREEIMG_FILTER_BOX: c_int        = 0;
pub const FREEIMG_FILTER_BICUBIC: c_int    = 1;
pub const FREEIMG_FILTER_BILINEAR: c_int   = 2;
pub const FREEIMG_FILTER_BSPLINE: c_int    = 3;
pub const FREEIMG_FILTER_CATMULLROM: c_int = 4;
pub const FREEIMG_FILTER_LANCZOS3: c_int   = 5;

pub const FREEIMG_QUANT_WU: c_int  = 0;
pub const FREEIMG_QUANT_NN: c_int  = 1;
pub const FREEIMG_QUANT_LFP: c_int = 2;

pub const FREEIMG_DITHER_FS: c_int       = 0;
pub const FREEIMG_DITHER_BAYER8X8: c_int = 2;

/* Blend modes, edge methods, morphological ops, perceptual hash algos */
pub const FREEIMG_BLEND_NORMAL: c_int     = 0;
pub const FREEIMG_BLEND_MULTIPLY: c_int   = 1;
pub const FREEIMG_BLEND_SCREEN: c_int     = 2;
pub const FREEIMG_BLEND_OVERLAY: c_int    = 3;
pub const FREEIMG_BLEND_DARKEN: c_int     = 4;
pub const FREEIMG_BLEND_LIGHTEN: c_int    = 5;
pub const FREEIMG_BLEND_ADD: c_int        = 6;
pub const FREEIMG_BLEND_DIFFERENCE: c_int = 7;
pub const FREEIMG_BLEND_SOFT_LIGHT: c_int = 8;

pub const FREEIMG_EDGE_SOBEL: c_int     = 0;
pub const FREEIMG_EDGE_SCHARR: c_int    = 1;
pub const FREEIMG_EDGE_LAPLACIAN: c_int = 2;
pub const FREEIMG_EDGE_CANNY: c_int     = 3;

pub const FREEIMG_MORPH_ERODE: c_int    = 0;
pub const FREEIMG_MORPH_DILATE: c_int   = 1;
pub const FREEIMG_MORPH_OPEN: c_int     = 2;
pub const FREEIMG_MORPH_CLOSE: c_int    = 3;
pub const FREEIMG_MORPH_GRADIENT: c_int = 4;

pub const FREEIMG_PHASH_AHASH: c_int = 0;
pub const FREEIMG_PHASH_DHASH: c_int = 1;
pub const FREEIMG_PHASH_PHASH: c_int = 2;

pub const FREEIMG_MD_COMMENTS: c_int  = 0;
pub const FREEIMG_MD_EXIF_MAIN: c_int = 1;
pub const FREEIMG_MD_EXIF_EXIF: c_int = 2;
pub const FREEIMG_MD_EXIF_GPS: c_int  = 3;

/* Flags */
pub const FREEIMG_EXR_FLOAT: c_int    = 0x0001;
pub const FREEIMG_EXR_NONE: c_int     = 0x0002;
pub const FREEIMG_EXR_ZIP: c_int      = 0x0004;
pub const FREEIMG_EXR_PIZ: c_int      = 0x0008;
pub const FREEIMG_EXR_PXR24: c_int    = 0x0010;
pub const FREEIMG_EXR_B44: c_int      = 0x0020;
pub const FREEIMG_TIFF_DEFLATE: c_int = 0x0200;
pub const FREEIMG_WEBP_LOSSLESS: c_int = 0x0100;
pub const FREEIMG_AVIF_DEFAULT: c_int = 0;
pub const FREEIMG_AVIF_LOSSLESS: c_int = 0x0100;
pub const FREEIMG_AVIF_SUBSAMPLE_420: c_int = 0x0200;
pub const FREEIMG_AVIF_SUBSAMPLE_444: c_int = 0x0400;
pub const FREEIMG_SEEK_SET: c_int     = 0;

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct freeimg_rgbquad {
    pub blue: u8,
    pub green: u8,
    pub red: u8,
    pub reserved: u8,
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct freeimg_gps_info {
    pub has_lat_lon: c_int,
    pub latitude: c_double,
    pub longitude: c_double,
    pub has_altitude: c_int,
    pub altitude: c_double,
    pub has_timestamp: c_int,
    pub year: c_int,
    pub month: c_int,
    pub day: c_int,
    pub hour: c_int,
    pub minute: c_int,
    pub second: c_double,
    pub has_img_direction: c_int,
    pub img_direction: c_double,
    pub img_direction_ref: c_char,
    pub has_speed: c_int,
    pub speed_kmh: c_double,
    pub has_track: c_int,
    pub track: c_double,
    pub track_ref: c_char,
    pub has_dop: c_int,
    pub dop: c_double,
    pub has_h_error: c_int,
    pub h_positioning_error: c_double,
    pub satellites: [c_char; 64],
    pub map_datum: [c_char; 64],
    pub processing_method: [c_char; 64],
}

impl Default for freeimg_gps_info {
    fn default() -> Self {
        unsafe { std::mem::zeroed() }
    }
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct freeimg_cache_stats {
    pub entry_count: usize,
    pub max_entries: usize,
    pub bytes_used: usize,
    pub max_bytes: usize,
    pub hits: u64,
    pub misses: u64,
    pub evictions: u64,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct freeimg_prefetch_stats {
    pub submitted: u64,
    pub completed: u64,
    pub skipped_cached: u64,
    pub cancelled: u64,
    pub failed: u64,
    pub in_flight: usize,
}

extern "C" {
    /* Lifecycle & info */
    pub fn freeimg_init(load_local_plugins_only: c_int);
    pub fn freeimg_shutdown();
    pub fn freeimg_get_name() -> *const c_char;
    pub fn freeimg_get_version() -> *const c_char;
    pub fn freeimg_get_copyright_message() -> *const c_char;
    pub fn freeimg_get_fif_count() -> c_int;
    pub fn freeimg_cpu_count() -> c_uint;
    pub fn freeimg_sleep_ms(ms: c_ulong);

    /* Allocator */
    pub fn freeimg_alloc_init();
    pub fn freeimg_alloc_reset();
    pub fn freeimg_alloc_is_custom() -> c_int;
    pub fn freeimg_mem_free(ptr: *mut c_void);

    /* Memory & FileMap */
    pub fn freeimg_open_memory(data: *mut c_uchar, size_in_bytes: u32) -> *mut freeimg_memory;
    pub fn freeimg_close_memory(stream: *mut freeimg_memory);
    pub fn freeimg_seek_memory(stream: *mut freeimg_memory, offset: c_long, origin: c_int) -> c_int;
    pub fn freeimg_tell_memory(stream: *mut freeimg_memory) -> c_long;
    pub fn freeimg_acquire_memory(stream: *mut freeimg_memory, data: *mut *mut c_uchar, size: *mut u32) -> c_int;

    pub fn freeimg_mopen(path: *const c_char) -> *mut freeimg_filemap;
    pub fn freeimg_mopen_w(path: *const WChar) -> *mut freeimg_filemap;
    pub fn freeimg_mclose(fm: *mut freeimg_filemap);
    pub fn freeimg_mdata(fm: *const freeimg_filemap) -> *const c_uchar;
    pub fn freeimg_msize(fm: *const freeimg_filemap) -> usize;

    /* Bitmap */
    pub fn freeimg_allocate(w: c_int, h: c_int, bpp: c_int, rm: c_uint, gm: c_uint, bm: c_uint) -> *mut freeimg_bitmap;
    pub fn freeimg_allocate_t(t: c_int, w: c_int, h: c_int, bpp: c_int, rm: c_uint, gm: c_uint, bm: c_uint) -> *mut freeimg_bitmap;
    pub fn freeimg_clone(dib: *const freeimg_bitmap) -> *mut freeimg_bitmap;
    pub fn freeimg_unload(dib: *mut freeimg_bitmap);
    pub fn freeimg_get_width(dib: *const freeimg_bitmap) -> c_uint;
    pub fn freeimg_get_height(dib: *const freeimg_bitmap) -> c_uint;
    pub fn freeimg_get_bpp(dib: *const freeimg_bitmap) -> c_uint;
    pub fn freeimg_get_pitch(dib: *const freeimg_bitmap) -> c_uint;
    pub fn freeimg_get_image_type(dib: *const freeimg_bitmap) -> c_int;
    pub fn freeimg_get_memory_size(dib: *const freeimg_bitmap) -> usize;
    pub fn freeimg_get_scanline(dib: *mut freeimg_bitmap, y: c_int) -> *mut c_uchar;
    pub fn freeimg_get_pixel_color(dib: *const freeimg_bitmap, x: c_uint, y: c_uint, val: *mut freeimg_rgbquad) -> c_int;
    pub fn freeimg_set_pixel_color(dib: *mut freeimg_bitmap, x: c_uint, y: c_uint, val: *const freeimg_rgbquad) -> c_int;
    pub fn freeimg_lookup_svg_color(name: *const c_char, r: *mut u8, g: *mut u8, b: *mut u8) -> c_int;

    /* Load / Save */
    pub fn freeimg_load(fif: c_int, filename: *const c_char, flags: c_int) -> *mut freeimg_bitmap;
    pub fn freeimg_load_w(fif: c_int, filename: *const WChar, flags: c_int) -> *mut freeimg_bitmap;
    pub fn freeimg_load_auto(filename: *const c_char, flags: c_int) -> *mut freeimg_bitmap;
    pub fn freeimg_load_auto_w(filename: *const WChar, flags: c_int) -> *mut freeimg_bitmap;
    pub fn freeimg_load_from_memory(fif: c_int, stream: *mut freeimg_memory, flags: c_int) -> *mut freeimg_bitmap;
    pub fn freeimg_load_from_mmap(fif: c_int, fm: *mut freeimg_filemap, flags: c_int) -> *mut freeimg_bitmap;
    pub fn freeimg_save(fif: c_int, dib: *mut freeimg_bitmap, filename: *const c_char, flags: c_int) -> c_int;
    pub fn freeimg_save_w(fif: c_int, dib: *mut freeimg_bitmap, filename: *const WChar, flags: c_int) -> c_int;
    pub fn freeimg_save_to_memory(fif: c_int, dib: *mut freeimg_bitmap, stream: *mut freeimg_memory, flags: c_int) -> c_int;

    /* EXIF / GPS */
    pub fn freeimg_set_metadata_key_value(model: c_int, dib: *mut freeimg_bitmap, key: *const c_char, val: *const c_char) -> c_int;
    pub fn freeimg_gps_get(dib: *const freeimg_bitmap, out: *mut freeimg_gps_info) -> c_int;
    pub fn freeimg_gps_set(dib: *mut freeimg_bitmap, info: *const freeimg_gps_info) -> c_int;
    pub fn freeimg_gps_get_coords(dib: *const freeimg_bitmap, lat: *mut c_double, lon: *mut c_double, alt: *mut c_double, has_alt: *mut c_int) -> c_int;
    pub fn freeimg_gps_set_coords(dib: *mut freeimg_bitmap, lat: c_double, lon: c_double, alt: c_double, has_alt: c_int) -> c_int;
    pub fn freeimg_gps_clear(dib: *mut freeimg_bitmap);
    pub fn freeimg_gps_format(info: *const freeimg_gps_info, buf: *mut c_char, buf_size: usize) -> usize;

    /* Processing */
    pub fn freeimg_convert_to_8bits(dib: *mut freeimg_bitmap) -> *mut freeimg_bitmap;
    pub fn freeimg_convert_to_24bits(dib: *mut freeimg_bitmap) -> *mut freeimg_bitmap;
    pub fn freeimg_convert_to_32bits(dib: *mut freeimg_bitmap) -> *mut freeimg_bitmap;
    pub fn freeimg_convert_to_rgbf(dib: *mut freeimg_bitmap) -> *mut freeimg_bitmap;
    pub fn freeimg_color_quantize(dib: *mut freeimg_bitmap, algo: c_int) -> *mut freeimg_bitmap;
    pub fn freeimg_dither(dib: *mut freeimg_bitmap, algo: c_int) -> *mut freeimg_bitmap;
    pub fn freeimg_tmo_drago03(dib: *mut freeimg_bitmap, gamma: c_double, exp: c_double) -> *mut freeimg_bitmap;
    pub fn freeimg_rescale(dib: *mut freeimg_bitmap, w: c_int, h: c_int, filter: c_int) -> *mut freeimg_bitmap;
    pub fn freeimg_rotate(dib: *mut freeimg_bitmap, angle: c_double, bk: *const c_void) -> *mut freeimg_bitmap;
    pub fn freeimg_flip_horizontal(dib: *mut freeimg_bitmap) -> c_int;
    pub fn freeimg_flip_vertical(dib: *mut freeimg_bitmap) -> c_int;

    /* Viewer Essentials, Spatial Filters & Color Grading */
    pub fn freeimg_apply_exif_orientation(dib: *mut freeimg_bitmap) -> *mut freeimg_bitmap;
    pub fn freeimg_unpremultiply_alpha(dib: *mut freeimg_bitmap) -> c_int;
    pub fn freeimg_auto_crop(dib: *mut freeimg_bitmap, bg: *const freeimg_rgbquad, tol: c_int) -> *mut freeimg_bitmap;
    pub fn freeimg_blend(dst: *mut freeimg_bitmap, src: *const freeimg_bitmap, left: c_int, top: c_int, mode: c_int, opacity: c_double) -> c_int;

    pub fn freeimg_blur_gaussian(dib: *mut freeimg_bitmap, sigma: c_double) -> *mut freeimg_bitmap;
    pub fn freeimg_blur_box(dib: *mut freeimg_bitmap, radius: c_int) -> *mut freeimg_bitmap;
    pub fn freeimg_unsharp_mask(dib: *mut freeimg_bitmap, sigma: c_double, amount: c_double, threshold: c_int) -> *mut freeimg_bitmap;
    pub fn freeimg_sharpen(dib: *mut freeimg_bitmap, amount: c_double) -> *mut freeimg_bitmap;
    pub fn freeimg_median_filter(dib: *mut freeimg_bitmap, radius: c_int) -> *mut freeimg_bitmap;
    pub fn freeimg_bilateral_filter(dib: *mut freeimg_bitmap, sigma_s: c_double, sigma_r: c_double) -> *mut freeimg_bitmap;
    pub fn freeimg_convolve(dib: *mut freeimg_bitmap, kernel: *const c_double, kw: c_int, kh: c_int, divisor: c_double, bias: c_double) -> *mut freeimg_bitmap;
    pub fn freeimg_edge_detect(dib: *mut freeimg_bitmap, method: c_int) -> *mut freeimg_bitmap;

    pub fn freeimg_adjust_hsl(dib: *mut freeimg_bitmap, hue_deg: c_double, sat_pct: c_double, light_pct: c_double) -> c_int;
    pub fn freeimg_adjust_vibrance(dib: *mut freeimg_bitmap, amount: c_double) -> c_int;
    pub fn freeimg_adjust_white_balance(dib: *mut freeimg_bitmap, temp: c_double, tint: c_double) -> c_int;
    pub fn freeimg_auto_white_balance(dib: *mut freeimg_bitmap) -> c_int;
    pub fn freeimg_auto_levels(dib: *mut freeimg_bitmap, clip_pct: c_double) -> c_int;
    pub fn freeimg_equalize_histogram(dib: *mut freeimg_bitmap) -> c_int;
    pub fn freeimg_clahe(dib: *mut freeimg_bitmap, clip_limit: c_double, tile_size: c_int) -> c_int;
    pub fn freeimg_color_matrix(dib: *mut freeimg_bitmap, matrix: *const c_double) -> c_int;
    pub fn freeimg_sepia(dib: *mut freeimg_bitmap, strength: c_double) -> c_int;
    pub fn freeimg_posterize(dib: *mut freeimg_bitmap, levels: c_int) -> c_int;
    pub fn freeimg_vignette(dib: *mut freeimg_bitmap, strength: c_double, radius: c_double) -> c_int;

    /* Geometry Warps, Morphology, Thresholding, Quality Metrics & Perceptual Hash */
    pub fn freeimg_affine_transform(dib: *mut freeimg_bitmap, m: *const c_double, dw: c_int, dh: c_int, filter: c_int, bk: *const c_void) -> *mut freeimg_bitmap;
    pub fn freeimg_perspective_transform(dib: *mut freeimg_bitmap, h: *const c_double, dw: c_int, dh: c_int, filter: c_int, bk: *const c_void) -> *mut freeimg_bitmap;
    pub fn freeimg_morph(dib: *mut freeimg_bitmap, op: c_int, radius: c_int) -> *mut freeimg_bitmap;
    pub fn freeimg_threshold_otsu(dib: *mut freeimg_bitmap, out_thresh: *mut u8) -> *mut freeimg_bitmap;
    pub fn freeimg_threshold_adaptive(dib: *mut freeimg_bitmap, block_size: c_int, c_offset: c_double) -> *mut freeimg_bitmap;
    pub fn freeimg_compare_psnr(a: *const freeimg_bitmap, b: *const freeimg_bitmap) -> c_double;
    pub fn freeimg_compare_ssim(a: *const freeimg_bitmap, b: *const freeimg_bitmap) -> c_double;
    pub fn freeimg_perceptual_hash(dib: *const freeimg_bitmap, algo: c_int) -> u64;
    pub fn freeimg_phash_distance(hash_a: u64, hash_b: u64) -> c_int;

    /* 2D Drawing Primitives & Flood Fill */
    pub fn freeimg_draw_line(dib: *mut freeimg_bitmap, x0: c_int, y0: c_int, x1: c_int, y1: c_int, col: *const freeimg_rgbquad, thickness: c_int, aa: c_int) -> c_int;
    pub fn freeimg_draw_rect(dib: *mut freeimg_bitmap, l: c_int, t: c_int, r: c_int, b: c_int, col: *const freeimg_rgbquad, thickness: c_int, filled: c_int) -> c_int;
    pub fn freeimg_draw_circle(dib: *mut freeimg_bitmap, cx: c_int, cy: c_int, rad: c_int, col: *const freeimg_rgbquad, thickness: c_int, filled: c_int, aa: c_int) -> c_int;
    pub fn freeimg_draw_ellipse(dib: *mut freeimg_bitmap, cx: c_int, cy: c_int, rx: c_int, ry: c_int, col: *const freeimg_rgbquad, thickness: c_int, filled: c_int, aa: c_int) -> c_int;
    pub fn freeimg_flood_fill(dib: *mut freeimg_bitmap, sx: c_int, sy: c_int, col: *const freeimg_rgbquad, tolerance: c_int) -> c_int;
    pub fn freeimg_half_to_float(h: c_ushort) -> c_float;
    pub fn freeimg_float_to_half(f: c_float) -> c_ushort;
    pub fn freeimg_zlib_crc32(crc: u32, src: *const c_uchar, len: u32) -> u32;

    /* LRU Cache & Slider Prefetcher */
    pub fn freeimg_cache_create(max_entries: usize, max_bytes: usize) -> *mut freeimg_cache;
    pub fn freeimg_cache_destroy(cache: *mut freeimg_cache);
    pub fn freeimg_cache_put_w(cache: *mut freeimg_cache, key: *const WChar, dib: *mut freeimg_bitmap, take_own: c_int) -> c_int;
    pub fn freeimg_cache_acquire_w(cache: *mut freeimg_cache, key: *const WChar) -> *mut freeimg_bitmap;
    pub fn freeimg_cache_release(cache: *mut freeimg_cache, dib: *mut freeimg_bitmap);
    pub fn freeimg_cache_get_stats(cache: *mut freeimg_cache, out: *mut freeimg_cache_stats);

    pub fn freeimg_prefetch_create(cache: *mut freeimg_cache, pool: *mut freeimg_threadpool, max_thumb: c_uint, flags: c_int) -> *mut freeimg_prefetch;
    pub fn freeimg_prefetch_destroy(pf: *mut freeimg_prefetch);
    pub fn freeimg_prefetch_get_cache(pf: *mut freeimg_prefetch) -> *mut freeimg_cache;
    pub fn freeimg_prefetch_set_window_w(pf: *mut freeimg_prefetch, files: *const *const WChar, count: usize, cur: usize, behind: usize, ahead: usize) -> c_int;
    pub fn freeimg_prefetch_get_or_load_w(pf: *mut freeimg_prefetch, path: *const WChar) -> *mut freeimg_bitmap;
    pub fn freeimg_prefetch_wait_idle(pf: *mut freeimg_prefetch);
    pub fn freeimg_prefetch_get_stats(pf: *mut freeimg_prefetch, out: *mut freeimg_prefetch_stats);
}
