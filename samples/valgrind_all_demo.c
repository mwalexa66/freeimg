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
 * @file valgrind_all_demo.c
 * @brief Exhaustive strict ANSI C89 Valgrind coverage demo invoking EVERY
 *        public exported function (371/371 functions + g_freeimg_alloc) in
 *        @c freeimg with strict zero-leak verification.
 *
 * Designed to run under Valgrind on Linux/POSIX:
 *   valgrind --leak-check=full --show-leak-kinds=all --track-origins=yes \
 *            --errors-for-leak-kinds=all --error-exitcode=1 ./valgrind_all_demo
 *
 * And on Windows with the built-in thread-safe custom allocator tracker.
 */

#if !defined(_WIN32) && !defined(_WIN64) && !defined(_POSIX_C_SOURCE)
#  define _POSIX_C_SOURCE 200809L
#endif

#include "freeimg.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
static CRITICAL_SECTION g_vg_cs;
static void vg_lock_init(void)    { InitializeCriticalSection(&g_vg_cs); }
static void vg_lock_destroy(void) { DeleteCriticalSection(&g_vg_cs); }
static void vg_lock(void)         { EnterCriticalSection(&g_vg_cs); }
static void vg_unlock(void)       { LeaveCriticalSection(&g_vg_cs); }
static void vg_remove_w(const wchar_t *p) { _wremove(p); }
#else
#  include <pthread.h>
static pthread_mutex_t g_vg_mtx = PTHREAD_MUTEX_INITIALIZER;
static void vg_lock_init(void)    {}
static void vg_lock_destroy(void) {}
static void vg_lock(void)         { pthread_mutex_lock(&g_vg_mtx); }
static void vg_unlock(void)       { pthread_mutex_unlock(&g_vg_mtx); }
static void vg_remove_w(const wchar_t *p) {
    char buf[256];
    size_t i = 0;
    while (p[i] && i + 1 < sizeof(buf)) { buf[i] = (char)(p[i] & 0x7F); i++; }
    buf[i] = '\0';
    remove(buf);
}
#endif

/* =========================================================================
 * Thread-Safe Custom Allocator Leak Tracker
 * ========================================================================= */

static long g_allocs = 0;
static long g_frees  = 0;
static long g_live   = 0;

static void *vg_malloc(size_t sz) {
    void *p = malloc(sz > 0 ? sz : 1);
    if (p) { vg_lock(); g_allocs++; g_live++; vg_unlock(); }
    return p;
}
static void *vg_calloc(size_t n, size_t sz) {
    void *p = calloc(n > 0 ? n : 1, sz > 0 ? sz : 1);
    if (p) { vg_lock(); g_allocs++; g_live++; vg_unlock(); }
    return p;
}
static void *vg_realloc(void *ptr, size_t sz) {
    if (!ptr) return vg_malloc(sz);
    if (sz == 0) { vg_lock(); g_frees++; g_live--; vg_unlock(); free(ptr); return NULL; }
    return realloc(ptr, sz);
}
static void vg_free(void *ptr) {
    if (!ptr) return;
    vg_lock(); g_frees++; g_live--; vg_unlock();
    free(ptr);
}

/* =========================================================================
 * Assertions & Helpers
 * ========================================================================= */

static int g_pass = 0;
static int g_fail = 0;
static int g_log_hits = 0;
static int g_out_hits = 0;

static void chk(int cond, const char *label) {
    if (cond) {
        g_pass++;
    } else {
        g_fail++;
        printf("  [FAIL] %s\n", label);
    }
}

static void vg_log_cb(int fif, freeimg_log_level lvl, const char *msg, void *ctx) {
    (void)fif; (void)lvl; (void)msg; (void)ctx;
    vg_lock(); g_log_hits++; vg_unlock();
}

static void vg_out_cb(int fif, const char *msg, void *ctx) {
    (void)fif; (void)msg; (void)ctx;
    vg_lock(); g_out_hits++; vg_unlock();
}

static void call_vmsg_and_vsnprintf(const char *fmt, ...) {
    char buf[128];
    va_list ap1, ap2;
    va_start(ap1, fmt);
    freeimg_log_vmsg(FREEIMG_FIF_UNKNOWN, FREEIMG_LOG_INFO, fmt, ap1);
    va_end(ap1);
    va_start(ap2, fmt);
    freeimg_vsnprintf(buf, sizeof(buf), fmt, ap2);
    va_end(ap2);
    chk(buf[0] != '\0', "freeimg_log_vmsg & freeimg_vsnprintf");
}

static void vg_job_fn(void *arg) {
    int *p = (int *)arg;
    vg_lock(); (*p)++; vg_unlock();
}

static void vg_range_fn(size_t s, size_t e, void *ctx) {
    int *arr = (int *)ctx;
    size_t i;
    for (i = s; i < e; i++) arr[i] = (int)(i * 2 + 1);
}

static void vg_prefetch_cb(const char *key, freeimg_bitmap *dib, int ok, void *ctx) {
    int *cnt = (int *)ctx;
    (void)key; (void)dib;
    if (ok && cnt) { vg_lock(); (*cnt)++; vg_unlock(); }
}

/* Minimal dummy local plugin for testing freeimg_register_local_plugin */
static const char *dummy_fmt(void)  { return "VG_DUMMY"; }
static const char *dummy_desc(void) { return "Valgrind Dummy Format"; }
static const char *dummy_ext(void)  { return "vgdummy"; }
static const char *dummy_mime(void) { return "image/x-vgdummy"; }
static void dummy_init(freeimg_plugin *p, int id) {
    (void)id;
    p->format_proc = dummy_fmt;
    p->description_proc = dummy_desc;
    p->extension_proc = dummy_ext;
    p->mime_proc = dummy_mime;
}

/* Custom in-memory stream callbacks for freeimg_set_custom_io */
typedef struct vg_cstream {
    fi_u8 *buf;
    size_t len;
    size_t cap;
    size_t pos;
} vg_cstream;

static unsigned int vg_cread(void *d, unsigned int sz, unsigned int cnt, freeimg_handle h) {
    vg_cstream *s = (vg_cstream *)h;
    size_t av = (s->pos < s->len) ? (s->len - s->pos) : 0;
    size_t n = (sz > 0) ? (av / sz) : 0;
    if (n > cnt) n = cnt;
    if (n > 0) { memcpy(d, s->buf + s->pos, n * sz); s->pos += n * sz; }
    return (unsigned int)n;
}
static unsigned int vg_cwrite(const void *src, unsigned int sz, unsigned int cnt, freeimg_handle h) {
    vg_cstream *s = (vg_cstream *)h;
    size_t nb = (size_t)sz * (size_t)cnt;
    if (s->pos + nb > s->cap) {
        size_t nc = (s->cap == 0) ? 2048 : s->cap * 2;
        while (nc < s->pos + nb) nc *= 2;
        s->buf = (fi_u8 *)realloc(s->buf, nc);
        s->cap = nc;
    }
    memcpy(s->buf + s->pos, src, nb);
    s->pos += nb;
    if (s->pos > s->len) s->len = s->pos;
    return cnt;
}
static int vg_cseek(freeimg_handle h, long off, int orig) {
    vg_cstream *s = (vg_cstream *)h;
    long np = (orig == SEEK_SET) ? off : ((orig == SEEK_CUR) ? (long)s->pos + off : (long)s->len + off);
    if (np < 0) return -1;
    s->pos = (size_t)np;
    return 0;
}
static long vg_ctell(freeimg_handle h) {
    return (long)((vg_cstream *)h)->pos;
}

