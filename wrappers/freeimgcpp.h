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
 * @file freeimgcpp.h
 * @brief Header-only C++11/14/17/20 object-oriented RAII wrapper for the
 *        standalone ANSI C89 @c freeimg library (100% inline, move semantics,
 *        zero overhead, mirrors @c libdglib's @c libdgcpp.h).
 *
 * Usage:
 * @code
 *   #include "freeimgcpp.h"
 *   int main() {
 *       freeimg::LibraryGuard guard;
 *       auto img = freeimg::Bitmap::load_auto("photo.jpg");
 *       if (img) {
 *           auto thumb = img.rescale(640, 480, FREEIMG_FILTER_LANCZOS3);
 *           thumb.save(FREEIMG_FIF_WEBP, "thumb.webp", 85);
 *       }
 *       return 0;
 *   }
 * @endcode
 */

#ifndef FREEIMGCPP_H
#define FREEIMGCPP_H

#ifndef __cplusplus
#  error "freeimgcpp.h requires a C++ compiler (C++11 or later)."
#endif

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#ifndef EXPORT
#  define EXPORT
#endif
#include "freeimg.h"

namespace freeimg {

/* =========================================================================
 * Library Lifecycle & Global Configuration
 * ========================================================================= */

/** @brief RAII scope guard calling ::freeimg_init(0) and ::freeimg_shutdown(). */
class LibraryGuard {
public:
    inline explicit LibraryGuard(int local_plugins_only = 0) noexcept {
        ::freeimg_init(local_plugins_only);
    }
    inline ~LibraryGuard() noexcept {
        ::freeimg_shutdown();
    }
    LibraryGuard(const LibraryGuard &) = delete;
    LibraryGuard &operator=(const LibraryGuard &) = delete;
};

class Library {
public:
    static inline const char *name() noexcept              { return ::freeimg_get_name(); }
    static inline const char *version() noexcept           { return ::freeimg_get_version(); }
    static inline const char *copyright_message() noexcept { return ::freeimg_get_copyright_message(); }
    static inline void init(int local_only = 0) noexcept   { ::freeimg_init(local_only); }
    static inline void shutdown() noexcept                 { ::freeimg_shutdown(); }
    static inline bool is_little_endian() noexcept         { return ::freeimg_is_little_endian() != 0; }
    static inline unsigned int cpu_count() noexcept        { return ::freeimg_cpu_count(); }
    static inline void sleep_ms(unsigned long ms) noexcept { ::freeimg_sleep_ms(ms); }
    static inline void set_thread_count(unsigned int n) noexcept { ::freeimg_set_thread_count(n); }
    static inline unsigned int get_thread_count() noexcept { return ::freeimg_get_thread_count(); }
    static inline freeimg_threadpool *global_threadpool() noexcept { return ::freeimg_get_threadpool(); }
};

class Alloc {
public:
    static inline void init() noexcept { ::freeimg_alloc_init(); }
    static inline void set(const freeimg_allocator *alloc) noexcept { ::freeimg_alloc_set(alloc); }
    static inline void set_hooks(freeimg_malloc_fn m, freeimg_calloc_fn c,
                                 freeimg_realloc_fn r, freeimg_free_fn f) noexcept {
        ::freeimg_alloc_set_hooks(m, c, r, f);
    }
    static inline freeimg_allocator get() noexcept {
        freeimg_allocator a;
        ::freeimg_alloc_get(&a);
        return a;
    }
    static inline void reset() noexcept { ::freeimg_alloc_reset(); }
    static inline bool is_custom() noexcept { return ::freeimg_alloc_is_custom() != 0; }
    static inline void *aligned_malloc(std::size_t sz, std::size_t align) noexcept {
        return ::freeimg_aligned_malloc(sz, align);
    }
    static inline void aligned_free(void *p) noexcept { ::freeimg_aligned_free(p); }
    static inline void mem_free(void *p) noexcept { ::freeimg_mem_free(p); }
};

class Log {
public:
    static inline void set_callback(freeimg_log_fn fn, void *user_ctx = nullptr) noexcept {
        ::freeimg_log_set_callback(fn, user_ctx);
    }
    static inline void set_level(freeimg_log_level lvl) noexcept { ::freeimg_log_set_level(lvl); }
    static inline freeimg_log_level get_level() noexcept { return ::freeimg_log_get_level(); }
    static inline void set_output_message(freeimg_output_msg_fn fn, void *user_ctx = nullptr) noexcept {
        ::freeimg_set_output_message(fn, user_ctx);
    }
    static inline void puts(int fif, freeimg_log_level lvl, const char *msg) noexcept {
        ::freeimg_log_puts(fif, lvl, msg);
    }
};

class HalfFloat {
public:
    static inline float to_float(fi_u16 h) noexcept { return ::freeimg_half_to_float(h); }
    static inline fi_u16 from_float(float f) noexcept { return ::freeimg_float_to_half(f); }
};

class ColorLookup {
public:
    static inline bool x11(const char *name, fi_u8 &r, fi_u8 &g, fi_u8 &b) noexcept {
        return ::freeimg_lookup_x11_color(name, &r, &g, &b) != 0;
    }
    static inline bool svg(const char *name, fi_u8 &r, fi_u8 &g, fi_u8 &b) noexcept {
        return ::freeimg_lookup_svg_color(name, &r, &g, &b) != 0;
    }
};

class ZLib {
public:
    static inline fi_u32 compress(fi_u8 *dst, fi_u32 dst_sz, const fi_u8 *src, fi_u32 src_sz) noexcept {
        return ::freeimg_zlib_compress(dst, dst_sz, src, src_sz);
    }
    static inline fi_u32 uncompress(fi_u8 *dst, fi_u32 dst_sz, const fi_u8 *src, fi_u32 src_sz) noexcept {
        return ::freeimg_zlib_uncompress(dst, dst_sz, src, src_sz);
    }
    static inline fi_u32 gzip(fi_u8 *dst, fi_u32 dst_sz, const fi_u8 *src, fi_u32 src_sz) noexcept {
        return ::freeimg_zlib_gzip(dst, dst_sz, src, src_sz);
    }
    static inline fi_u32 gunzip(fi_u8 *dst, fi_u32 dst_sz, const fi_u8 *src, fi_u32 src_sz) noexcept {
        return ::freeimg_zlib_gunzip(dst, dst_sz, src, src_sz);
    }
    static inline fi_u32 crc32(fi_u32 crc, const fi_u8 *src, fi_u32 src_sz) noexcept {
        return ::freeimg_zlib_crc32(crc, src, src_sz);
    }
};

/* =========================================================================
 * Zero-Copy FileMap & Dynamic Memory Stream
 * ========================================================================= */

class FileMap {
private:
    freeimg_filemap *handle_;

public:
    inline explicit FileMap(freeimg_filemap *raw = nullptr) noexcept : handle_(raw) {}
    inline ~FileMap() noexcept { reset(); }
    FileMap(const FileMap &) = delete;
    FileMap &operator=(const FileMap &) = delete;
    inline FileMap(FileMap &&o) noexcept : handle_(o.handle_) { o.handle_ = nullptr; }
    inline FileMap &operator=(FileMap &&o) noexcept {
        if (this != &o) { reset(); handle_ = o.handle_; o.handle_ = nullptr; }
        return *this;
    }

    static inline FileMap open(const char *path) noexcept { return FileMap(::freeimg_mopen(path)); }
    static inline FileMap open(const wchar_t *path) noexcept { return FileMap(::freeimg_mopen_w(path)); }
    static inline FileMap open_mem(const void *data, std::size_t size) noexcept {
        return FileMap(::freeimg_mopen_mem(data, size));
    }

    inline void reset(freeimg_filemap *raw = nullptr) noexcept {
        if (handle_) ::freeimg_mclose(handle_);
        handle_ = raw;
    }
    inline freeimg_filemap *raw() noexcept { return handle_; }
    inline const freeimg_filemap *raw() const noexcept { return handle_; }
    inline explicit operator bool() const noexcept { return handle_ != nullptr; }

    inline const fi_u8 *data() const noexcept { return ::freeimg_mdata(handle_); }
    inline std::size_t size() const noexcept  { return ::freeimg_msize(handle_); }
    inline std::size_t tell() const noexcept  { return ::freeimg_mtell(handle_); }
    inline int seek(long off, int origin) noexcept { return ::freeimg_mseek(handle_, off, origin); }
    inline std::size_t read(void *dst, std::size_t sz, std::size_t cnt) noexcept {
        return ::freeimg_mread(dst, sz, cnt, handle_);
    }
};

class Memory {
private:
    freeimg_memory *handle_;

public:
    inline explicit Memory(freeimg_memory *raw = nullptr) noexcept : handle_(raw) {}
    inline ~Memory() noexcept { reset(); }
    Memory(const Memory &) = delete;
    Memory &operator=(const Memory &) = delete;
    inline Memory(Memory &&o) noexcept : handle_(o.handle_) { o.handle_ = nullptr; }
    inline Memory &operator=(Memory &&o) noexcept {
        if (this != &o) { reset(); handle_ = o.handle_; o.handle_ = nullptr; }
        return *this;
    }

    static inline Memory open(fi_u8 *data = nullptr, fi_u32 size = 0) noexcept {
        return Memory(::freeimg_open_memory(data, size));
    }

    inline void reset(freeimg_memory *raw = nullptr) noexcept {
        if (handle_) ::freeimg_close_memory(handle_);
        handle_ = raw;
    }
    inline freeimg_memory *raw() noexcept { return handle_; }
    inline const freeimg_memory *raw() const noexcept { return handle_; }
    inline explicit operator bool() const noexcept { return handle_ != nullptr; }

    inline long tell() noexcept { return ::freeimg_tell_memory(handle_); }
    inline bool seek(long off, int origin = SEEK_SET) noexcept {
        return ::freeimg_seek_memory(handle_, off, origin) != 0;
    }
    inline bool acquire(fi_u8 **data, fi_u32 *size) noexcept {
        return ::freeimg_acquire_memory(handle_, data, size) != 0;
    }
    inline unsigned int read(void *buf, unsigned int sz, unsigned int cnt) noexcept {
        return ::freeimg_read_memory(buf, sz, cnt, handle_);
    }
    inline unsigned int write(const void *buf, unsigned int sz, unsigned int cnt) noexcept {
        return ::freeimg_write_memory(buf, sz, cnt, handle_);
    }
};

/* =========================================================================
 * Metadata Tag & Plugin Registry
 * ========================================================================= */

class Tag {
private:
    freeimg_tag *handle_;
    bool owned_;

public:
    inline explicit Tag(freeimg_tag *raw = nullptr, bool take_ownership = true) noexcept
        : handle_(raw), owned_(take_ownership && raw != nullptr) {}
    inline ~Tag() noexcept { reset(); }
    Tag(const Tag &) = delete;
    Tag &operator=(const Tag &) = delete;
    inline Tag(Tag &&o) noexcept : handle_(o.handle_), owned_(o.owned_) {
        o.handle_ = nullptr; o.owned_ = false;
    }
    inline Tag &operator=(Tag &&o) noexcept {
        if (this != &o) {
            reset();
            handle_ = o.handle_; owned_ = o.owned_;
            o.handle_ = nullptr; o.owned_ = false;
        }
        return *this;
    }

    static inline Tag create() noexcept { return Tag(::freeimg_create_tag(), true); }
    inline Tag clone() const noexcept { return Tag(::freeimg_clone_tag(handle_), true); }

    inline void reset(freeimg_tag *raw = nullptr, bool take_ownership = true) noexcept {
        if (owned_ && handle_) ::freeimg_delete_tag(handle_);
        handle_ = raw;
        owned_ = take_ownership && raw != nullptr;
    }
    inline freeimg_tag *raw() noexcept { return handle_; }
    inline const freeimg_tag *raw() const noexcept { return handle_; }
    inline explicit operator bool() const noexcept { return handle_ != nullptr; }

    inline const char *key() const noexcept         { return ::freeimg_get_tag_key(handle_); }
    inline const char *description() const noexcept { return ::freeimg_get_tag_description(handle_); }
    inline fi_u16 id() const noexcept               { return ::freeimg_get_tag_id(handle_); }
    inline freeimg_md_type type() const noexcept    { return ::freeimg_get_tag_type(handle_); }
    inline fi_u32 count() const noexcept            { return ::freeimg_get_tag_count(handle_); }
    inline fi_u32 length() const noexcept           { return ::freeimg_get_tag_length(handle_); }
    inline const void *value() const noexcept       { return ::freeimg_get_tag_value(handle_); }

    inline bool set_key(const char *k) noexcept           { return ::freeimg_set_tag_key(handle_, k) != 0; }
    inline bool set_description(const char *d) noexcept   { return ::freeimg_set_tag_description(handle_, d) != 0; }
    inline bool set_id(fi_u16 v) noexcept                 { return ::freeimg_set_tag_id(handle_, v) != 0; }
    inline bool set_type(freeimg_md_type t) noexcept      { return ::freeimg_set_tag_type(handle_, t) != 0; }
    inline bool set_count(fi_u32 c) noexcept              { return ::freeimg_set_tag_count(handle_, c) != 0; }
    inline bool set_length(fi_u32 l) noexcept             { return ::freeimg_set_tag_length(handle_, l) != 0; }
    inline bool set_value(const void *v) noexcept         { return ::freeimg_set_tag_value(handle_, v) != 0; }

    inline std::string to_string(freeimg_md_model model, const char *make = nullptr) const {
        char buf[512];
        std::size_t n = ::freeimg_tag_to_string_buf(model, handle_, make, buf, sizeof(buf));
        return std::string(buf, n);
    }
};

class Plugins {
public:
    static inline int count() noexcept { return ::freeimg_get_fif_count(); }
    static inline int set_enabled(freeimg_format fif, bool en) noexcept {
        return ::freeimg_set_plugin_enabled(fif, en ? 1 : 0);
    }
    static inline bool is_enabled(freeimg_format fif) noexcept {
        return ::freeimg_is_plugin_enabled(fif) != 0;
    }
    static inline freeimg_format from_format(const char *fmt) noexcept { return ::freeimg_get_fif_from_format(fmt); }
    static inline freeimg_format from_mime(const char *mime) noexcept  { return ::freeimg_get_fif_from_mime(mime); }
    static inline freeimg_format from_filename(const char *f) noexcept { return ::freeimg_get_fif_from_filename(f); }
    static inline freeimg_format from_filename(const wchar_t *f) noexcept { return ::freeimg_get_fif_from_filename_w(f); }
    static inline const char *format_name(freeimg_format fif) noexcept { return ::freeimg_get_format_from_fif(fif); }
    static inline const char *extension_list(freeimg_format fif) noexcept { return ::freeimg_get_fif_extension_list(fif); }
    static inline const char *description(freeimg_format fif) noexcept { return ::freeimg_get_fif_description(fif); }
    static inline const char *mime_type(freeimg_format fif) noexcept { return ::freeimg_get_fif_mime_type(fif); }
    static inline bool supports_reading(freeimg_format fif) noexcept { return ::freeimg_fif_supports_reading(fif) != 0; }
    static inline bool supports_writing(freeimg_format fif) noexcept { return ::freeimg_fif_supports_writing(fif) != 0; }
    static inline bool supports_export_bpp(freeimg_format fif, int bpp) noexcept {
        return ::freeimg_fif_supports_export_bpp(fif, bpp) != 0;
    }
    static inline bool supports_export_type(freeimg_format fif, freeimg_type t) noexcept {
        return ::freeimg_fif_supports_export_type(fif, t) != 0;
    }
    static inline freeimg_format detect(const char *filename, int size = 0) noexcept {
        return ::freeimg_get_file_type(filename, size);
    }
    static inline freeimg_format detect(const wchar_t *filename, int size = 0) noexcept {
        return ::freeimg_get_file_type_w(filename, size);
    }
    static inline freeimg_format detect(Memory &mem, int size = 0) noexcept {
        return ::freeimg_get_file_type_from_memory(mem.raw(), size);
    }
    static inline freeimg_format detect(FileMap &fm, int size = 0) noexcept {
        return ::freeimg_get_file_type_from_mmap(fm.raw(), size);
    }
    static inline bool validate(freeimg_format fif, const char *f) noexcept { return ::freeimg_validate(fif, f) != 0; }
    static inline bool validate(freeimg_format fif, const wchar_t *f) noexcept { return ::freeimg_validate_w(fif, f) != 0; }
    static inline bool validate(freeimg_format fif, Memory &m) noexcept {
        return ::freeimg_validate_from_memory(fif, m.raw()) != 0;
    }
};

/* =========================================================================
 * RAII Bitmap (Allocation, I/O, EXIF/GPS, Conversions, Toolkit)
 * ========================================================================= */

class Bitmap {
private:
    freeimg_bitmap *handle_;
    bool owned_;

public:
    inline explicit Bitmap(freeimg_bitmap *raw = nullptr, bool take_ownership = true) noexcept
        : handle_(raw), owned_(take_ownership && raw != nullptr) {}

    inline ~Bitmap() noexcept { reset(); }

    Bitmap(const Bitmap &) = delete;
    Bitmap &operator=(const Bitmap &) = delete;

    inline Bitmap(Bitmap &&o) noexcept : handle_(o.handle_), owned_(o.owned_) {
        o.handle_ = nullptr;
        o.owned_ = false;
    }

    inline Bitmap &operator=(Bitmap &&o) noexcept {
        if (this != &o) {
            reset();
            handle_ = o.handle_;
            owned_ = o.owned_;
            o.handle_ = nullptr;
            o.owned_ = false;
        }
        return *this;
    }

    inline void reset(freeimg_bitmap *raw = nullptr, bool take_ownership = true) noexcept {
        if (owned_ && handle_) ::freeimg_unload(handle_);
        handle_ = raw;
        owned_ = take_ownership && raw != nullptr;
    }

    inline freeimg_bitmap *release() noexcept {
        freeimg_bitmap *p = handle_;
        handle_ = nullptr;
        owned_ = false;
        return p;
    }

    inline freeimg_bitmap *raw() noexcept { return handle_; }
    inline const freeimg_bitmap *raw() const noexcept { return handle_; }
    inline explicit operator bool() const noexcept { return handle_ != nullptr; }

    /* Factories */
    static inline Bitmap allocate(int w, int h, int bpp,
                                  unsigned rm = 0, unsigned gm = 0, unsigned bm = 0) noexcept {
        return Bitmap(::freeimg_allocate(w, h, bpp, rm, gm, bm));
    }
    static inline Bitmap allocate_t(freeimg_type type, int w, int h, int bpp = 8,
                                    unsigned rm = 0, unsigned gm = 0, unsigned bm = 0) noexcept {
        return Bitmap(::freeimg_allocate_t(type, w, h, bpp, rm, gm, bm));
    }
    static inline Bitmap load(freeimg_format fif, const char *filename, int flags = 0) noexcept {
        return Bitmap(::freeimg_load(fif, filename, flags));
    }
    static inline Bitmap load(freeimg_format fif, const wchar_t *filename, int flags = 0) noexcept {
        return Bitmap(::freeimg_load_w(fif, filename, flags));
    }
    static inline Bitmap load_auto(const char *filename, int flags = 0) noexcept {
        return Bitmap(::freeimg_load_auto(filename, flags));
    }
    static inline Bitmap load_auto(const wchar_t *filename, int flags = 0) noexcept {
        return Bitmap(::freeimg_load_auto_w(filename, flags));
    }
    static inline Bitmap load_from_fp(freeimg_format fif, std::FILE *fp, int flags = 0) noexcept {
        return Bitmap(::freeimg_load_from_fp(fif, fp, flags));
    }
    static inline Bitmap load_from_handle(freeimg_format fif, const freeimg_io *io,
                                          freeimg_handle h, int flags = 0) noexcept {
        return Bitmap(::freeimg_load_from_handle(fif, io, h, flags));
    }
    static inline Bitmap load_from_memory(freeimg_format fif, Memory &mem, int flags = 0) noexcept {
        return Bitmap(::freeimg_load_from_memory(fif, mem.raw(), flags));
    }
    static inline Bitmap load_from_mmap(freeimg_format fif, FileMap &fm, int flags = 0) noexcept {
        return Bitmap(::freeimg_load_from_mmap(fif, fm.raw(), flags));
    }

    inline Bitmap clone() const noexcept { return Bitmap(::freeimg_clone(handle_)); }

    /* Save */
    inline bool save(freeimg_format fif, const char *filename, int flags = 0) const noexcept {
        return ::freeimg_save(fif, handle_, filename, flags) != 0;
    }
    inline bool save(freeimg_format fif, const wchar_t *filename, int flags = 0) const noexcept {
        return ::freeimg_save_w(fif, handle_, filename, flags) != 0;
    }
    inline bool save_to_fp(freeimg_format fif, std::FILE *fp, int flags = 0) const noexcept {
        return ::freeimg_save_to_fp(fif, handle_, fp, flags) != 0;
    }
    inline bool save_to_handle(freeimg_format fif, const freeimg_io *io,
                               freeimg_handle h, int flags = 0) const noexcept {
        return ::freeimg_save_to_handle(fif, handle_, io, h, flags) != 0;
    }
    inline bool save_to_memory(freeimg_format fif, Memory &mem, int flags = 0) const noexcept {
        return ::freeimg_save_to_memory(fif, handle_, mem.raw(), flags) != 0;
    }

    /* Properties */
    inline bool has_pixels() const noexcept          { return ::freeimg_has_pixels(handle_) != 0; }
    inline freeimg_type image_type() const noexcept  { return ::freeimg_get_image_type(handle_); }
    inline freeimg_color_type color_type() const noexcept { return ::freeimg_get_color_type(handle_); }
    inline unsigned int width() const noexcept       { return ::freeimg_get_width(handle_); }
    inline unsigned int height() const noexcept      { return ::freeimg_get_height(handle_); }
    inline unsigned int bpp() const noexcept         { return ::freeimg_get_bpp(handle_); }
    inline unsigned int line() const noexcept        { return ::freeimg_get_line(handle_); }
    inline unsigned int pitch() const noexcept       { return ::freeimg_get_pitch(handle_); }
    inline unsigned int colors_used() const noexcept { return ::freeimg_get_colors_used(handle_); }
    inline std::size_t memory_size() const noexcept  { return ::freeimg_get_memory_size(handle_); }
    inline fi_u8 *bits() noexcept                    { return ::freeimg_get_bits(handle_); }
    inline fi_u8 *scanline(int y) noexcept           { return ::freeimg_get_scanline(handle_, y); }
    inline freeimg_rgbquad *palette() noexcept       { return ::freeimg_get_palette(handle_); }
    inline bool is_transparent() const noexcept      { return ::freeimg_is_transparent(handle_) != 0; }
    inline void set_transparent(bool en) noexcept    { ::freeimg_set_transparent(handle_, en ? 1 : 0); }

    inline bool get_pixel_color(unsigned x, unsigned y, freeimg_rgbquad &val) const noexcept {
        return ::freeimg_get_pixel_color(handle_, x, y, &val) != 0;
    }
    inline bool set_pixel_color(unsigned x, unsigned y, const freeimg_rgbquad &val) noexcept {
        return ::freeimg_set_pixel_color(handle_, x, y, &val) != 0;
    }
    inline bool get_pixel_index(unsigned x, unsigned y, fi_u8 &val) const noexcept {
        return ::freeimg_get_pixel_index(handle_, x, y, &val) != 0;
    }
    inline bool set_pixel_index(unsigned x, unsigned y, fi_u8 val) noexcept {
        return ::freeimg_set_pixel_index(handle_, x, y, &val) != 0;
    }

    /* Conversions, Quantization, Dithering & HDR Tone Mapping */
    inline Bitmap to_4bits() const noexcept     { return Bitmap(::freeimg_convert_to_4bits(handle_)); }
    inline Bitmap to_8bits() const noexcept     { return Bitmap(::freeimg_convert_to_8bits(handle_)); }
    inline Bitmap to_greyscale() const noexcept { return Bitmap(::freeimg_convert_to_greyscale(handle_)); }
    inline Bitmap to_16bits_555() const noexcept{ return Bitmap(::freeimg_convert_to_16bits_555(handle_)); }
    inline Bitmap to_16bits_565() const noexcept{ return Bitmap(::freeimg_convert_to_16bits_565(handle_)); }
    inline Bitmap to_24bits() const noexcept    { return Bitmap(::freeimg_convert_to_24bits(handle_)); }
    inline Bitmap to_32bits() const noexcept    { return Bitmap(::freeimg_convert_to_32bits(handle_)); }
    inline Bitmap to_float() const noexcept     { return Bitmap(::freeimg_convert_to_float(handle_)); }
    inline Bitmap to_rgbf() const noexcept      { return Bitmap(::freeimg_convert_to_rgbf(handle_)); }
    inline Bitmap to_rgbaf() const noexcept     { return Bitmap(::freeimg_convert_to_rgbaf(handle_)); }
    inline Bitmap to_uint16() const noexcept    { return Bitmap(::freeimg_convert_to_uint16(handle_)); }
    inline Bitmap to_rgb16() const noexcept     { return Bitmap(::freeimg_convert_to_rgb16(handle_)); }
    inline Bitmap to_rgba16() const noexcept    { return Bitmap(::freeimg_convert_to_rgba16(handle_)); }
    inline Bitmap to_standard_type(bool scale_linear = true) const noexcept {
        return Bitmap(::freeimg_convert_to_standard_type(handle_, scale_linear ? 1 : 0));
    }
    inline Bitmap to_type(freeimg_type dst, bool scale_linear = true) const noexcept {
        return Bitmap(::freeimg_convert_to_type(handle_, dst, scale_linear ? 1 : 0));
    }

    inline Bitmap threshold(fi_u8 t) const noexcept { return Bitmap(::freeimg_threshold(handle_, t)); }
    inline Bitmap dither(freeimg_dither_algo algo) const noexcept { return Bitmap(::freeimg_dither(handle_, algo)); }
    inline Bitmap quantize(freeimg_quantize algo = FREEIMG_QUANT_WU) const noexcept {
        return Bitmap(::freeimg_color_quantize(handle_, algo));
    }
    inline Bitmap tmo_drago03(double gamma = 2.2, double exposure = 0.0) const noexcept {
        return Bitmap(::freeimg_tmo_drago03(handle_, gamma, exposure));
    }
    inline Bitmap tmo_reinhard05(double intensity = 0.0, double contrast = 0.0) const noexcept {
        return Bitmap(::freeimg_tmo_reinhard05(handle_, intensity, contrast));
    }
    inline Bitmap tmo_fattal02(double color_sat = 0.5, double attenuation = 0.05) const noexcept {
        return Bitmap(::freeimg_tmo_fattal02(handle_, color_sat, attenuation));
    }

    /* Toolkit Geometry & Color */
    inline Bitmap rescale(int w, int h, freeimg_filter flt = FREEIMG_FILTER_CATMULLROM) const noexcept {
        return Bitmap(::freeimg_rescale(handle_, w, h, flt));
    }
    inline Bitmap make_thumbnail(int max_px, bool convert = true) const noexcept {
        return Bitmap(::freeimg_make_thumbnail(handle_, max_px, convert ? 1 : 0));
    }
    inline Bitmap rotate(double angle, const void *bkcolor = nullptr) const noexcept {
        return Bitmap(::freeimg_rotate(handle_, angle, bkcolor));
    }
    inline bool flip_horizontal() noexcept { return ::freeimg_flip_horizontal(handle_) != 0; }
    inline bool flip_vertical() noexcept   { return ::freeimg_flip_vertical(handle_) != 0; }
    inline bool adjust_gamma(double g) noexcept      { return ::freeimg_adjust_gamma(handle_, g) != 0; }
    inline bool adjust_brightness(double p) noexcept { return ::freeimg_adjust_brightness(handle_, p) != 0; }
    inline bool adjust_contrast(double p) noexcept   { return ::freeimg_adjust_contrast(handle_, p) != 0; }
    inline bool invert() noexcept                    { return ::freeimg_invert(handle_) != 0; }
    inline bool histogram(fi_u32 hist[256], freeimg_channel ch = FREEIMG_CHAN_RGB) const noexcept {
        return ::freeimg_get_histogram(handle_, hist, ch) != 0;
    }
    inline Bitmap channel(freeimg_channel ch) const noexcept { return Bitmap(::freeimg_get_channel(handle_, ch)); }
    inline bool set_channel(const Bitmap &src, freeimg_channel ch) noexcept {
        return ::freeimg_set_channel(handle_, const_cast<freeimg_bitmap *>(src.raw()), ch) != 0;
    }
    inline Bitmap copy(int left, int top, int right, int bottom) const noexcept {
        return Bitmap(::freeimg_copy(handle_, left, top, right, bottom));
    }
    inline bool paste(const Bitmap &src, int left, int top, int alpha = 256) noexcept {
        return ::freeimg_paste(handle_, const_cast<freeimg_bitmap *>(src.raw()), left, top, alpha) != 0;
    }
    inline Bitmap composite(bool use_file_bkg = false, const freeimg_rgbquad *app_bk = nullptr,
                            const Bitmap *bg = nullptr) const noexcept {
        return Bitmap(::freeimg_composite(handle_, use_file_bkg ? 1 : 0, app_bk,
                                          bg ? const_cast<freeimg_bitmap *>(bg->raw()) : nullptr));
    }

    /* Viewer Essentials, Spatial Filters & Color Grading */
    inline Bitmap apply_exif_orientation() const noexcept {
        return Bitmap(::freeimg_apply_exif_orientation(handle_));
    }
    inline bool unpremultiply_alpha() noexcept { return ::freeimg_unpremultiply_alpha(handle_) != 0; }
    inline Bitmap auto_crop(const freeimg_rgbquad *bg = nullptr, int tolerance = 0) const noexcept {
        return Bitmap(::freeimg_auto_crop(handle_, bg, tolerance));
    }
    inline bool blend(const Bitmap &src, int left, int top,
                      freeimg_blend_mode mode = FREEIMG_BLEND_NORMAL, double opacity = 1.0) noexcept {
        return ::freeimg_blend(handle_, src.raw(), left, top, mode, opacity) != 0;
    }
    inline Bitmap blur_gaussian(double sigma) const noexcept {
        return Bitmap(::freeimg_blur_gaussian(handle_, sigma));
    }
    inline Bitmap blur_box(int radius) const noexcept {
        return Bitmap(::freeimg_blur_box(handle_, radius));
    }
    inline Bitmap unsharp_mask(double sigma, double amount, int threshold = 0) const noexcept {
        return Bitmap(::freeimg_unsharp_mask(handle_, sigma, amount, threshold));
    }
    inline Bitmap sharpen(double amount = 1.0) const noexcept {
        return Bitmap(::freeimg_sharpen(handle_, amount));
    }
    inline Bitmap median_filter(int radius) const noexcept {
        return Bitmap(::freeimg_median_filter(handle_, radius));
    }
    inline Bitmap bilateral_filter(double sigma_s, double sigma_r) const noexcept {
        return Bitmap(::freeimg_bilateral_filter(handle_, sigma_s, sigma_r));
    }
    inline Bitmap convolve(const double *kernel, int kw, int kh,
                           double divisor = 0.0, double bias = 0.0) const noexcept {
        return Bitmap(::freeimg_convolve(handle_, kernel, kw, kh, divisor, bias));
    }
    inline Bitmap edge_detect(freeimg_edge_method method = FREEIMG_EDGE_SOBEL) const noexcept {
        return Bitmap(::freeimg_edge_detect(handle_, method));
    }
    inline bool adjust_hsl(double hue_deg, double sat_pct, double light_pct) noexcept {
        return ::freeimg_adjust_hsl(handle_, hue_deg, sat_pct, light_pct) != 0;
    }
    inline bool adjust_vibrance(double amount) noexcept {
        return ::freeimg_adjust_vibrance(handle_, amount) != 0;
    }
    inline bool adjust_white_balance(double temp, double tint) noexcept {
        return ::freeimg_adjust_white_balance(handle_, temp, tint) != 0;
    }
    inline bool auto_white_balance() noexcept { return ::freeimg_auto_white_balance(handle_) != 0; }
    inline bool auto_levels(double clip_pct = 0.5) noexcept { return ::freeimg_auto_levels(handle_, clip_pct) != 0; }
    inline bool equalize_histogram() noexcept { return ::freeimg_equalize_histogram(handle_) != 0; }
    inline bool clahe(double clip_limit = 2.5, int tile_size = 64) noexcept {
        return ::freeimg_clahe(handle_, clip_limit, tile_size) != 0;
    }
    inline bool color_matrix(const double m[20]) noexcept { return ::freeimg_color_matrix(handle_, m) != 0; }
    inline bool sepia(double strength = 1.0) noexcept { return ::freeimg_sepia(handle_, strength) != 0; }
    inline bool posterize(int levels) noexcept { return ::freeimg_posterize(handle_, levels) != 0; }
    inline bool vignette(double strength = 0.6, double radius = 0.85) noexcept {
        return ::freeimg_vignette(handle_, strength, radius) != 0;
    }

    /* Geometry Warps, Morphology, Thresholding, Quality Metrics & Perceptual Hash */
    inline Bitmap affine_transform(const double m[6], int dst_w, int dst_h,
                                   freeimg_filter flt = FREEIMG_FILTER_BILINEAR,
                                   const void *bk = nullptr) const noexcept {
        return Bitmap(::freeimg_affine_transform(handle_, m, dst_w, dst_h, flt, bk));
    }
    inline Bitmap perspective_transform(const double h[9], int dst_w, int dst_h,
                                        freeimg_filter flt = FREEIMG_FILTER_BILINEAR,
                                        const void *bk = nullptr) const noexcept {
        return Bitmap(::freeimg_perspective_transform(handle_, h, dst_w, dst_h, flt, bk));
    }
    inline Bitmap morph(freeimg_morph_op op, int radius = 1) const noexcept {
        return Bitmap(::freeimg_morph(handle_, op, radius));
    }
    inline Bitmap threshold_otsu(fi_u8 *out_threshold = nullptr) const noexcept {
        return Bitmap(::freeimg_threshold_otsu(handle_, out_threshold));
    }
    inline Bitmap threshold_adaptive(int block_size = 15, double c_offset = 5.0) const noexcept {
        return Bitmap(::freeimg_threshold_adaptive(handle_, block_size, c_offset));
    }
    inline double compare_psnr(const Bitmap &other) const noexcept {
        return ::freeimg_compare_psnr(handle_, other.raw());
    }
    inline double compare_ssim(const Bitmap &other) const noexcept {
        return ::freeimg_compare_ssim(handle_, other.raw());
    }
    inline fi_u64 perceptual_hash(freeimg_phash_algo algo = FREEIMG_PHASH_PHASH) const noexcept {
        return ::freeimg_perceptual_hash(handle_, algo);
    }
    static inline int phash_distance(fi_u64 a, fi_u64 b) noexcept {
        return ::freeimg_phash_distance(a, b);
    }

    /* 2D Anti-Aliased Drawing & Flood Fill */
    inline bool draw_line(int x0, int y0, int x1, int y1, const freeimg_rgbquad &col,
                          int thickness = 1, bool antialiased = true) noexcept {
        return ::freeimg_draw_line(handle_, x0, y0, x1, y1, &col, thickness, antialiased ? 1 : 0) != 0;
    }
    inline bool draw_rect(int l, int t, int r, int b, const freeimg_rgbquad &col,
                          int thickness = 1, bool filled = false) noexcept {
        return ::freeimg_draw_rect(handle_, l, t, r, b, &col, thickness, filled ? 1 : 0) != 0;
    }
    inline bool draw_circle(int cx, int cy, int rad, const freeimg_rgbquad &col,
                            int thickness = 1, bool filled = false, bool antialiased = true) noexcept {
        return ::freeimg_draw_circle(handle_, cx, cy, rad, &col, thickness, filled ? 1 : 0, antialiased ? 1 : 0) != 0;
    }
    inline bool draw_ellipse(int cx, int cy, int rx, int ry, const freeimg_rgbquad &col,
                             int thickness = 1, bool filled = false, bool antialiased = true) noexcept {
        return ::freeimg_draw_ellipse(handle_, cx, cy, rx, ry, &col, thickness, filled ? 1 : 0, antialiased ? 1 : 0) != 0;
    }
    inline int flood_fill(int x, int y, const freeimg_rgbquad &col, int tolerance = 0) noexcept {
        return ::freeimg_flood_fill(handle_, x, y, &col, tolerance);
    }

    /* Metadata, EXIF 2.32 & GPS Geotagging */
    inline bool set_metadata_kv(freeimg_md_model model, const char *key, const char *val) noexcept {
        return ::freeimg_set_metadata_key_value(model, handle_, key, val) != 0;
    }
    inline unsigned int metadata_count(freeimg_md_model model) const noexcept {
        return ::freeimg_get_metadata_count(model, handle_);
    }
    inline bool clone_metadata_from(const Bitmap &src) noexcept {
        return ::freeimg_clone_metadata(handle_, src.raw()) != 0;
    }
    inline bool gps_get(freeimg_gps_info &out) const noexcept {
        return ::freeimg_gps_get(handle_, &out) != 0;
    }
    inline bool gps_set(const freeimg_gps_info &info) noexcept {
        return ::freeimg_gps_set(handle_, &info) != 0;
    }
    inline bool gps_set_coords(double lat, double lon, double alt = 0.0, bool has_alt = false) noexcept {
        return ::freeimg_gps_set_coords(handle_, lat, lon, alt, has_alt ? 1 : 0) != 0;
    }
    inline bool gps_get_coords(double &lat, double &lon, double &alt, bool &has_alt) const noexcept {
        int ha = 0;
        int ok = ::freeimg_gps_get_coords(handle_, &lat, &lon, &alt, &ha);
        has_alt = (ha != 0);
        return ok != 0;
    }
    inline void gps_clear() noexcept { ::freeimg_gps_clear(handle_); }
    static inline std::string gps_format(const freeimg_gps_info &info) {
        char buf[128];
        std::size_t n = ::freeimg_gps_format(&info, buf, sizeof(buf));
        return std::string(buf, n);
    }
};

/* =========================================================================
 * Multi-Page Bitmap Container
 * ========================================================================= */

class MultiBitmap {
private:
    freeimg_multibitmap *handle_;
    int close_flags_;

public:
    inline explicit MultiBitmap(freeimg_multibitmap *raw = nullptr, int close_flags = 0) noexcept
        : handle_(raw), close_flags_(close_flags) {}
    inline ~MultiBitmap() noexcept { close(close_flags_); }
    MultiBitmap(const MultiBitmap &) = delete;
    MultiBitmap &operator=(const MultiBitmap &) = delete;
    inline MultiBitmap(MultiBitmap &&o) noexcept : handle_(o.handle_), close_flags_(o.close_flags_) {
        o.handle_ = nullptr;
    }
    inline MultiBitmap &operator=(MultiBitmap &&o) noexcept {
        if (this != &o) {
            close(close_flags_);
            handle_ = o.handle_; close_flags_ = o.close_flags_;
            o.handle_ = nullptr;
        }
        return *this;
    }

    static inline MultiBitmap open(freeimg_format fif, const char *filename,
                                   bool create_new, bool read_only,
                                   bool keep_cache = false, int flags = 0) noexcept {
        return MultiBitmap(::freeimg_open_multibitmap(fif, filename, create_new ? 1 : 0,
                                                      read_only ? 1 : 0, keep_cache ? 1 : 0, flags));
    }
    static inline MultiBitmap open(freeimg_format fif, const wchar_t *filename,
                                   bool create_new, bool read_only,
                                   bool keep_cache = false, int flags = 0) noexcept {
        return MultiBitmap(::freeimg_open_multibitmap_w(fif, filename, create_new ? 1 : 0,
                                                        read_only ? 1 : 0, keep_cache ? 1 : 0, flags));
    }

    inline bool close(int flags = 0) noexcept {
        if (!handle_) return true;
        int ok = ::freeimg_close_multibitmap(handle_, flags);
        handle_ = nullptr;
        return ok != 0;
    }
    inline explicit operator bool() const noexcept { return handle_ != nullptr; }
    inline int page_count() const noexcept { return ::freeimg_get_page_count(handle_); }
    inline void append_page(const Bitmap &dib) noexcept {
        ::freeimg_append_page(handle_, const_cast<freeimg_bitmap *>(dib.raw()));
    }
    inline void insert_page(int page, const Bitmap &dib) noexcept {
        ::freeimg_insert_page(handle_, page, const_cast<freeimg_bitmap *>(dib.raw()));
    }
    inline void delete_page(int page) noexcept { ::freeimg_delete_page(handle_, page); }
    inline Bitmap lock_page(int page) noexcept { return Bitmap(::freeimg_lock_page(handle_, page), false); }
    inline void unlock_page(Bitmap &page_dib, bool changed = false) noexcept {
        ::freeimg_unlock_page(handle_, page_dib.release(), changed ? 1 : 0);
    }
    inline bool move_page(int target, int source) noexcept {
        return ::freeimg_move_page(handle_, target, source) != 0;
    }
};

/* =========================================================================
 * Thread-Safe LRU Image Cache & Background Slider Prefetcher
 * ========================================================================= */

class ImageCache {
private:
    freeimg_cache *handle_;
    bool owned_;

public:
    /** @brief Zero-copy RAII lease automatically calling freeimg_cache_release(). */
    class Lease {
    private:
        freeimg_cache  *cache_;
        freeimg_bitmap *dib_;
    public:
        inline Lease(freeimg_cache *c = nullptr, freeimg_bitmap *d = nullptr) noexcept
            : cache_(c), dib_(d) {}
        inline ~Lease() noexcept { reset(); }
        Lease(const Lease &) = delete;
        Lease &operator=(const Lease &) = delete;
        inline Lease(Lease &&o) noexcept : cache_(o.cache_), dib_(o.dib_) {
            o.cache_ = nullptr; o.dib_ = nullptr;
        }
        inline Lease &operator=(Lease &&o) noexcept {
            if (this != &o) {
                reset();
                cache_ = o.cache_; dib_ = o.dib_;
                o.cache_ = nullptr; o.dib_ = nullptr;
            }
            return *this;
        }
        inline void reset() noexcept {
            if (cache_ && dib_) ::freeimg_cache_release(cache_, dib_);
            cache_ = nullptr; dib_ = nullptr;
        }
        inline explicit operator bool() const noexcept { return dib_ != nullptr; }
        inline freeimg_bitmap *raw() const noexcept { return dib_; }
        inline unsigned int width() const noexcept  { return ::freeimg_get_width(dib_); }
        inline unsigned int height() const noexcept { return ::freeimg_get_height(dib_); }
    };

    inline explicit ImageCache(freeimg_cache *raw = nullptr, bool take_ownership = true) noexcept
        : handle_(raw), owned_(take_ownership && raw != nullptr) {}
    inline ~ImageCache() noexcept { reset(); }
    ImageCache(const ImageCache &) = delete;
    ImageCache &operator=(const ImageCache &) = delete;
    inline ImageCache(ImageCache &&o) noexcept : handle_(o.handle_), owned_(o.owned_) {
        o.handle_ = nullptr; o.owned_ = false;
    }

    static inline ImageCache create(std::size_t max_entries, std::size_t max_bytes) noexcept {
        return ImageCache(::freeimg_cache_create(max_entries, max_bytes), true);
    }

    inline void reset(freeimg_cache *raw = nullptr, bool take_ownership = true) noexcept {
        if (owned_ && handle_) ::freeimg_cache_destroy(handle_);
        handle_ = raw;
        owned_ = take_ownership && raw != nullptr;
    }
    inline freeimg_cache *raw() noexcept { return handle_; }
    inline explicit operator bool() const noexcept { return handle_ != nullptr; }

    inline bool put(const char *key, Bitmap &&dib) noexcept {
        freeimg_bitmap *p = dib.release();
        if (!::freeimg_cache_put(handle_, key, p, 1)) { ::freeimg_unload(p); return false; }
        return true;
    }
    inline bool put(const wchar_t *key, Bitmap &&dib) noexcept {
        freeimg_bitmap *p = dib.release();
        if (!::freeimg_cache_put_w(handle_, key, p, 1)) { ::freeimg_unload(p); return false; }
        return true;
    }
    inline Lease acquire(const char *key) noexcept {
        return Lease(handle_, ::freeimg_cache_acquire(handle_, key));
    }
    inline Lease acquire(const wchar_t *key) noexcept {
        return Lease(handle_, ::freeimg_cache_acquire_w(handle_, key));
    }
    inline Bitmap get_clone(const char *key) noexcept {
        return Bitmap(::freeimg_cache_get_clone(handle_, key));
    }
    inline bool contains(const char *key) const noexcept {
        return ::freeimg_cache_contains(handle_, key) != 0;
    }
    inline bool remove(const char *key) noexcept { return ::freeimg_cache_remove(handle_, key) != 0; }
    inline void clear() noexcept { ::freeimg_cache_clear(handle_); }
    inline freeimg_cache_stats stats() const noexcept {
        freeimg_cache_stats s;
        ::freeimg_cache_get_stats(handle_, &s);
        return s;
    }
};

class SliderPrefetcher {
private:
    freeimg_prefetch *handle_;

public:
    inline explicit SliderPrefetcher(freeimg_prefetch *raw = nullptr) noexcept : handle_(raw) {}
    inline ~SliderPrefetcher() noexcept { reset(); }
    SliderPrefetcher(const SliderPrefetcher &) = delete;
    SliderPrefetcher &operator=(const SliderPrefetcher &) = delete;
    inline SliderPrefetcher(SliderPrefetcher &&o) noexcept : handle_(o.handle_) { o.handle_ = nullptr; }

    static inline SliderPrefetcher create(ImageCache *cache = nullptr,
                                          unsigned int max_thumb_dim = 0,
                                          int load_flags = 0,
                                          freeimg_threadpool *pool = nullptr) noexcept {
        return SliderPrefetcher(::freeimg_prefetch_create(cache ? cache->raw() : nullptr,
                                                          pool, max_thumb_dim, load_flags));
    }

    inline void reset(freeimg_prefetch *raw = nullptr) noexcept {
        if (handle_) ::freeimg_prefetch_destroy(handle_);
        handle_ = raw;
    }
    inline explicit operator bool() const noexcept { return handle_ != nullptr; }
    inline void set_callback(freeimg_prefetch_cb cb, void *ctx = nullptr) noexcept {
        ::freeimg_prefetch_set_callback(handle_, cb, ctx);
    }
    inline bool request(const char *filename) noexcept {
        return ::freeimg_prefetch_request(handle_, filename) != 0;
    }
    inline bool request(const wchar_t *filename) noexcept {
        return ::freeimg_prefetch_request_w(handle_, filename) != 0;
    }
    inline bool set_window(const std::vector<const char *> &files, std::size_t current,
                           std::size_t lookbehind, std::size_t lookahead) noexcept {
        return ::freeimg_prefetch_set_window(handle_, files.data(), files.size(),
                                             current, lookbehind, lookahead) != 0;
    }
    inline ImageCache::Lease get_or_load(const char *filename) noexcept {
        return ImageCache::Lease(::freeimg_prefetch_get_cache(handle_),
                                 ::freeimg_prefetch_get_or_load(handle_, filename));
    }
    inline ImageCache::Lease get_or_load(const wchar_t *filename) noexcept {
        return ImageCache::Lease(::freeimg_prefetch_get_cache(handle_),
                                 ::freeimg_prefetch_get_or_load_w(handle_, filename));
    }
    inline void cancel_pending() noexcept { ::freeimg_prefetch_cancel_pending(handle_); }
    inline void wait_idle() noexcept { ::freeimg_prefetch_wait_idle(handle_); }
    inline freeimg_prefetch_stats stats() const noexcept {
        freeimg_prefetch_stats s;
        ::freeimg_prefetch_get_stats(handle_, &s);
        return s;
    }
};

/* =========================================================================
 * Lossless JPEG Transform Helpers
 * ========================================================================= */

class JpegTransform {
public:
    static inline bool transform(const char *src, const char *dst,
                                 freeimg_jpeg_op op, bool perfect = false) noexcept {
        return ::freeimg_jpeg_transform(src, dst, op, perfect ? 1 : 0) != 0;
    }
    static inline bool transform(const wchar_t *src, const wchar_t *dst,
                                 freeimg_jpeg_op op, bool perfect = false) noexcept {
        return ::freeimg_jpeg_transform_w(src, dst, op, perfect ? 1 : 0) != 0;
    }
    static inline bool crop(const char *src, const char *dst,
                            int l, int t, int r, int b) noexcept {
        return ::freeimg_jpeg_crop(src, dst, l, t, r, b) != 0;
    }
};

} /* namespace freeimg */

#endif /* FREEIMGCPP_H */
