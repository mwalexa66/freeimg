//! Safe, zero-dependency Rust wrapper for the standalone ANSI C89 **`freeimg`** library.
//!
//! Provides idiomatic RAII types (`LibraryGuard`, `Bitmap`, `MemoryStream`,
//! `FileMap`, `ImageCache`, `CacheLease`, `SliderPrefetcher`) with native
//! Unicode (`wchar_t`) path support, EXIF 2.32 GPS geotagging, OpenEXR 2.0,
//! and multi-threaded background slider prefetching.

pub mod ffi;

use std::ffi::{c_char, c_int, CStr, CString};
use std::ptr;

/// Convert a Rust `&str` into a NUL-terminated native C `wchar_t` buffer
/// (UTF-16 on Windows, UTF-32 on POSIX).
pub fn to_wide(s: &str) -> Vec<ffi::WChar> {
    #[cfg(windows)]
    {
        s.encode_utf16().chain(std::iter::once(0)).collect()
    }
    #[cfg(not(windows))]
    {
        s.chars()
            .map(|c| c as ffi::WChar)
            .chain(std::iter::once(0))
            .collect()
    }
}

/// RAII scope guard calling `freeimg_init(0)` on creation and `freeimg_shutdown()` on drop.
pub struct LibraryGuard;

impl LibraryGuard {
    pub fn new() -> Self {
        unsafe { ffi::freeimg_init(0) };
        LibraryGuard
    }
}

impl Default for LibraryGuard {
    fn default() -> Self {
        Self::new()
    }
}

impl Drop for LibraryGuard {
    fn drop(&mut self) {
        unsafe { ffi::freeimg_shutdown() };
    }
}

pub fn library_name() -> String {
    unsafe { CStr::from_ptr(ffi::freeimg_get_name()) }
        .to_string_lossy()
        .into_owned()
}

pub fn library_version() -> String {
    unsafe { CStr::from_ptr(ffi::freeimg_get_version()) }
        .to_string_lossy()
        .into_owned()
}

pub fn format_count() -> i32 {
    unsafe { ffi::freeimg_get_fif_count() }
}

pub fn half_to_float(h: u16) -> f32 {
    unsafe { ffi::freeimg_half_to_float(h) }
}

pub fn float_to_half(f: f32) -> u16 {
    unsafe { ffi::freeimg_float_to_half(f) }
}

pub fn lookup_svg_color(name: &str) -> Option<(u8, u8, u8)> {
    let cs = CString::new(name).ok()?;
    let (mut r, mut g, mut b) = (0u8, 0u8, 0u8);
    if unsafe { ffi::freeimg_lookup_svg_color(cs.as_ptr(), &mut r, &mut g, &mut b) } != 0 {
        Some((r, g, b))
    } else {
        None
    }
}

/* =========================================================================
 * Dynamic Memory Stream & Zero-Copy FileMap
 * ========================================================================= */

pub struct MemoryStream {
    raw: *mut ffi::freeimg_memory,
}

impl MemoryStream {
    pub fn new() -> Option<Self> {
        let raw = unsafe { ffi::freeimg_open_memory(ptr::null_mut(), 0) };
        if raw.is_null() { None } else { Some(Self { raw }) }
    }

    pub fn seek_start(&mut self) -> bool {
        unsafe { ffi::freeimg_seek_memory(self.raw, 0, ffi::FREEIMG_SEEK_SET) != 0 }
    }

    pub fn as_bytes(&mut self) -> Option<&[u8]> {
        let mut p: *mut u8 = ptr::null_mut();
        let mut sz: u32 = 0;
        if unsafe { ffi::freeimg_acquire_memory(self.raw, &mut p, &mut sz) } != 0 && !p.is_null() {
            Some(unsafe { std::slice::from_raw_parts(p, sz as usize) })
        } else {
            None
        }
    }

    pub fn as_raw(&mut self) -> *mut ffi::freeimg_memory {
        self.raw
    }
}

impl Drop for MemoryStream {
    fn drop(&mut self) {
        if !self.raw.is_null() {
            unsafe { ffi::freeimg_close_memory(self.raw) };
        }
    }
}

pub struct FileMap {
    raw: *mut ffi::freeimg_filemap,
}

impl FileMap {
    pub fn open(path: &str) -> Option<Self> {
        let w = to_wide(path);
        let raw = unsafe { ffi::freeimg_mopen_w(w.as_ptr()) };
        if raw.is_null() { None } else { Some(Self { raw }) }
    }

    pub fn len(&self) -> usize {
        unsafe { ffi::freeimg_msize(self.raw) }
    }

    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }

    pub fn as_raw(&mut self) -> *mut ffi::freeimg_filemap {
        self.raw
    }
}