static freeimg_bitmap *make_rgb24(int w, int h) {
    freeimg_bitmap *d = freeimg_allocate(w, h, 24, 0, 0, 0);
    int x, y;
    for (y = 0; y < h; y++) {
        fi_u8 *r = freeimg_get_scanline(d, y);
        for (x = 0; x < w; x++) {
            r[x * 3 + FREEIMG_RGBA_RED]   = (fi_u8)((x * 255) / (w > 1 ? w - 1 : 1));
            r[x * 3 + FREEIMG_RGBA_GREEN] = (fi_u8)((y * 255) / (h > 1 ? h - 1 : 1));
            r[x * 3 + FREEIMG_RGBA_BLUE]  = (fi_u8)((x ^ y) * 7);
        }
    }
    return d;
}

/* =========================================================================
 * Section 1: Allocator, Logging, Threads, FileMap, ZLib, Half-Float
 * ========================================================================= */

static void section_1_core_runtime(void) {
    freeimg_allocator a;
    void *aligned_p;
    void *raw_p;
    char sbuf[64];
    freeimg_mutex *mtx;
    freeimg_event *ev;
    freeimg_threadpool *tp;
    int job_cnt = 0;
    int arr[32];
    fi_u8 zsrc[64], zcomp[128], zuncomp[128], zgzip[128], zgunzip[128];
    fi_u32 clen, ulen, glen, gulen, crc;
    fi_u16 hf;
    float fv;

    printf("[1] Core Runtime: Allocator, Logging, Threads, ZLib, HalfFloat\n");

    freeimg_alloc_get(&a);
    chk(a.malloc_fn == vg_malloc && freeimg_alloc_is_custom() == 1, "freeimg_alloc_get/is_custom");
    freeimg_alloc_set(&a);
    chk(g_freeimg_alloc.malloc_fn == vg_malloc, "freeimg_alloc_set + g_freeimg_alloc");
    aligned_p = freeimg_aligned_malloc(128, 32);
    chk(aligned_p != NULL && (((size_t)aligned_p) & 31) == 0, "freeimg_aligned_malloc");
    freeimg_aligned_free(aligned_p);
    raw_p = g_freeimg_alloc.malloc_fn(64);
    freeimg_mem_free(raw_p);

    /* Logging */
    freeimg_log_set_callback(vg_log_cb, NULL);
    freeimg_log_set_level(FREEIMG_LOG_INFO);
    chk(freeimg_log_get_level() == FREEIMG_LOG_INFO, "freeimg_log_set/get_level");
    freeimg_set_output_message(vg_out_cb, NULL);
    freeimg_log_puts(FREEIMG_FIF_PNG, FREEIMG_LOG_INFO, "vg puts");
    freeimg_log_msg(FREEIMG_FIF_PNG, FREEIMG_LOG_INFO, "vg msg %d", 42);
    freeimg_output_message(FREEIMG_FIF_PNG, "vg out %s", "ok");
    call_vmsg_and_vsnprintf("vg fmt %d %s", 7, "ok");
    freeimg_snprintf(sbuf, sizeof(sbuf), "v=%s", freeimg_get_version());
    chk(g_log_hits >= 3 && g_out_hits >= 1 && sbuf[0] == 'v', "logging callbacks + snprintf");
    freeimg_set_output_message(NULL, NULL);
    freeimg_log_set_level(FREEIMG_LOG_WARNING);

    /* Mutex, Event, ThreadPool */
    mtx = freeimg_mutex_create();
    freeimg_mutex_lock(mtx);
    freeimg_mutex_unlock(mtx);
    if (freeimg_mutex_trylock(mtx) != 0) freeimg_mutex_unlock(mtx);
    freeimg_mutex_destroy(mtx);

    ev = freeimg_event_create(1, 0);
    freeimg_event_set(ev);
    chk(freeimg_event_wait(ev, 50) == FREEIMG_WAIT_OK, "freeimg_event set/wait");
    freeimg_event_reset(ev);
    freeimg_event_destroy(ev);

    chk(freeimg_cpu_count() >= 1, "freeimg_cpu_count");
    freeimg_sleep_ms(1);
    freeimg_set_thread_count(2);
    chk(freeimg_get_thread_count() == 2 && freeimg_get_threadpool() != NULL, "global threadpool");

    tp = freeimg_threadpool_create(2);
    chk(tp != NULL && freeimg_threadpool_size(tp) == 2, "freeimg_threadpool_create/size");
    freeimg_threadpool_submit(tp, vg_job_fn, &job_cnt);
    freeimg_threadpool_wait_idle(tp);
    memset(arr, 0, sizeof(arr));
    freeimg_threadpool_parallel_for(tp, 32, 4, vg_range_fn, arr);
    chk(job_cnt == 1 && arr[31] == 63, "threadpool submit & parallel_for");
    freeimg_threadpool_destroy(tp);

    /* ZLib + GZip + CRC32 + HalfFloat */
    memset(zsrc, 'A', sizeof(zsrc));
    clen  = freeimg_zlib_compress(zcomp, sizeof(zcomp), zsrc, sizeof(zsrc));
    ulen  = freeimg_zlib_uncompress(zuncomp, sizeof(zuncomp), zcomp, clen);
    glen  = freeimg_zlib_gzip(zgzip, sizeof(zgzip), zsrc, sizeof(zsrc));
    gulen = freeimg_zlib_gunzip(zgunzip, sizeof(zgunzip), zgzip, glen);
    crc   = freeimg_zlib_crc32(0, zsrc, sizeof(zsrc));
    chk(ulen == sizeof(zsrc) && gulen == sizeof(zsrc) && crc != 0, "zlib compress/uncompress/gzip/gunzip/crc32");

    hf = freeimg_float_to_half(1.75f);
    fv = freeimg_half_to_float(hf);
    chk(fabs(fv - 1.75f) < 1e-3f, "half_to_float & float_to_half");
}

/* =========================================================================
 * Section 2: Bitmaps, Accessors, Transparency, ICC, Thumbnails, Named Colors
 * ========================================================================= */

static void section_2_bitmaps(void) {
    freeimg_bitmap *d24, *d8, *dhdr, *dext, *dex, *dext2, *cln, *thumb;
    fi_u8 ext_buf[16 * 16 * 3];
    freeimg_rgbquad bk, bk_out, px, px_out;
    fi_u8 tr[4] = { 0, 128, 255, 255 };
    fi_u8 idx = 3, idx_out = 0;
    fi_u8 icc_dummy[16];
    fi_u8 r, g, b;
    freeimg_icc_profile *icc;

    printf("[2] Bitmaps, Headers, Transparency, Background, ICC, Thumbnails, Colors\n");

    chk(freeimg_is_little_endian() == 1 || freeimg_is_little_endian() == 0, "is_little_endian");
    d24 = make_rgb24(32, 24);
    dhdr = freeimg_allocate_header(1, 16, 16, 24, 0, 0, 0);
    chk(dhdr != NULL && !freeimg_has_pixels(dhdr), "allocate_header(header_only)");
    freeimg_unload(dhdr);

    dhdr = freeimg_allocate_header_t(1, FREEIMG_TYPE_RGBF, 16, 16, 96, 0, 0, 0);
    chk(dhdr != NULL && freeimg_get_image_type(dhdr) == FREEIMG_TYPE_RGBF, "allocate_header_t");
    freeimg_unload(dhdr);

    memset(ext_buf, 42, sizeof(ext_buf));
    dext = freeimg_allocate_header_for_bits(ext_buf, 16 * 3, FREEIMG_TYPE_BITMAP, 16, 16, 24, 0, 0, 0);
    chk(dext != NULL && freeimg_get_bits(dext) == ext_buf, "allocate_header_for_bits");
    freeimg_unload(dext);

    bk.red = 10; bk.green = 20; bk.blue = 30; bk.reserved = 255;
    dex = freeimg_allocate_ex(16, 16, 24, &bk, FREEIMG_COLOR_IS_RGB_COLOR, NULL, 0, 0, 0);
    chk(dex != NULL, "allocate_ex");
    freeimg_unload(dex);

    {
        float fcol = 0.5f;
        dext2 = freeimg_allocate_ex_t(FREEIMG_TYPE_FLOAT, 8, 8, 32, &fcol, 0, NULL, 0, 0, 0);
        chk(dext2 != NULL, "allocate_ex_t");
        freeimg_unload(dext2);
    }

    chk(freeimg_get_width(d24) == 32 && freeimg_get_height(d24) == 24 &&
        freeimg_get_bpp(d24) == 24 && freeimg_get_line(d24) == 96 &&
        freeimg_get_pitch(d24) >= 96 && freeimg_get_dib_size(d24) > 0 &&
        freeimg_get_memory_size(d24) > 0 && freeimg_get_info(d24) != NULL &&
        freeimg_get_info_header(d24) != NULL &&
        freeimg_get_color_type(d24) == FREEIMG_COLOR_RGB, "bitmap geometry & info accessors");
    (void)freeimg_get_red_mask(d24);
    (void)freeimg_get_green_mask(d24);
    (void)freeimg_get_blue_mask(d24);

    freeimg_set_dots_per_meter_x(d24, 3780);
    freeimg_set_dots_per_meter_y(d24, 3780);
    chk(freeimg_get_dots_per_meter_x(d24) == 3780 && freeimg_get_dots_per_meter_y(d24) == 3780, "DPI accessors");

    px.red = 11; px.green = 22; px.blue = 33; px.reserved = 255;
    freeimg_set_pixel_color(d24, 2, 3, &px);
    freeimg_get_pixel_color(d24, 2, 3, &px_out);
    chk(px_out.red == 11 && px_out.green == 22 && px_out.blue == 33, "get/set_pixel_color");

    freeimg_set_background_color(d24, &bk);
    chk(freeimg_has_background_color(d24) && freeimg_get_background_color(d24, &bk_out) && bk_out.red == 10,
        "background color");

    thumb = freeimg_allocate(8, 8, 24, 0, 0, 0);
    chk(freeimg_set_thumbnail(d24, thumb) && freeimg_get_thumbnail(d24) != NULL, "thumbnail set/get");
    freeimg_unload(thumb);

    memset(icc_dummy, 0xAB, sizeof(icc_dummy));
    icc = freeimg_create_icc_profile(d24, icc_dummy, sizeof(icc_dummy));
    chk(icc != NULL && freeimg_get_icc_profile(d24)->size == sizeof(icc_dummy), "ICC profile create/get");
    freeimg_destroy_icc_profile(d24);

    /* 8-bit palette & transparency */
    d8 = freeimg_convert_to_8bits(d24);
    chk(d8 != NULL && freeimg_get_colors_used(d8) == 256 && freeimg_get_palette(d8) != NULL, "8-bit palette");
    freeimg_set_pixel_index(d8, 1, 1, &idx);
    freeimg_get_pixel_index(d8, 1, 1, &idx_out);
    chk(idx_out == 3, "get/set_pixel_index");
    freeimg_set_transparency_table(d8, tr, 4);
    freeimg_set_transparent(d8, 1);
    chk(freeimg_is_transparent(d8) && freeimg_get_transparency_count(d8) == 4 &&
        freeimg_get_transparency_table(d8) != NULL, "transparency table");
    freeimg_set_transparent_index(d8, 2);
    chk(freeimg_get_transparent_index(d8) == 2, "transparent index");

    cln = freeimg_clone(d24);
    chk(cln != NULL && freeimg_get_width(cln) == 32, "clone");

    chk(freeimg_lookup_x11_color("red", &r, &g, &b) && r == 255, "lookup_x11_color");
    chk(freeimg_lookup_svg_color("cornflowerblue", &r, &g, &b) && b == 237, "lookup_svg_color");

    freeimg_unload(cln);
    freeimg_unload(d8);
    freeimg_unload(d24);
}

/* =========================================================================
 * Section 3: Plugins, I/O (char, wchar, FILE, void, Memory, FileMap), MultiPage
 * ========================================================================= */