impl Drop for FileMap {
    fn drop(&mut self) {
        if !self.raw.is_null() {
            unsafe { ffi::freeimg_mclose(self.raw) };
        }
    }
}

/* =========================================================================
 * Owned RAII Bitmap
 * ========================================================================= */

pub struct Bitmap {
    raw: *mut ffi::freeimg_bitmap,
}

unsafe impl Send for Bitmap {}

impl Bitmap {
    pub fn allocate(width: i32, height: i32, bpp: i32) -> Option<Self> {
        let raw = unsafe { ffi::freeimg_allocate(width, height, bpp, 0, 0, 0) };
        if raw.is_null() { None } else { Some(Self { raw }) }
    }

    pub fn load_auto(path: &str, flags: i32) -> Option<Self> {
        let w = to_wide(path);
        let raw = unsafe { ffi::freeimg_load_auto_w(w.as_ptr(), flags) };
        if raw.is_null() { None } else { Some(Self { raw }) }
    }

    pub fn load_from_memory(fif: c_int, mem: &mut MemoryStream, flags: i32) -> Option<Self> {
        let raw = unsafe { ffi::freeimg_load_from_memory(fif, mem.as_raw(), flags) };
        if raw.is_null() { None } else { Some(Self { raw }) }
    }

    pub fn load_from_mmap(fif: c_int, fm: &mut FileMap, flags: i32) -> Option<Self> {
        let raw = unsafe { ffi::freeimg_load_from_mmap(fif, fm.as_raw(), flags) };
        if raw.is_null() { None } else { Some(Self { raw }) }
    }

    pub fn save(&mut self, fif: c_int, path: &str, flags: i32) -> bool {
        let w = to_wide(path);
        unsafe { ffi::freeimg_save_w(fif, self.raw, w.as_ptr(), flags) != 0 }
    }

    pub fn save_to_memory(&mut self, fif: c_int, mem: &mut MemoryStream, flags: i32) -> bool {
        unsafe { ffi::freeimg_save_to_memory(fif, self.raw, mem.as_raw(), flags) != 0 }
    }

    pub fn width(&self) -> u32 { unsafe { ffi::freeimg_get_width(self.raw) } }
    pub fn height(&self) -> u32 { unsafe { ffi::freeimg_get_height(self.raw) } }
    pub fn bpp(&self) -> u32 { unsafe { ffi::freeimg_get_bpp(self.raw) } }
    pub fn pitch(&self) -> u32 { unsafe { ffi::freeimg_get_pitch(self.raw) } }

    pub fn scanline_mut(&mut self, y: i32) -> Option<&mut [u8]> {
        if y < 0 || (y as u32) >= self.height() { return None; }
        let p = unsafe { ffi::freeimg_get_scanline(self.raw, y) };
        if p.is_null() { None } else {
            Some(unsafe { std::slice::from_raw_parts_mut(p, self.pitch() as usize) })
        }
    }

    pub fn rescale(&mut self, w: i32, h: i32, filter: c_int) -> Option<Self> {
        let raw = unsafe { ffi::freeimg_rescale(self.raw, w, h, filter) };
        if raw.is_null() { None } else { Some(Self { raw }) }
    }

    pub fn quantize(&mut self, algo: c_int) -> Option<Self> {
        let raw = unsafe { ffi::freeimg_color_quantize(self.raw, algo) };
        if raw.is_null() { None } else { Some(Self { raw }) }
    }

    pub fn to_rgbf(&mut self) -> Option<Self> {
        let raw = unsafe { ffi::freeimg_convert_to_rgbf(self.raw) };
        if raw.is_null() { None } else { Some(Self { raw }) }
    }

    pub fn set_gps_coords(&mut self, lat: f64, lon: f64, alt: Option<f64>) -> bool {
        let (a, has_a) = match alt { Some(v) => (v, 1), None => (0.0, 0) };
        unsafe { ffi::freeimg_gps_set_coords(self.raw, lat, lon, a, has_a) != 0 }
    }

    pub fn get_gps_coords(&self) -> Option<(f64, f64, Option<f64>)> {
        let (mut lat, mut lon, mut alt) = (0.0, 0.0, 0.0);
        let mut has_alt: c_int = 0;
        if unsafe { ffi::freeimg_gps_get_coords(self.raw, &mut lat, &mut lon, &mut alt, &mut has_alt) } != 0 {
            Some((lat, lon, if has_alt != 0 { Some(alt) } else { None }))
        } else {
            None
        }
    }

    pub fn gps_info(&self) -> Option<ffi::freeimg_gps_info> {
        let mut info = ffi::freeimg_gps_info::default();
        if unsafe { ffi::freeimg_gps_get(self.raw, &mut info) } != 0 { Some(info) } else { None }
    }