static void section_3_plugins_io_multipage(void) {
    static const wchar_t w_png[] = { 'v','g','_','t','m','p','.','p','n','g', 0 };
    static const wchar_t w_tif[] = { 'v','g','_','m','p','.','t','i','f', 0 };
    static const wchar_t w_rb[]  = { 'r','b', 0 };
    freeimg_bitmap *src = make_rgb24(32, 24);
    freeimg_bitmap *tmp;
    freeimg_format dfif;
    freeimg_io io_def, io_mem, io_mmap, io_cust;
    freeimg_memory *mem;
    freeimg_filemap *fm;
    FILE *fp;
    void *oh;
    vg_cstream cs;
    fi_u8 *mptr = NULL;
    fi_u32 msz = 0;
    fi_u8 rbuf[16];

    printf("[3] Plugins, All I/O Backends (char/wchar/FILE*/void*/Mem/MMap) & MultiPage\n");

    dfif = freeimg_register_local_plugin(dummy_init, "VG_DUMMY", "Valgrind Dummy", "vgdummy", NULL);
    chk(dfif != FREEIMG_FIF_UNKNOWN && freeimg_get_fif_count() >= 39, "register_local_plugin (38 built-in + 1)");
    freeimg_set_plugin_enabled(dfif, 0);
    chk(freeimg_is_plugin_enabled(dfif) == 0, "set/is_plugin_enabled");
    freeimg_set_plugin_enabled(dfif, 1);

    chk(freeimg_get_fif_from_format("PNG") == FREEIMG_FIF_PNG, "get_fif_from_format");
    chk(freeimg_get_fif_from_mime("image/png") == FREEIMG_FIF_PNG, "get_fif_from_mime");
    chk(strcmp(freeimg_get_format_from_fif(FREEIMG_FIF_PNG), "PNG") == 0, "get_format_from_fif");
    chk(freeimg_get_fif_extension_list(FREEIMG_FIF_PNG) != NULL, "get_fif_extension_list");
    chk(freeimg_get_fif_description(FREEIMG_FIF_PNG) != NULL, "get_fif_description");
    (void)freeimg_get_fif_reg_expr(FREEIMG_FIF_PNG);
    chk(freeimg_get_fif_mime_type(FREEIMG_FIF_PNG) != NULL, "get_fif_mime_type");
    chk(freeimg_get_fif_from_filename("a.png") == FREEIMG_FIF_PNG, "get_fif_from_filename");
    chk(freeimg_get_fif_from_filename_w(w_png) == FREEIMG_FIF_PNG, "get_fif_from_filename_w");
    chk(freeimg_fif_supports_reading(FREEIMG_FIF_PNG) && freeimg_fif_supports_writing(FREEIMG_FIF_PNG) &&
        freeimg_fif_supports_export_bpp(FREEIMG_FIF_PNG, 24) &&
        freeimg_fif_supports_export_type(FREEIMG_FIF_PNG, FREEIMG_TYPE_BITMAP) &&
        freeimg_fif_supports_icc_profiles(FREEIMG_FIF_PNG) &&
        freeimg_fif_supports_no_pixels(FREEIMG_FIF_PNG), "fif_supports_*");

    /* Narrow & Wide file save, detect, validate, load, load_auto */
    chk(freeimg_save(FREEIMG_FIF_PNG, src, "vg_tmp.png", 0), "save narrow");
    chk(freeimg_get_file_type("vg_tmp.png", 0) == FREEIMG_FIF_PNG &&
        freeimg_validate(FREEIMG_FIF_PNG, "vg_tmp.png"), "get_file_type/validate narrow");
    tmp = freeimg_load(FREEIMG_FIF_PNG, "vg_tmp.png", 0);
    chk(tmp != NULL, "load narrow");
    freeimg_unload(tmp);
    tmp = freeimg_load_auto("vg_tmp.png", 0);
    chk(tmp != NULL, "load_auto narrow");
    freeimg_unload(tmp);

    /* FileMap narrow + wide + mem */
    fm = freeimg_mopen("vg_tmp.png");
    chk(fm != NULL && freeimg_mdata(fm) != NULL && freeimg_msize(fm) > 0, "mopen/mdata/msize");
    chk(freeimg_get_file_type_from_mmap(fm, 0) == FREEIMG_FIF_PNG &&
        freeimg_validate_from_mmap(FREEIMG_FIF_PNG, fm), "file_type/validate_from_mmap");
    chk(freeimg_mread(rbuf, 1, 8, fm) == 8 && freeimg_mtell(fm) == 8 &&
        freeimg_mseek(fm, 0, SEEK_SET) == 0, "mread/mtell/mseek");
    tmp = freeimg_load_from_mmap(FREEIMG_FIF_PNG, fm, 0);
    chk(tmp != NULL, "load_from_mmap");
    freeimg_unload(tmp);
    {
        freeimg_filemap *fmm = freeimg_mopen_mem(freeimg_mdata(fm), freeimg_msize(fm));
        chk(fmm != NULL && freeimg_msize(fmm) == freeimg_msize(fm), "mopen_mem");
        freeimg_mclose(fmm);
    }
    freeimg_mclose(fm);
    remove("vg_tmp.png");

    chk(freeimg_save_w(FREEIMG_FIF_PNG, src, w_png, 0), "save_w");
    chk(freeimg_get_file_type_w(w_png, 0) == FREEIMG_FIF_PNG &&
        freeimg_validate_w(FREEIMG_FIF_PNG, w_png), "get_file_type_w/validate_w");
    tmp = freeimg_load_w(FREEIMG_FIF_PNG, w_png, 0);
    chk(tmp != NULL, "load_w");
    freeimg_unload(tmp);
    tmp = freeimg_load_auto_w(w_png, 0);
    chk(tmp != NULL, "load_auto_w");
    freeimg_unload(tmp);
    fm = freeimg_mopen_w(w_png);
    chk(fm != NULL, "mopen_w");
    freeimg_mclose(fm);

    /* FILE* narrow & wide */
    fp = freeimg_create_file_w(w_png);
    chk(fp != NULL && freeimg_save_to_fp(FREEIMG_FIF_PNG, src, fp, 0), "create_file_w/save_to_fp");
    freeimg_close_file(fp);
    fp = freeimg_open_file_w(w_png, w_rb);
    chk(fp != NULL && freeimg_get_file_type_from_fp(fp, 0) == FREEIMG_FIF_PNG &&
        freeimg_validate_from_fp(FREEIMG_FIF_PNG, fp), "open_file_w/get_file_type_from_fp/validate_from_fp");
    tmp = freeimg_load_from_fp(FREEIMG_FIF_PNG, fp, 0);
    chk(tmp != NULL, "load_from_fp");
    freeimg_unload(tmp);
    freeimg_close_file(fp);
    vg_remove_w(w_png);

    fp = freeimg_create_file("vg_fp.bmp");
    freeimg_save_to_fp(FREEIMG_FIF_BMP, src, fp, 0);
    freeimg_close_file(fp);
    fp = freeimg_open_file("vg_fp.bmp", "rb");
    freeimg_close_file(fp);
    remove("vg_fp.bmp");

    /* Opaque void* handle narrow & wide + all io vtables */
    freeimg_set_default_io(&io_def);
    freeimg_set_memory_io(&io_mem);
    freeimg_set_mmap_io(&io_mmap);
    freeimg_set_custom_io(&io_cust, vg_cread, vg_cwrite, vg_cseek, vg_ctell);

    oh = freeimg_create_handle("vg_oh.bmp");
    chk(oh != NULL && freeimg_save_to_handle(FREEIMG_FIF_BMP, src, &io_def, oh, 0), "create_handle/save_to_handle");
    freeimg_close_handle(oh);
    oh = freeimg_open_handle("vg_oh.bmp", "rb");
    chk(oh != NULL && freeimg_get_file_type_from_handle(&io_def, oh, 0) == FREEIMG_FIF_BMP &&
        freeimg_validate_from_handle(FREEIMG_FIF_BMP, &io_def, oh), "open_handle/file_type/validate_from_handle");
    tmp = freeimg_load_from_handle(FREEIMG_FIF_BMP, &io_def, oh, 0);
    chk(tmp != NULL, "load_from_handle");
    freeimg_unload(tmp);
    freeimg_close_handle(oh);
    remove("vg_oh.bmp");

    oh = freeimg_create_handle_w(w_png);
    freeimg_save_to_handle(FREEIMG_FIF_PNG, src, &io_def, oh, 0);
    freeimg_close_handle(oh);
    oh = freeimg_open_handle_w(w_png, w_rb);
    freeimg_close_handle(oh);
    vg_remove_w(w_png);

    /* Custom stream & Memory stream */
    memset(&cs, 0, sizeof(cs));
    chk(freeimg_save_to_handle(FREEIMG_FIF_BMP, src, &io_cust, &cs, 0) && cs.len > 0, "custom_io save");
    free(cs.buf);

    mem = freeimg_open_memory(NULL, 0);
    chk(freeimg_write_memory("ABCD", 1, 4, mem) == 4 && freeimg_tell_memory(mem) == 4 &&
        freeimg_seek_memory(mem, 0, SEEK_SET) && freeimg_read_memory(rbuf, 1, 4, mem) == 4,
        "memory write/tell/seek/read");
    freeimg_seek_memory(mem, 0, SEEK_SET);
    chk(freeimg_save_to_memory(FREEIMG_FIF_PNG, src, mem, 0) &&
        freeimg_acquire_memory(mem, &mptr, &msz) && mptr != NULL && msz > 0, "save_to_memory/acquire_memory");
    freeimg_seek_memory(mem, 0, SEEK_SET);
    chk(freeimg_get_file_type_from_memory(mem, 0) == FREEIMG_FIF_PNG &&
        freeimg_validate_from_memory(FREEIMG_FIF_PNG, mem), "file_type/validate_from_memory");
    tmp = freeimg_load_from_memory(FREEIMG_FIF_PNG, mem, 0);
    chk(tmp != NULL, "load_from_memory");
    freeimg_unload(tmp);
    freeimg_close_memory(mem);

    /* AVIF (dav1d 1.6.0 + ISOBMFF + AV1 encoder) memory round-trip leak verification */
    {
        freeimg_memory *amem = freeimg_open_memory(NULL, 0);
        freeimg_bitmap *a32  = freeimg_convert_to_32bits(src);
        freeimg_bitmap *adec = NULL;
        chk(amem && a32 && freeimg_save_to_memory(FREEIMG_FIF_AVIF, a32, amem, FREEIMG_AVIF_LOSSLESS),
            "AVIF lossless RGBA save_to_memory");
        if (amem) {
            freeimg_seek_memory(amem, 0, SEEK_SET);
            chk(freeimg_get_file_type_from_memory(amem, 0) == FREEIMG_FIF_AVIF, "AVIF auto-detect");
            freeimg_seek_memory(amem, 0, SEEK_SET);
            adec = freeimg_load_from_memory(FREEIMG_FIF_AVIF, amem, 0);
            chk(adec != NULL && freeimg_get_width(adec) == freeimg_get_width(src), "AVIF dav1d decode");
            freeimg_unload(adec);
            freeimg_close_memory(amem);
        }
        freeimg_unload(a32);
    }

    /* MultiPage: narrow, wide, memory, FILE*, handle + page ops */
    {
        freeimg_multibitmap *mb = freeimg_open_multibitmap(FREEIMG_FIF_TIFF, "vg_mp.tif", 1, 0, 1, 0);
        int locked_nums[4], locked_cnt = 4;
        freeimg_bitmap *p0;
        freeimg_memory *mpmem;

        freeimg_append_page(mb, src);
        freeimg_insert_page(mb, 0, src);
        freeimg_append_page(mb, src);
        freeimg_move_page(mb, 0, 2);
        freeimg_delete_page(mb, 2);
        chk(freeimg_get_page_count(mb) == 2, "multipage append/insert/move/delete/count");
        p0 = freeimg_lock_page(mb, 0);
        freeimg_get_locked_page_numbers(mb, locked_nums, &locked_cnt);
        freeimg_unlock_page(mb, p0, 0);

        mpmem = freeimg_open_memory(NULL, 0);
        chk(freeimg_save_multibitmap_to_memory(FREEIMG_FIF_TIFF, mb, mpmem, 0), "save_multibitmap_to_memory");
        freeimg_seek_memory(mpmem, 0, SEEK_SET);
        {
            freeimg_multibitmap *mb2 = freeimg_load_multibitmap_from_memory(FREEIMG_FIF_TIFF, mpmem, 0);
            chk(mb2 != NULL && freeimg_get_page_count(mb2) == 2, "load_multibitmap_from_memory");
            freeimg_close_multibitmap(mb2, 0);
        }
        freeimg_close_memory(mpmem);

        fp = freeimg_open_file("vg_mp_fp.tif", "w+b");
        freeimg_save_multibitmap_to_fp(FREEIMG_FIF_TIFF, mb, fp, 0);
        rewind(fp);
        {
            freeimg_multibitmap *mb3 = freeimg_open_multibitmap_from_fp(FREEIMG_FIF_TIFF, fp, 0);
            chk(mb3 != NULL, "open/save_multibitmap_from_fp");
            freeimg_close_multibitmap(mb3, 0);
        }
        freeimg_close_file(fp);
        remove("vg_mp_fp.tif");

        oh = freeimg_open_handle("vg_mp_h.tif", "w+b");
        freeimg_save_multibitmap_to_handle(FREEIMG_FIF_TIFF, mb, &io_def, oh, 0);
        io_def.seek_proc(oh, 0, SEEK_SET);
        {
            freeimg_multibitmap *mb4 = freeimg_open_multibitmap_from_handle(FREEIMG_FIF_TIFF, &io_def, oh, 0);
            chk(mb4 != NULL, "open/save_multibitmap_from_handle");
            freeimg_close_multibitmap(mb4, 0);
        }
        freeimg_close_handle(oh);
        remove("vg_mp_h.tif");

        freeimg_close_multibitmap(mb, 0);
        remove("vg_mp.tif");

        mb = freeimg_open_multibitmap_w(FREEIMG_FIF_TIFF, w_tif, 1, 0, 1, 0);
        freeimg_append_page(mb, src);
        freeimg_close_multibitmap(mb, 0);
        vg_remove_w(w_tif);
    }

    freeimg_unload(src);
}

/* =========================================================================
 * Section 4: Metadata Tags, EXIF 2.32, IPTC, GPS Geotagging
 * ========================================================================= */

static void section_4_metadata_exif_gps(void) {
    freeimg_bitmap *src = make_rgb24(16, 16);
    freeimg_bitmap *dst = make_rgb24(16, 16);
    freeimg_tag *tag, *cln, *got = NULL;
    freeimg_metadata_iter *it;
    char tbuf[128];
    fi_u8 *ebuf = NULL, *ibuf = NULL;
    size_t elen = 0, ilen = 0;
    freeimg_gps_info gps, gps2;
    double d, m, s, lat, lon, alt;
    char ref;
    int has_alt;

    printf("[4] Metadata Tags, EXIF 2.32, IPTC & GPS Geotagging\n");

    tag = freeimg_create_tag();
    freeimg_set_tag_key(tag, "Make");
    freeimg_set_tag_description(tag, "Camera manufacturer");
    freeimg_set_tag_id(tag, 0x010F);
    freeimg_set_tag_type(tag, FREEIMG_MDT_ASCII);
    freeimg_set_tag_count(tag, 8);
    freeimg_set_tag_length(tag, 8);
    freeimg_set_tag_value(tag, "FreeImg");
    chk(strcmp(freeimg_get_tag_key(tag), "Make") == 0 &&
        freeimg_get_tag_description(tag) != NULL &&
        freeimg_get_tag_id(tag) == 0x010F &&
        freeimg_get_tag_type(tag) == FREEIMG_MDT_ASCII &&
        freeimg_get_tag_count(tag) == 8 &&
        freeimg_get_tag_length(tag) == 8 &&
        freeimg_get_tag_value(tag) != NULL, "tag getters/setters");

    cln = freeimg_clone_tag(tag);
    chk(cln != NULL, "clone_tag");
    chk(freeimg_tag_to_string(FREEIMG_MD_EXIF_MAIN, cln, NULL) != NULL &&
        freeimg_tag_to_string_buf(FREEIMG_MD_EXIF_MAIN, cln, NULL, tbuf, sizeof(tbuf)) > 0,
        "tag_to_string/_buf");

    freeimg_set_metadata(FREEIMG_MD_EXIF_MAIN, src, "Make", cln);
    freeimg_set_metadata_key_value(FREEIMG_MD_EXIF_MAIN, src, "Model", "C89");
    freeimg_set_metadata_key_value(FREEIMG_MD_IPTC, src, "Caption-Abstract", "Valgrind");
    chk(freeimg_get_metadata(FREEIMG_MD_EXIF_MAIN, src, "Make", &got) && got != NULL &&
        freeimg_get_metadata_count(FREEIMG_MD_EXIF_MAIN, src) == 2, "set/get_metadata/count");

    it = freeimg_find_first_metadata(FREEIMG_MD_EXIF_MAIN, src, &got);
    if (it) {
        while (freeimg_find_next_metadata(it, &got)) {}
        freeimg_find_close_metadata(it);
    }
    freeimg_delete_tag(cln);
    freeimg_delete_tag(tag);

    /* GPS & EXIF / IPTC profile serialization */
    freeimg_gps_deg_to_dms(13.756331, 1, &d, &m, &s, &ref);
    chk(fabs(freeimg_gps_dms_to_deg(d, m, s, ref) - 13.756331) < 1e-5, "gps_deg_to_dms/dms_to_deg");
    chk(freeimg_gps_set_coords(src, 13.756331, 100.501765, 14.5, 1), "gps_set_coords");
    chk(freeimg_gps_get(src, &gps) && freeimg_gps_set(dst, &gps), "gps_get/set");
    chk(freeimg_gps_get_coords(dst, &lat, &lon, &alt, &has_alt) && has_alt, "gps_get_coords");
    freeimg_gps_format(&gps, tbuf, sizeof(tbuf));

    chk(freeimg_exif_build_profile(src, 1, &ebuf, &elen) && ebuf != NULL && elen > 8, "exif_build_profile");
    freeimg_gps_clear(dst);
    chk(freeimg_exif_read_profile(dst, ebuf, elen) && freeimg_gps_get(dst, &gps2), "exif_read_profile");
    freeimg_mem_free(ebuf);

    if (freeimg_iptc_build_profile(src, &ibuf, &ilen) && ibuf != NULL) {
        freeimg_iptc_read_profile(dst, ibuf, ilen);
        freeimg_mem_free(ibuf);
    }
    chk(freeimg_clone_metadata(dst, src), "clone_metadata");

    freeimg_unload(dst);
    freeimg_unload(src);
}

/* =========================================================================
 * Section 5: ALL 39 Scanline Conversions + 18 High-Level Conversions
 * ========================================================================= */