    pub fn set_gps_info(&mut self, info: &ffi::freeimg_gps_info) -> bool {
        unsafe { ffi::freeimg_gps_set(self.raw, info) != 0 }
    }

    pub fn format_gps(info: &ffi::freeimg_gps_info) -> String {
        let mut buf = [0 as c_char; 128];
        unsafe { ffi::freeimg_gps_format(info, buf.as_mut_ptr(), buf.len()) };
        unsafe { CStr::from_ptr(buf.as_ptr()) }.to_string_lossy().into_owned()
    }
}

impl Drop for Bitmap {
    fn drop(&mut self) {
        if !self.raw.is_null() {
            unsafe { ffi::freeimg_unload(self.raw) };
        }
    }
}

/* =========================================================================
 * Byte-Bounded LRU Image Cache & Background Slider Prefetcher
 * ========================================================================= */

pub struct ImageCache {
    raw: *mut ffi::freeimg_cache,
}

pub struct CacheLease<'a> {
    cache: *mut ffi::freeimg_cache,
    dib: *mut ffi::freeimg_bitmap,
    _marker: std::marker::PhantomData<&'a ()>,
}

impl<'a> CacheLease<'a> {
    pub fn width(&self) -> u32 { unsafe { ffi::freeimg_get_width(self.dib) } }
    pub fn height(&self) -> u32 { unsafe { ffi::freeimg_get_height(self.dib) } }
}

impl<'a> Drop for CacheLease<'a> {
    fn drop(&mut self) {
        if !self.cache.is_null() && !self.dib.is_null() {
            unsafe { ffi::freeimg_cache_release(self.cache, self.dib) };
        }
    }
}

impl ImageCache {
    pub fn new(max_entries: usize, max_bytes: usize) -> Option<Self> {
        let raw = unsafe { ffi::freeimg_cache_create(max_entries, max_bytes) };
        if raw.is_null() { None } else { Some(Self { raw }) }
    }

    pub fn stats(&self) -> ffi::freeimg_cache_stats {
        let mut s = ffi::freeimg_cache_stats::default();
        unsafe { ffi::freeimg_cache_get_stats(self.raw, &mut s) };
        s
    }

    pub fn as_raw(&self) -> *mut ffi::freeimg_cache {
        self.raw
    }
}

impl Drop for ImageCache {
    fn drop(&mut self) {
        if !self.raw.is_null() {
            unsafe { ffi::freeimg_cache_destroy(self.raw) };
        }
    }
}

pub struct SliderPrefetcher {
    raw: *mut ffi::freeimg_prefetch,
}

impl SliderPrefetcher {
    pub fn new(cache: Option<&ImageCache>, max_thumb_dim: u32, load_flags: i32) -> Option<Self> {
        let cptr = cache.map(|c| c.as_raw()).unwrap_or(ptr::null_mut());
        let raw = unsafe { ffi::freeimg_prefetch_create(cptr, ptr::null_mut(), max_thumb_dim, load_flags) };
        if raw.is_null() { None } else { Some(Self { raw }) }
    }

    pub fn set_window(&self, paths: &[&str], current: usize, lookbehind: usize, lookahead: usize) -> bool {
        let wide_storage: Vec<Vec<ffi::WChar>> = paths.iter().map(|s| to_wide(s)).collect();
        let ptrs: Vec<*const ffi::WChar> = wide_storage.iter().map(|v| v.as_ptr()).collect();
        unsafe {
            ffi::freeimg_prefetch_set_window_w(
                self.raw,
                ptrs.as_ptr(),
                ptrs.len(),
                current,
                lookbehind,
                lookahead,
            ) != 0
        }
    }

    pub fn wait_idle(&self) {
        unsafe { ffi::freeimg_prefetch_wait_idle(self.raw) };
    }

    pub fn get_or_load<'a>(&'a self, path: &str) -> Option<CacheLease<'a>> {
        let w = to_wide(path);
        let dib = unsafe { ffi::freeimg_prefetch_get_or_load_w(self.raw, w.as_ptr()) };
        if dib.is_null() {
            None
        } else {
            let cache = unsafe { ffi::freeimg_prefetch_get_cache(self.raw) };
            Some(CacheLease {
                cache,
                dib,
                _marker: std::marker::PhantomData,
            })
        }
    }

    pub fn stats(&self) -> ffi::freeimg_prefetch_stats {
        let mut s = ffi::freeimg_prefetch_stats::default();
        unsafe { ffi::freeimg_prefetch_get_stats(self.raw, &mut s) };
        s
    }
}

impl Drop for SliderPrefetcher {
    fn drop(&mut self) {
        if !self.raw.is_null() {
            unsafe { ffi::freeimg_prefetch_destroy(self.raw) };
        }
    }
}