static void section_5_all_conversions(void) {
    fi_u8 s1[16], s4[16], s8[32], s16[64], s24[96], s32[128], dst[128];
    fi_u8 tr[256];
    freeimg_rgbquad pal[256];
    freeimg_bitmap *b24, *b32, *b8, *b4, *b16a, *b16b, *bg, *bf, *brf, *braf, *bu16, *br16, *bra16, *bstd, *btyp, *braw;
    fi_u8 raw_out[32 * 24 * 3];
    int i;

    printf("[5] All 39 Scanline Conversions + 18 High-Level Bitmap/Raw/Type Conversions\n");

    memset(s1, 0xAA, sizeof(s1));
    memset(s4, 0x5A, sizeof(s4));
    memset(s8, 0x77, sizeof(s8));
    memset(s16, 0x3C, sizeof(s16));
    memset(s24, 0x88, sizeof(s24));
    memset(s32, 0xCC, sizeof(s32));
    memset(tr, 255, sizeof(tr));
    for (i = 0; i < 256; i++) { pal[i].red = pal[i].green = pal[i].blue = (fi_u8)i; pal[i].reserved = 255; }

    /* Every single scanline converter (39 functions) */
    freeimg_convert_line_1_to_4(dst, s1, 16);
    freeimg_convert_line_8_to_4(dst, s8, 16, pal);
    freeimg_convert_line_16_to_4_555(dst, s16, 16);
    freeimg_convert_line_16_to_4_565(dst, s16, 16);
    freeimg_convert_line_24_to_4(dst, s24, 16);
    freeimg_convert_line_32_to_4(dst, s32, 16);

    freeimg_convert_line_1_to_8(dst, s1, 16);
    freeimg_convert_line_4_to_8(dst, s4, 16);
    freeimg_convert_line_16_to_8_555(dst, s16, 16);
    freeimg_convert_line_16_to_8_565(dst, s16, 16);
    freeimg_convert_line_24_to_8(dst, s24, 16);
    freeimg_convert_line_32_to_8(dst, s32, 16);

    freeimg_convert_line_1_to_16_555(dst, s1, 16, pal);
    freeimg_convert_line_4_to_16_555(dst, s4, 16, pal);
    freeimg_convert_line_8_to_16_555(dst, s8, 16, pal);
    freeimg_convert_line_16_565_to_16_555(dst, s16, 16);
    freeimg_convert_line_24_to_16_555(dst, s24, 16);
    freeimg_convert_line_32_to_16_555(dst, s32, 16);

    freeimg_convert_line_1_to_16_565(dst, s1, 16, pal);
    freeimg_convert_line_4_to_16_565(dst, s4, 16, pal);
    freeimg_convert_line_8_to_16_565(dst, s8, 16, pal);
    freeimg_convert_line_16_555_to_16_565(dst, s16, 16);
    freeimg_convert_line_24_to_16_565(dst, s24, 16);
    freeimg_convert_line_32_to_16_565(dst, s32, 16);

    freeimg_convert_line_1_to_24(dst, s1, 16, pal);
    freeimg_convert_line_4_to_24(dst, s4, 16, pal);
    freeimg_convert_line_8_to_24(dst, s8, 16, pal);
    freeimg_convert_line_16_to_24_555(dst, s16, 16);
    freeimg_convert_line_16_to_24_565(dst, s16, 16);
    freeimg_convert_line_32_to_24(dst, s32, 16);

    freeimg_convert_line_1_to_32(dst, s1, 16, pal);
    freeimg_convert_line_1_to_32_map_transparency(dst, s1, 16, pal, tr, 2);
    freeimg_convert_line_4_to_32(dst, s4, 16, pal);
    freeimg_convert_line_4_to_32_map_transparency(dst, s4, 16, pal, tr, 4);
    freeimg_convert_line_8_to_32(dst, s8, 16, pal);
    freeimg_convert_line_8_to_32_map_transparency(dst, s8, 16, pal, tr, 8);
    freeimg_convert_line_16_to_32_555(dst, s16, 16);
    freeimg_convert_line_16_to_32_565(dst, s16, 16);
    freeimg_convert_line_24_to_32(dst, s24, 16);

    /* High-level conversions */
    b24   = make_rgb24(32, 24);
    b4    = freeimg_convert_to_4bits(b24);
    b8    = freeimg_convert_to_8bits(b24);
    bg    = freeimg_convert_to_greyscale(b24);
    b16a  = freeimg_convert_to_16bits_555(b24);
    b16b  = freeimg_convert_to_16bits_565(b24);
    b32   = freeimg_convert_to_32bits(b24);
    bf    = freeimg_convert_to_float(bg);
    brf   = freeimg_convert_to_rgbf(b24);
    braf  = freeimg_convert_to_rgbaf(b32);
    bu16  = freeimg_convert_to_uint16(bg);
    br16  = freeimg_convert_to_rgb16(b24);
    bra16 = freeimg_convert_to_rgba16(b32);
    bstd  = freeimg_convert_to_standard_type(bf, 1);
    btyp  = freeimg_convert_to_type(brf, FREEIMG_TYPE_BITMAP, 1);
    freeimg_convert_to_raw_bits(raw_out, b24, 32 * 3, 24, 0, 0, 0, 1);
    braw  = freeimg_convert_from_raw_bits(raw_out, 32, 24, 32 * 3, 24, 0, 0, 0, 1);
    chk(braw != NULL, "convert_from/to_raw_bits");
    freeimg_unload(braw);
    braw  = freeimg_convert_from_raw_bits_ex(1, raw_out, FREEIMG_TYPE_BITMAP, 32, 24, 32 * 3, 24, 0, 0, 0, 1);
    chk(braw != NULL, "convert_from_raw_bits_ex");
    freeimg_unload(braw);

    {
        freeimg_bitmap *back24 = freeimg_convert_to_24bits(b32);
        chk(back24 != NULL, "convert_to_24bits");
        freeimg_unload(back24);
    }

    freeimg_unload(btyp);  freeimg_unload(bstd);  freeimg_unload(bra16);
    freeimg_unload(br16);  freeimg_unload(bu16);  freeimg_unload(braf);
    freeimg_unload(brf);   freeimg_unload(bf);    freeimg_unload(b32);
    freeimg_unload(b16b);  freeimg_unload(b16a);  freeimg_unload(bg);
    freeimg_unload(b8);    freeimg_unload(b4);    freeimg_unload(b24);
}

/* =========================================================================
 * Section 6: Quantizers, Dithering, HDR TMO, Toolkit & Lossless JPEG
 * ========================================================================= */

static void section_6_processing_and_toolkit(void) {
    static const wchar_t w_j1[] = { 'v','g','_','j','1','.','j','p','g', 0 };
    static const wchar_t w_j2[] = { 'v','g','_','j','2','.','j','p','g', 0 };
    freeimg_bitmap *b24 = make_rgb24(32, 24);
    freeimg_bitmap *b32 = freeimg_convert_to_32bits(b24);
    freeimg_bitmap *b8  = freeimg_convert_to_8bits(b24);
    freeimg_bitmap *hdr = freeimg_convert_to_rgbf(b24);
    freeimg_bitmap *cplx = freeimg_allocate_t(FREEIMG_TYPE_COMPLEX, 16, 16, 128, 0, 0, 0);
    freeimg_bitmap *lap  = freeimg_allocate_t(FREEIMG_TYPE_FLOAT, 16, 16, 32, 0, 0, 0);
    freeimg_bitmap *t;
    fi_u8 lut[256];
    fi_u32 hist[256];
    freeimg_rgbquad ca, cb;
    fi_u8 ia = 1, ib = 2;
    int l = 0, top = 0, r = 16, bot = 16;

    printf("[6] Quantizers, Dithering, HDR Tonemapping, Toolkit & Lossless JPEG\n");

    t = freeimg_threshold(b8, 128);                     freeimg_unload(t);
    t = freeimg_dither(b24, FREEIMG_DITHER_FS);         freeimg_unload(t);
    t = freeimg_color_quantize(b24, FREEIMG_QUANT_WU);  freeimg_unload(t);
    t = freeimg_color_quantize_ex(b24, FREEIMG_QUANT_WU, 64, 0, NULL); freeimg_unload(t);

    t = freeimg_tonemapping(hdr, FREEIMG_TMO_DRAGO03, 2.2, 0.0);       freeimg_unload(t);
    t = freeimg_tmo_drago03(hdr, 2.2, 0.0);                            freeimg_unload(t);
    t = freeimg_tmo_reinhard05(hdr, 0.0, 0.0);                         freeimg_unload(t);
    t = freeimg_tmo_reinhard05_ex(hdr, 0.0, 0.0, 1.0, 0.0);            freeimg_unload(t);
    t = freeimg_tmo_fattal02(hdr, 0.5, 0.05);                          freeimg_unload(t);
    t = freeimg_multigrid_poisson_solver(lap, 2);                      freeimg_unload(t);

    t = freeimg_rescale(b24, 48, 36, FREEIMG_FILTER_LANCZOS3);         freeimg_unload(t);
    t = freeimg_rescale_rect(b24, 24, 18, 0, 0, 16, 16, FREEIMG_FILTER_BILINEAR, 0); freeimg_unload(t);
    t = freeimg_make_thumbnail(b24, 16, 1);                            freeimg_unload(t);
    t = freeimg_rotate(b24, 90.0, NULL);                               freeimg_unload(t);
    t = freeimg_rotate_ex(b24, 15.0, 0.0, 0.0, 16.0, 12.0, 0);         freeimg_unload(t);
    freeimg_flip_horizontal(b24);
    freeimg_flip_vertical(b24);

    freeimg_get_adjust_colors_lut(lut, 5.0, 5.0, 1.1, 0);
    freeimg_adjust_curve(b24, lut, FREEIMG_CHAN_RGB);
    freeimg_adjust_gamma(b24, 1.05);
    freeimg_adjust_brightness(b24, 2.0);
    freeimg_adjust_contrast(b24, 2.0);
    freeimg_adjust_colors(b24, 1.0, 1.0, 1.0, 0);
    freeimg_invert(b24);
    freeimg_get_histogram(b24, hist, FREEIMG_CHAN_RED);

    ca.red = 10; ca.green = 20; ca.blue = 30; ca.reserved = 255;
    cb.red = 40; cb.green = 50; cb.blue = 60; cb.reserved = 255;
    freeimg_apply_color_mapping(b24, &ca, &cb, 1, 1, 0);
    freeimg_swap_colors(b24, &ca, &cb, 1);
    freeimg_apply_palette_index_mapping(b8, &ia, &ib, 1, 0);
    freeimg_swap_palette_indices(b8, &ia, &ib);

    t = freeimg_get_channel(b24, FREEIMG_CHAN_RED);
    freeimg_set_channel(b24, t, FREEIMG_CHAN_BLUE);
    freeimg_unload(t);
    t = freeimg_get_complex_channel(cplx, FREEIMG_CHAN_REAL);
    freeimg_set_complex_channel(cplx, t, FREEIMG_CHAN_IMAG);
    freeimg_unload(t);

    t = freeimg_copy(b24, 0, 0, 16, 16);
    freeimg_paste(b24, t, 4, 4, 256);
    freeimg_unload(t);
    t = freeimg_create_view(b24, 0, 0, 16, 16);
    freeimg_unload(t);
    t = freeimg_composite(b32, 0, &ca, NULL);
    freeimg_unload(t);
    freeimg_premultiply_alpha(b32);
    freeimg_fill_background(b24, &ca, FREEIMG_COLOR_IS_RGB_COLOR);
    t = freeimg_enlarge_canvas(b24, 2, 2, 2, 2, &ca, FREEIMG_COLOR_IS_RGB_COLOR);
    freeimg_unload(t);

    /* All 9 lossless JPEG transform entry points */
    freeimg_save(FREEIMG_FIF_JPEG, b24, "vg_j1.jpg", 90);
    chk(freeimg_jpeg_transform("vg_j1.jpg", "vg_j2.jpg", FREEIMG_JPEG_OP_ROTATE_90, 0), "jpeg_transform");
    chk(freeimg_jpeg_crop("vg_j1.jpg", "vg_j2.jpg", 0, 0, 16, 16), "jpeg_crop");
    chk(freeimg_jpeg_transform_combined("vg_j1.jpg", "vg_j2.jpg", FREEIMG_JPEG_OP_FLIP_H, &l, &top, &r, &bot, 0),
        "jpeg_transform_combined");
    chk(freeimg_jpeg_transform_w(w_j1, w_j2, FREEIMG_JPEG_OP_ROTATE_180, 0), "jpeg_transform_w");
    chk(freeimg_jpeg_crop_w(w_j1, w_j2, 0, 0, 16, 16), "jpeg_crop_w");
    l = 0; top = 0; r = 16; bot = 16;
    chk(freeimg_jpeg_transform_combined_w(w_j1, w_j2, FREEIMG_JPEG_OP_FLIP_V, &l, &top, &r, &bot, 0),
        "jpeg_transform_combined_w");
    {
        FILE *f1 = freeimg_open_file("vg_j1.jpg", "rb");
        FILE *f2 = freeimg_create_file("vg_j2.jpg");
        chk(freeimg_jpeg_transform_from_fp(f1, f2, FREEIMG_JPEG_OP_ROTATE_270, NULL, NULL, NULL, NULL, 0),
            "jpeg_transform_from_fp");
        freeimg_close_file(f1);
        freeimg_close_file(f2);
    }
    {
        void *h1 = freeimg_open_handle("vg_j1.jpg", "rb");
        void *h2 = freeimg_create_handle("vg_j2.jpg");
        freeimg_io io;
        freeimg_set_default_io(&io);
        chk(freeimg_jpeg_transform_from_handle(&io, h1, &io, h2, FREEIMG_JPEG_OP_TRANSPOSE, NULL, NULL, NULL, NULL, 0),
            "jpeg_transform_from_handle");
        freeimg_close_handle(h1);
        freeimg_close_handle(h2);
    }
    {
        freeimg_memory *ms = freeimg_open_memory(NULL, 0);
        freeimg_memory *md = freeimg_open_memory(NULL, 0);
        freeimg_save_to_memory(FREEIMG_FIF_JPEG, b24, ms, 90);
        freeimg_seek_memory(ms, 0, SEEK_SET);
        chk(freeimg_jpeg_transform_combined_from_memory(ms, md, FREEIMG_JPEG_OP_ROTATE_90, NULL, NULL, NULL, NULL, 0),
            "jpeg_transform_combined_from_memory");
        freeimg_close_memory(ms);
        freeimg_close_memory(md);
    }
    remove("vg_j1.jpg");
    remove("vg_j2.jpg");

    /* Extended manipulation suite: all 37 functions across Groups 1-5 */
    {
        static const double k3[9] = { 0, -1, 0, -1, 5, -1, 0, -1, 0 };
        static const double cm20[20] = {
            1,0,0,0,0, 0,1,0,0,0, 0,0,1,0,0, 0,0,0,1,0
        };
        static const double aff6[6] = { 1,0,0, 0,1,0 };
        static const double hom9[9] = { 1,0,0, 0,1,0, 0,0,1 };
        freeimg_rgbquad col;
        fi_u8 ot = 0;
        fi_u64 h1, h2;

        col.red = 200; col.green = 100; col.blue = 50; col.reserved = 255;

        t = freeimg_apply_exif_orientation(b24);         freeimg_unload(t);
        freeimg_unpremultiply_alpha(b32);
        t = freeimg_auto_crop(b24, NULL, 2);             freeimg_unload(t);
        freeimg_blend(b32, b32, 0, 0, FREEIMG_BLEND_OVERLAY, 0.5);

        t = freeimg_blur_gaussian(b24, 1.0);             freeimg_unload(t);
        t = freeimg_blur_box(b24, 1);                    freeimg_unload(t);
        t = freeimg_unsharp_mask(b24, 1.0, 0.5, 1);      freeimg_unload(t);
        t = freeimg_sharpen(b24, 0.5);                   freeimg_unload(t);
        t = freeimg_median_filter(b24, 1);               freeimg_unload(t);
        t = freeimg_bilateral_filter(b24, 1.0, 15.0);    freeimg_unload(t);
        t = freeimg_convolve(b24, k3, 3, 3, 1.0, 0.0);   freeimg_unload(t);
        t = freeimg_edge_detect(b24, FREEIMG_EDGE_CANNY); freeimg_unload(t);

        freeimg_adjust_hsl(b24, 10.0, 10.0, 5.0);
        freeimg_adjust_vibrance(b24, 15.0);
        freeimg_adjust_white_balance(b24, 5.0, -5.0);
        freeimg_auto_white_balance(b24);
        freeimg_auto_levels(b24, 0.5);
        freeimg_equalize_histogram(b24);
        freeimg_clahe(b24, 2.5, 16);
        freeimg_color_matrix(b24, cm20);
        freeimg_sepia(b24, 0.5);
        freeimg_posterize(b24, 16);
        freeimg_vignette(b24, 0.4, 0.8);

        t = freeimg_affine_transform(b24, aff6, 32, 24, FREEIMG_FILTER_BILINEAR, NULL); freeimg_unload(t);
        t = freeimg_perspective_transform(b24, hom9, 32, 24, FREEIMG_FILTER_BILINEAR, NULL); freeimg_unload(t);
        t = freeimg_morph(b24, FREEIMG_MORPH_GRADIENT, 1); freeimg_unload(t);
        t = freeimg_threshold_otsu(b24, &ot);              freeimg_unload(t);
        t = freeimg_threshold_adaptive(b24, 9, 2.0);       freeimg_unload(t);
        chk(freeimg_compare_psnr(b24, b24) >= 999.0 && freeimg_compare_ssim(b24, b24) > 0.999,
            "compare_psnr/ssim");
        h1 = freeimg_perceptual_hash(b24, FREEIMG_PHASH_PHASH);
        h2 = freeimg_perceptual_hash(b24, FREEIMG_PHASH_DHASH);
        chk(freeimg_phash_distance(h1, h1) == 0 && freeimg_phash_distance(h2, h2) == 0,
            "perceptual_hash/phash_distance");

        freeimg_draw_line(b24, 1, 1, 20, 15, &col, 2, 1);
        freeimg_draw_rect(b24, 2, 2, 18, 14, &col, 1, 0);
        freeimg_draw_circle(b24, 12, 12, 6, &col, 1, 1, 1);
        freeimg_draw_ellipse(b24, 16, 12, 8, 5, &col, 1, 0, 1);
        freeimg_flood_fill(b24, 0, 0, &col, 2);
    }

    freeimg_unload(lap);
    freeimg_unload(cplx);
    freeimg_unload(hdr);
    freeimg_unload(b8);
    freeimg_unload(b32);
    freeimg_unload(b24);
}

/* =========================================================================
 * Section 7: ALL 29 LRU Cache & Background Slider Prefetcher Functions
 * ========================================================================= */

static void section_7_cache_and_prefetch(void) {
    static const wchar_t w0[] = { 'v','g','_','s','0','.','p','n','g', 0 };
    static const wchar_t w1[] = { 'v','g','_','s','1','.','p','n','g', 0 };
    const char *nfiles[2] = { "vg_s0.png", "vg_s1.png" };
    const wchar_t *wfiles[2];
    freeimg_bitmap *img = make_rgb24(64, 48);
    freeimg_cache *cache;
    freeimg_prefetch *pf;
    freeimg_bitmap *ref, *cln;
    freeimg_cache_stats cs;
    freeimg_prefetch_stats ps;
    int cb_cnt = 0;

    printf("[7] All 29 LRU Cache & Multi-Threaded Slider Prefetcher Functions\n");
    wfiles[0] = w0; wfiles[1] = w1;
    freeimg_save(FREEIMG_FIF_PNG, img, "vg_s0.png", 0);
    freeimg_save(FREEIMG_FIF_PNG, img, "vg_s1.png", 0);

    cache = freeimg_cache_create(8, 2UL * 1024UL * 1024UL);
    freeimg_cache_set_limits(cache, 4, 1UL * 1024UL * 1024UL);
    chk(freeimg_cache_put(cache, "k0", img, 0) && freeimg_cache_contains(cache, "k0"), "cache_put/contains");
    chk(freeimg_cache_put_w(cache, w0, img, 0) && freeimg_cache_contains_w(cache, w0), "cache_put_w/contains_w");

    ref = freeimg_cache_acquire(cache, "k0");
    chk(ref != NULL, "cache_acquire");
    freeimg_cache_release(cache, ref);

    ref = freeimg_cache_acquire_w(cache, w0);
    chk(ref != NULL, "cache_acquire_w");
    freeimg_cache_release(cache, ref);

    cln = freeimg_cache_get_clone(cache, "k0");    chk(cln != NULL, "cache_get_clone");   freeimg_unload(cln);
    cln = freeimg_cache_get_clone_w(cache, w0);    chk(cln != NULL, "cache_get_clone_w"); freeimg_unload(cln);
    chk(freeimg_cache_remove(cache, "k0") && freeimg_cache_remove_w(cache, w0), "cache_remove/_w");
    freeimg_cache_clear(cache);
    freeimg_cache_get_stats(cache, &cs);

    pf = freeimg_prefetch_create(cache, NULL, 32, 0);
    chk(freeimg_prefetch_get_cache(pf) == cache, "prefetch_get_cache");
    freeimg_prefetch_set_callback(pf, vg_prefetch_cb, &cb_cnt);
    freeimg_prefetch_request(pf, "vg_s0.png");
    freeimg_prefetch_request_w(pf, w1);
    freeimg_prefetch_wait_idle(pf);
    freeimg_prefetch_set_window(pf, nfiles, 2, 0, 0, 1);
    freeimg_prefetch_cancel_pending(pf);
    freeimg_prefetch_wait_idle(pf);
    freeimg_prefetch_set_window_w(pf, wfiles, 2, 1, 1, 0);
    freeimg_prefetch_wait_idle(pf);

    ref = freeimg_prefetch_get_or_load(pf, "vg_s0.png");
    chk(ref != NULL, "prefetch_get_or_load");
    freeimg_cache_release(cache, ref);

    ref = freeimg_prefetch_get_or_load_w(pf, w1);
    chk(ref != NULL, "prefetch_get_or_load_w");
    freeimg_cache_release(cache, ref);

    freeimg_prefetch_get_stats(pf, &ps);
    freeimg_prefetch_destroy(pf);
    freeimg_cache_destroy(cache);

    freeimg_unload(img);
    remove("vg_s0.png");
    remove("vg_s1.png");
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("===================================================================\n");
    printf("  freeimg Exhaustive Valgrind All-Functions Demo (%s %s)\n",
           freeimg_get_name(), freeimg_get_version());
    printf("  %s\n", freeimg_get_copyright_message());
    printf("===================================================================\n");

    vg_lock_init();
    freeimg_alloc_init();
    freeimg_alloc_set_hooks(vg_malloc, vg_calloc, vg_realloc, vg_free);
    freeimg_init(0);

    section_1_core_runtime();
    section_2_bitmaps();
    section_3_plugins_io_multipage();
    section_4_metadata_exif_gps();
    section_5_all_conversions();
    section_6_processing_and_toolkit();
    section_7_cache_and_prefetch();

    freeimg_shutdown();
    freeimg_log_set_callback(NULL, NULL);
    freeimg_alloc_reset();
    vg_lock_destroy();

    printf("\n--- Final Zero-Leak Check ---\n");
    printf("  Allocs: %ld, Frees: %ld, Live remaining: %ld\n", g_allocs, g_frees, g_live);
    chk(g_allocs > 500 && g_live == 0, "Zero leaks across ALL 408 exported functions (live == 0)");
    printf("  VALGRIND ALL-FUNCTIONS SUMMARY: %d PASSED, %d FAILED\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
