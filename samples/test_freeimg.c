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
 * @file test_freeimg.c
 * @brief Comprehensive strict ANSI C89 verification & benchmark suite for
 *        @c freeimg (custom allocator leak check, silent logging, narrow/wide/
 *        FILE/void-handle/memory/mmap I/O, 25+ codec round-trips including
 *        native EXR & DNG RAW, EXIF 2.32 + GPS geotagging across JPEG/PNG/
 *        TIFF/WebP, conversions, quantizers, HDR tonemapping, parallel
 *        toolkit, LRU cache, and background slider prefetcher).
 */

#if !defined(_WIN32) && !defined(_WIN64) && !defined(_POSIX_C_SOURCE)
#  define _POSIX_C_SOURCE 200809L
#endif

#include "freeimg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
static CRITICAL_SECTION g_alloc_cs;
static void lock_alloc(void)   { EnterCriticalSection(&g_alloc_cs); }
static void unlock_alloc(void) { LeaveCriticalSection(&g_alloc_cs); }
static void init_alloc_lock(void)    { InitializeCriticalSection(&g_alloc_cs); }
static void destroy_alloc_lock(void) { DeleteCriticalSection(&g_alloc_cs); }
static double now_ms(void) {
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}
#else
#  include <pthread.h>
static pthread_mutex_t g_alloc_mtx = PTHREAD_MUTEX_INITIALIZER;
static void lock_alloc(void)   { pthread_mutex_lock(&g_alloc_mtx); }
static void unlock_alloc(void) { pthread_mutex_unlock(&g_alloc_mtx); }
static void init_alloc_lock(void)    {}
static void destroy_alloc_lock(void) {}
static double now_ms(void) {
    return (double)clock() * 1000.0 / (double)CLOCKS_PER_SEC;
}
#endif

/* =========================================================================
 * Thread-Safe Custom Allocator Leak Tracker
 * ========================================================================= */

static long g_total_allocs = 0;
static long g_total_frees  = 0;
static long g_live_allocs  = 0;

static void *tracked_malloc(size_t sz) {
    void *p = malloc(sz > 0 ? sz : 1);
    if (p) {
        lock_alloc();
        g_total_allocs++;
        g_live_allocs++;
        unlock_alloc();
    }
    return p;
}

static void *tracked_calloc(size_t n, size_t sz) {
    void *p = calloc(n > 0 ? n : 1, sz > 0 ? sz : 1);
    if (p) {
        lock_alloc();
        g_total_allocs++;
        g_live_allocs++;
        unlock_alloc();
    }
    return p;
}

static void *tracked_realloc(void *ptr, size_t sz) {
    void *p;
    if (!ptr) return tracked_malloc(sz);
    if (sz == 0) {
        lock_alloc();
        g_total_frees++;
        g_live_allocs--;
        unlock_alloc();
        free(ptr);
        return NULL;
    }
    p = realloc(ptr, sz);
    return p;
}

static void tracked_free(void *ptr) {
    if (!ptr) return;
    lock_alloc();
    g_total_frees++;
    g_live_allocs--;
    unlock_alloc();
    free(ptr);
}

/* =========================================================================
 * Test Harness Helpers
 * ========================================================================= */

static int g_pass = 0;
static int g_fail = 0;
static int g_log_count = 0;

static void test_check(int cond, const char *name) {
    if (cond) {
        g_pass++;
        printf("  [PASS] %s\n", name);
    } else {
        g_fail++;
        printf("  [FAIL] %s\n", name);
    }
}

static void test_log_cb(int fif, freeimg_log_level level, const char *msg, void *ctx) {
    int *cnt = (int *)ctx;
    if (cnt) (*cnt)++;
    if (level >= FREEIMG_LOG_ERROR) {
        printf("    [LOG ERR fif=%d] %s\n", fif, msg ? msg : "");
    }
}

static freeimg_bitmap *make_gradient_rgb24(int w, int h) {
    freeimg_bitmap *dib = freeimg_allocate(w, h, 24, 0, 0, 0);
    int x, y;
    if (!dib) return NULL;
    for (y = 0; y < h; y++) {
        fi_u8 *row = freeimg_get_scanline(dib, (unsigned)y);
        for (x = 0; x < w; x++) {
            row[x * 3 + FREEIMG_RGBA_RED]   = (fi_u8)((x * 255) / (w > 1 ? w - 1 : 1));
            row[x * 3 + FREEIMG_RGBA_GREEN] = (fi_u8)((y * 255) / (h > 1 ? h - 1 : 1));
            row[x * 3 + FREEIMG_RGBA_BLUE]  = (fi_u8)(((x + y) * 127) / (w + h));
        }
    }
    return dib;
}

static freeimg_bitmap *make_gradient_rgba32(int w, int h) {
    freeimg_bitmap *dib = freeimg_allocate(w, h, 32, 0, 0, 0);
    int x, y;
    if (!dib) return NULL;
    for (y = 0; y < h; y++) {
        fi_u8 *row = freeimg_get_scanline(dib, (unsigned)y);
        for (x = 0; x < w; x++) {
            row[x * 4 + FREEIMG_RGBA_RED]   = (fi_u8)((x * 255) / (w > 1 ? w - 1 : 1));
            row[x * 4 + FREEIMG_RGBA_GREEN] = (fi_u8)((y * 255) / (h > 1 ? h - 1 : 1));
            row[x * 4 + FREEIMG_RGBA_BLUE]  = (fi_u8)180;
            row[x * 4 + FREEIMG_RGBA_ALPHA] = (fi_u8)(128 + (x * 127) / (w > 1 ? w - 1 : 1));
        }
    }
    return dib;
}

static freeimg_bitmap *make_hdr_rgbf(int w, int h) {
    freeimg_bitmap *dib = freeimg_allocate_t(FREEIMG_TYPE_RGBF, w, h, 96, 0, 0, 0);
    int x, y;
    if (!dib) return NULL;
    for (y = 0; y < h; y++) {
        freeimg_rgbf *row = (freeimg_rgbf *)freeimg_get_scanline(dib, (unsigned)y);
        for (x = 0; x < w; x++) {
            row[x].red   = 0.05f + 4.0f * (float)x / (float)w;
            row[x].green = 0.05f + 2.5f * (float)y / (float)h;
            row[x].blue  = 0.10f + 1.5f * (float)((x ^ y) & 31) / 31.0f;
        }
    }
    return dib;
}

/* =========================================================================
 * Custom Opaque void* Stream Test Callbacks
 * ========================================================================= */

typedef struct mem_custom_stream {
    fi_u8 *buf;
    size_t len;
    size_t cap;
    size_t pos;
} mem_custom_stream;

static unsigned int custom_read(void *dst, unsigned int sz, unsigned int cnt, freeimg_handle h) {
    mem_custom_stream *s = (mem_custom_stream *)h;
    size_t avail = (s->pos < s->len) ? (s->len - s->pos) : 0;
    size_t items = (sz > 0) ? (avail / sz) : 0;
    if (items > cnt) items = cnt;
    if (items > 0) {
        memcpy(dst, s->buf + s->pos, items * sz);
        s->pos += items * sz;
    }
    return (unsigned int)items;
}

static unsigned int custom_write(const void *src, unsigned int sz, unsigned int cnt, freeimg_handle h) {
    mem_custom_stream *s = (mem_custom_stream *)h;
    size_t nbytes = (size_t)sz * (size_t)cnt;
    if (s->pos + nbytes > s->cap) {
        size_t ncap = (s->cap == 0) ? 4096 : s->cap * 2;
        while (ncap < s->pos + nbytes) ncap *= 2;
        s->buf = (fi_u8 *)realloc(s->buf, ncap);
        s->cap = ncap;
    }
    memcpy(s->buf + s->pos, src, nbytes);
    s->pos += nbytes;
    if (s->pos > s->len) s->len = s->pos;
    return cnt;
}

static int custom_seek(freeimg_handle h, long off, int origin) {
    mem_custom_stream *s = (mem_custom_stream *)h;
    long np = 0;
    if (origin == SEEK_SET)      np = off;
    else if (origin == SEEK_CUR) np = (long)s->pos + off;
    else if (origin == SEEK_END) np = (long)s->len + off;
    else return -1;
    if (np < 0) return -1;
    s->pos = (size_t)np;
    return 0;
}

static long custom_tell(freeimg_handle h) {
    mem_custom_stream *s = (mem_custom_stream *)h;
    return (long)s->pos;
}

/* =========================================================================
 * Test 1: Metadata, EXIF 2.32 & GPS Geotagging across JPEG/PNG/TIFF/WebP
 * ========================================================================= */

static void test_exif_gps_roundtrip(void) {
    freeimg_bitmap *src = make_gradient_rgb24(64, 48);
    freeimg_gps_info gps_bkk, gps_syd, out;
    char fmt_buf[128];
    freeimg_format fmts[4];
    const char *names[4];
    int flags[4];
    int i;

    printf("\n--- [1] EXIF 2.32 & GPS Geotagging (JPEG / PNG / TIFF / WebP) ---\n");
    test_check(src != NULL, "Allocate 64x48 test bitmap");

    memset(&gps_bkk, 0, sizeof(gps_bkk));
    gps_bkk.has_lat_lon          = 1;
    gps_bkk.latitude             = 13.756331;
    gps_bkk.longitude            = 100.501765;
    gps_bkk.has_altitude         = 1;
    gps_bkk.altitude             = 14.5;
    gps_bkk.has_timestamp        = 1;
    gps_bkk.year = 2026; gps_bkk.month = 12; gps_bkk.day = 23;
    gps_bkk.hour = 9;    gps_bkk.minute = 30; gps_bkk.second = 15.25;
    gps_bkk.has_img_direction    = 1;
    gps_bkk.img_direction        = 142.5;
    gps_bkk.img_direction_ref    = 'T';
    gps_bkk.has_speed            = 1;
    gps_bkk.speed_kmh            = 48.2;
    gps_bkk.has_h_error          = 1;
    gps_bkk.h_positioning_error  = 3.2;
    strcpy(gps_bkk.map_datum, "WGS-84");

    test_check(freeimg_gps_set(src, &gps_bkk) == 1, "Attach Bangkok GPS 2.32 tags to bitmap");
    freeimg_set_metadata_key_value(FREEIMG_MD_EXIF_MAIN, src, "Make", "FreeImgCam");
    freeimg_set_metadata_key_value(FREEIMG_MD_EXIF_MAIN, src, "Model", "ANSI-C89");

    fmts[0] = FREEIMG_FIF_JPEG; names[0] = "JPEG APP1 GPS round-trip"; flags[0] = 90;
    fmts[1] = FREEIMG_FIF_PNG;  names[1] = "PNG eXIf GPS round-trip";  flags[1] = 0;
    fmts[2] = FREEIMG_FIF_TIFF; names[2] = "TIFF GPSIFD round-trip";   flags[2] = FREEIMG_TIFF_DEFLATE;
    fmts[3] = FREEIMG_FIF_WEBP; names[3] = "WebP EXIF GPS round-trip"; flags[3] = 85;

    for (i = 0; i < 4; i++) {
        freeimg_memory *mem = freeimg_open_memory(NULL, 0);
        freeimg_bitmap *loaded = NULL;
        int ok_gps = 0;
        if (mem && freeimg_save_to_memory(fmts[i], src, mem, flags[i])) {
            freeimg_seek_memory(mem, 0, SEEK_SET);
            loaded = freeimg_load_from_memory(fmts[i], mem, 0);
            if (loaded && freeimg_gps_get(loaded, &out)) {
                if (out.has_lat_lon &&
                    fabs(out.latitude  - gps_bkk.latitude)  < 1e-4 &&
                    fabs(out.longitude - gps_bkk.longitude) < 1e-4 &&
                    out.has_altitude &&
                    fabs(out.altitude  - gps_bkk.altitude)  < 0.1 &&
                    out.has_h_error &&
                    fabs(out.h_positioning_error - gps_bkk.h_positioning_error) < 0.1) {
                    ok_gps = 1;
                }
            }
        }
        test_check(ok_gps, names[i]);
        if (loaded) freeimg_unload(loaded);
        if (mem) freeimg_close_memory(mem);
    }

    /* Test negative S/W hemisphere and below-sea-level altitude */
    memset(&gps_syd, 0, sizeof(gps_syd));
    gps_syd.has_lat_lon  = 1;
    gps_syd.latitude     = -33.868820;
    gps_syd.longitude    = -151.209290;
    gps_syd.has_altitude = 1;
    gps_syd.altitude     = -12.5;
    freeimg_gps_clear(src);
    test_check(freeimg_gps_set(src, &gps_syd) == 1, "Set S/W negative coordinates & below-sea altitude");
    {
        double lat = 0, lon = 0, alt = 0;
        int has_alt = 0;
        test_check(freeimg_gps_get_coords(src, &lat, &lon, &alt, &has_alt) &&
                   fabs(lat - (-33.868820)) < 1e-5 &&
                   fabs(lon - (-151.209290)) < 1e-5 &&
                   has_alt && fabs(alt - (-12.5)) < 0.05,
                   "Verify S/W negative DMS <-> decimal round-trip");
        freeimg_gps_format(&gps_syd, fmt_buf, sizeof(fmt_buf));
        test_check(strstr(fmt_buf, "S") != NULL && strstr(fmt_buf, "W") != NULL,
                   "Format GPS string contains S and W");
    }

    freeimg_unload(src);
}

/* =========================================================================
 * Test 2: Codec Round-Trips (All Major Formats + Native EXR + Synthetic DNG)
 * ========================================================================= */

static int roundtrip_mem(freeimg_format fif, freeimg_bitmap *src, int save_flags, int load_flags) {
    freeimg_memory *mem = freeimg_open_memory(NULL, 0);
    freeimg_bitmap *dst;
    int ok = 0;
    if (!mem) return 0;
    if (freeimg_save_to_memory(fif, src, mem, save_flags)) {
        freeimg_seek_memory(mem, 0, SEEK_SET);
        dst = freeimg_load_from_memory(fif, mem, load_flags);
        if (dst) {
            if (freeimg_get_width(dst) == freeimg_get_width(src) &&
                freeimg_get_height(dst) == freeimg_get_height(src)) {
                ok = 1;
            }
            freeimg_unload(dst);
        }
    }
    freeimg_close_memory(mem);
    return ok;
}

static void test_synthetic_dng_raw(void) {
    /* Build a minimal valid little-endian DNG (16x16 uncompressed 16-bit RGGB CFA) */
    fi_u8 dng[2048];
    size_t pos = 0;
    int y, x;
    fi_u32 strip_off = 256;
    fi_u32 strip_bytes = 16 * 16 * 2;
    freeimg_memory *mem;
    freeimg_bitmap *dib;

    memset(dng, 0, sizeof(dng));
    /* TIFF LE header */
    dng[0] = 'I'; dng[1] = 'I'; dng[2] = 42; dng[3] = 0;
    dng[4] = 8; dng[5] = 0; dng[6] = 0; dng[7] = 0; /* IFD0 at offset 8 */

    /* IFD0: 11 tags */
    dng[8] = 11; dng[9] = 0;
    pos = 10;
    /* Macro helper via inline assignments for strict C89 */
    #define PUT_TAG(tag, type, cnt, val) do { \
        dng[pos+0] = (fi_u8)((tag) & 0xFF); dng[pos+1] = (fi_u8)(((tag) >> 8) & 0xFF); \
        dng[pos+2] = (fi_u8)((type) & 0xFF); dng[pos+3] = (fi_u8)(((type) >> 8) & 0xFF); \
        dng[pos+4] = (fi_u8)((cnt) & 0xFF); dng[pos+5] = (fi_u8)(((cnt) >> 8) & 0xFF); \
        dng[pos+6] = (fi_u8)(((cnt) >> 16) & 0xFF); dng[pos+7] = (fi_u8)(((cnt) >> 24) & 0xFF); \
        dng[pos+8] = (fi_u8)((val) & 0xFF); dng[pos+9] = (fi_u8)(((val) >> 8) & 0xFF); \
        dng[pos+10] = (fi_u8)(((val) >> 16) & 0xFF); dng[pos+11] = (fi_u8)(((val) >> 24) & 0xFF); \
        pos += 12; \
    } while (0)

    PUT_TAG(0x0100, 4, 1, 16);           /* ImageWidth = 16 */
    PUT_TAG(0x0101, 4, 1, 16);           /* ImageLength = 16 */
    PUT_TAG(0x0102, 3, 1, 16);           /* BitsPerSample = 16 */
    PUT_TAG(0x0103, 3, 1, 1);            /* Compression = Uncompressed */
    PUT_TAG(0x0106, 3, 1, 32803);        /* Photometric = CFA */
    PUT_TAG(0x0111, 4, 1, strip_off);    /* StripOffsets */
    PUT_TAG(0x0115, 3, 1, 1);            /* SamplesPerPixel = 1 */
    PUT_TAG(0x0116, 4, 1, 16);           /* RowsPerStrip = 16 */
    PUT_TAG(0x0117, 4, 1, strip_bytes);  /* StripByteCounts */
    PUT_TAG(0x828E, 1, 4, 0x02010100UL); /* CFAPattern = R,G,G,B */
    PUT_TAG(0xC612, 1, 4, 0x00000401UL); /* DNGVersion = 1.4.0.0 */
    #undef PUT_TAG

    /* Fill 16x16 Bayer sensor data */
    for (y = 0; y < 16; y++) {
        for (x = 0; x < 16; x++) {
            fi_u16 v = (fi_u16)(4000 + (x + y) * 1000);
            size_t o = strip_off + ((size_t)y * 16 + (size_t)x) * 2;
            dng[o]     = (fi_u8)(v & 0xFF);
            dng[o + 1] = (fi_u8)(v >> 8);
        }
    }

    mem = freeimg_open_memory(dng, (fi_u32)(strip_off + strip_bytes));
    test_check(mem != NULL && freeimg_validate_from_memory(FREEIMG_FIF_RAW, mem),
               "RAW validate synthetic DNG header");

    freeimg_seek_memory(mem, 0, SEEK_SET);
    dib = freeimg_load_from_memory(FREEIMG_FIF_RAW, mem, FREEIMG_RAW_DISPLAY);
    test_check(dib != NULL && freeimg_get_width(dib) == 16 && freeimg_get_bpp(dib) == 24,
               "RAW full Bayer demosaic (FREEIMG_RAW_DISPLAY 24-bit)");
    if (dib) freeimg_unload(dib);

    freeimg_seek_memory(mem, 0, SEEK_SET);
    dib = freeimg_load_from_memory(FREEIMG_FIF_RAW, mem, FREEIMG_RAW_HALFSIZE);
    test_check(dib != NULL && freeimg_get_width(dib) == 8 && freeimg_get_image_type(dib) == FREEIMG_TYPE_RGB16,
               "RAW half-size demosaic (FREEIMG_RAW_HALFSIZE RGB16)");
    if (dib) freeimg_unload(dib);

    freeimg_seek_memory(mem, 0, SEEK_SET);
    dib = freeimg_load_from_memory(FREEIMG_FIF_RAW, mem, FREEIMG_RAW_UNPROCESSED);
    test_check(dib != NULL && freeimg_get_width(dib) == 16 && freeimg_get_image_type(dib) == FREEIMG_TYPE_UINT16,
               "RAW unprocessed 16-bit Bayer mosaic (FREEIMG_RAW_UNPROCESSED)");
    if (dib) freeimg_unload(dib);

    if (mem) freeimg_close_memory(mem);

    /* Adobe DNG 1.6: Deflate (8) + Predictor 2 + LinearizationTable + 2x2 BlackLevel
     * + ColorMatrix1 + ActiveArea + DefaultCrop + EXIF Orientation = 6 (90 deg CW) */
    {
        fi_u8 dng2[8192];
        fi_u8 raw_row_buf[20 * 16 * 2];
        fi_u8 z_strip[4096];
        fi_u32 z_len;
        fi_u32 off_lin, off_blk, off_cm1, off_aa, off_co, off_cs, off_strip;
        size_t p2 = 0;
        int ry, rx;
        fi_u16 prev_s;
        freeimg_memory *m2;
        freeimg_bitmap *d2;
        freeimg_tag *ver_tag = NULL;

        memset(dng2, 0, sizeof(dng2));
        /* Build 20x16 16-bit Bayer with horizontal diff (Predictor = 2) */
        for (ry = 0; ry < 16; ry++) {
            prev_s = 0;
            for (rx = 0; rx < 20; rx++) {
                fi_u16 cur_s = (fi_u16)(10 + rx * 4 + ry * 3);
                fi_u16 diff = (fi_u16)(cur_s - prev_s);
                size_t ro = ((size_t)ry * 20 + (size_t)rx) * 2;
                raw_row_buf[ro]     = (fi_u8)(diff & 0xFF);
                raw_row_buf[ro + 1] = (fi_u8)(diff >> 8);
                prev_s = cur_s;
            }
        }
        z_len = freeimg_zlib_compress(z_strip, sizeof(z_strip), raw_row_buf, (fi_u32)sizeof(raw_row_buf));

        dng2[0] = 'I'; dng2[1] = 'I'; dng2[2] = 42; dng2[3] = 0;
        dng2[4] = 8; dng2[5] = 0; dng2[6] = 0; dng2[7] = 0;
        /* 20 IFD tags */
        dng2[8] = 20; dng2[9] = 0;
        p2 = 10;

        off_lin   = 300;                    /* 256 u16 entries = 512 bytes */
        off_blk   = off_lin + 512;          /* 4 u32 rationals (4x8=32 bytes) */
        off_cm1   = off_blk + 32;           /* 9 srationals (9x8=72 bytes) */
        off_aa    = off_cm1 + 72;           /* 4 u32 = 16 bytes */
        off_co    = off_aa + 16;            /* 2 rationals = 16 bytes */
        off_cs    = off_co + 16;            /* 2 rationals = 16 bytes */
        off_strip = off_cs + 16;

        #define PUT_LE16(buf, o, v) do { (buf)[(o)] = (fi_u8)((v) & 0xFF); (buf)[(o)+1] = (fi_u8)(((v)>>8) & 0xFF); } while (0)
        #define PUT_LE32(buf, o, v) do { \
            (buf)[(o)]   = (fi_u8)((v) & 0xFF); (buf)[(o)+1] = (fi_u8)(((v)>>8) & 0xFF); \
            (buf)[(o)+2] = (fi_u8)(((v)>>16) & 0xFF); (buf)[(o)+3] = (fi_u8)(((v)>>24) & 0xFF); \
        } while (0)
        #define PUT_TAG2(tag, type, cnt, val) do { \
            PUT_LE16(dng2, p2, (tag)); PUT_LE16(dng2, p2+2, (type)); \
            PUT_LE32(dng2, p2+4, (cnt)); PUT_LE32(dng2, p2+8, (val)); p2 += 12; \
        } while (0)

        PUT_TAG2(0x0100, 4, 1, 20);           /* ImageWidth = 20 */
        PUT_TAG2(0x0101, 4, 1, 16);           /* ImageLength = 16 */
        PUT_TAG2(0x0102, 3, 1, 16);           /* BitsPerSample = 16 */
        PUT_TAG2(0x0103, 3, 1, 8);            /* Compression = Adobe Deflate */
        PUT_TAG2(0x0106, 3, 1, 32803);        /* Photometric = CFA */
        PUT_TAG2(0x0111, 4, 1, off_strip);    /* StripOffsets */
        PUT_TAG2(0x0112, 3, 1, 6);            /* Orientation = 6 (90 CW) */
        PUT_TAG2(0x0115, 3, 1, 1);            /* SamplesPerPixel = 1 */
        PUT_TAG2(0x0116, 4, 1, 16);           /* RowsPerStrip = 16 */
        PUT_TAG2(0x0117, 4, 1, z_len);        /* StripByteCounts */
        PUT_TAG2(0x013D, 3, 1, 2);            /* Predictor = 2 (horizontal diff) */
        PUT_TAG2(0x828E, 1, 4, 0x02010100UL); /* CFAPattern = R,G,G,B */
        PUT_TAG2(0xC612, 1, 4, 0x00000601UL); /* DNGVersion = 1.6.0.0 */
        PUT_TAG2(0xC618, 3, 256, off_lin);    /* LinearizationTable */
        PUT_TAG2(0xC619, 3, 2, 0x00020002UL); /* BlackLevelRepeatDim = 2x2 */
        PUT_TAG2(0xC61A, 5, 4, off_blk);      /* BlackLevel (4 rationals) */
        PUT_TAG2(0xC61F, 5, 2, off_co);       /* DefaultCropOrigin = (2, 1) */
        PUT_TAG2(0xC620, 5, 2, off_cs);       /* DefaultCropSize = (12, 10) */
        PUT_TAG2(0xC621, 10, 9, off_cm1);     /* ColorMatrix1 (9 srationals) */
        PUT_TAG2(0xC68D, 4, 4, off_aa);       /* ActiveArea = (2, 2, 14, 18) */

        /* LinearizationTable: expand 8-bit domain into 16-bit sensor domain */
        for (rx = 0; rx < 256; rx++) {
            PUT_LE16(dng2, off_lin + (fi_u32)rx * 2U, (fi_u16)(rx * 250));
        }
        /* BlackLevel 2x2: 512 per channel */
        for (rx = 0; rx < 4; rx++) {
            PUT_LE32(dng2, off_blk + (fi_u32)rx * 8U, 512U);
            PUT_LE32(dng2, off_blk + (fi_u32)rx * 8U + 4U, 1U);
        }
        /* ColorMatrix1: identity XYZ_D50->Camera approximation (scaled by 10000) */
        {
            static const fi_i32 cm1[9] = {
                6700, -1800, -500,
                -4200, 12100, 2100,
                -600, 1600, 7400
            };
            for (rx = 0; rx < 9; rx++) {
                PUT_LE32(dng2, off_cm1 + (fi_u32)rx * 8U, (fi_u32)cm1[rx]);
                PUT_LE32(dng2, off_cm1 + (fi_u32)rx * 8U + 4U, 10000U);
            }
        }
        /* ActiveArea: top=2, left=2, bottom=14, right=18 (16x12) */
        PUT_LE32(dng2, off_aa + 0, 2);
        PUT_LE32(dng2, off_aa + 4, 2);
        PUT_LE32(dng2, off_aa + 8, 14);
        PUT_LE32(dng2, off_aa + 12, 18);
        /* DefaultCropOrigin: x=2, y=1; DefaultCropSize: w=12, h=10 -> after Orient 6 => 10x12 */
        PUT_LE32(dng2, off_co + 0, 2); PUT_LE32(dng2, off_co + 4, 1);
        PUT_LE32(dng2, off_co + 8, 1); PUT_LE32(dng2, off_co + 12, 1);
        PUT_LE32(dng2, off_cs + 0, 12); PUT_LE32(dng2, off_cs + 4, 1);
        PUT_LE32(dng2, off_cs + 8, 10); PUT_LE32(dng2, off_cs + 12, 1);

        memcpy(dng2 + off_strip, z_strip, z_len);

        m2 = freeimg_open_memory(dng2, off_strip + z_len);
        d2 = m2 ? freeimg_load_from_memory(FREEIMG_FIF_RAW, m2, FREEIMG_RAW_DISPLAY) : NULL;
        if (d2) freeimg_get_metadata(FREEIMG_MD_COMMENTS, d2, "Raw.DNGVersion", &ver_tag);
        test_check(d2 != NULL && freeimg_get_width(d2) == 10 && freeimg_get_height(d2) == 12 &&
                   freeimg_get_bpp(d2) == 24 && ver_tag != NULL &&
                   strcmp((const char *)freeimg_get_tag_value(ver_tag), "1.6.0.0") == 0,
                   "Adobe DNG 1.6 Deflate + Predictor 2 + LUT + BlackLevel + ColorMatrix1 + Crop + Orientation");
        if (d2) freeimg_unload(d2);
        if (m2) freeimg_close_memory(m2);
        #undef PUT_TAG2
    }

    /* Adobe DNG 1.5 Floating-Point HDR (32-bit float LinearRaw + Deflate + Predictor 3) */
    {
        fi_u8 dng3[8192];
        fi_u8 raw_f32[16 * 12 * 3 * 4];
        fi_u8 z_f32[4096];
        fi_u32 z_len, off_bps, off_strip;
        size_t p3 = 0;
        int ry, rx;
        freeimg_memory *m3;
        freeimg_bitmap *d3;
        int hdr_ok = 0;

        memset(dng3, 0, sizeof(dng3));
        /* Encode 16x12 RGB float32 with TIFF Predictor 3 (MSB-first byte interleaving + delta) */
        for (ry = 0; ry < 12; ry++) {
            int n_samp = 16 * 3;
            fi_u8 plane[4 * 48];
            fi_u8 *row_dst = raw_f32 + (size_t)ry * (size_t)n_samp * 4U;
            int s;
            for (rx = 0; rx < 16; rx++) {
                float vals[3];
                int c;
                vals[0] = 2.5f;
                vals[1] = 1.25f;
                vals[2] = 0.5f;
                for (c = 0; c < 3; c++) {
                    fi_u32 u = 0;
                    int idx = rx * 3 + c;
                    memcpy(&u, &vals[c], 4);
                    plane[0 * n_samp + idx] = (fi_u8)((u >> 24) & 0xFF);
                    plane[1 * n_samp + idx] = (fi_u8)((u >> 16) & 0xFF);
                    plane[2 * n_samp + idx] = (fi_u8)((u >> 8) & 0xFF);
                    plane[3 * n_samp + idx] = (fi_u8)(u & 0xFF);
                }
            }
            for (s = 0; s < 3; s++) {
                row_dst[s] = plane[s];
            }
            for (s = 3; s < n_samp * 4; s++) {
                row_dst[s] = (fi_u8)(plane[s] - plane[s - 3]);
            }
        }
        z_len = freeimg_zlib_compress(z_f32, sizeof(z_f32), raw_f32, (fi_u32)sizeof(raw_f32));

        dng3[0] = 'I'; dng3[1] = 'I'; dng3[2] = 42; dng3[3] = 0;
        dng3[4] = 8; dng3[5] = 0; dng3[6] = 0; dng3[7] = 0;
        dng3[8] = 12; dng3[9] = 0;
        p3 = 10;
        off_bps = 200;
        off_strip = 216;
        #define PUT_TAG3(tag, type, cnt, val) do { \
            PUT_LE16(dng3, p3, (tag)); PUT_LE16(dng3, p3+2, (type)); \
            PUT_LE32(dng3, p3+4, (cnt)); PUT_LE32(dng3, p3+8, (val)); p3 += 12; \
        } while (0)

        PUT_TAG3(0x0100, 4, 1, 16);            /* ImageWidth = 16 */
        PUT_TAG3(0x0101, 4, 1, 12);            /* ImageLength = 12 */
        PUT_TAG3(0x0102, 3, 3, off_bps);       /* BitsPerSample = [32, 32, 32] */
        PUT_TAG3(0x0103, 3, 1, 8);             /* Compression = Deflate */
        PUT_TAG3(0x0106, 3, 1, 34892);         /* Photometric = LinearRaw */
        PUT_TAG3(0x0111, 4, 1, off_strip);     /* StripOffsets */
        PUT_TAG3(0x0115, 3, 1, 3);             /* SamplesPerPixel = 3 */
        PUT_TAG3(0x0116, 4, 1, 12);            /* RowsPerStrip = 12 */
        PUT_TAG3(0x0117, 4, 1, z_len);         /* StripByteCounts */
        PUT_TAG3(0x013D, 3, 1, 3);             /* Predictor = 3 (float) */
        PUT_TAG3(0x0153, 3, 1, 3);             /* SampleFormat = 3 (IEEE float) */
        PUT_TAG3(0xC612, 1, 4, 0x00000501UL);  /* DNGVersion = 1.5.0.0 */
        #undef PUT_TAG3

        PUT_LE16(dng3, off_bps + 0, 32);
        PUT_LE16(dng3, off_bps + 2, 32);
        PUT_LE16(dng3, off_bps + 4, 32);
        memcpy(dng3 + off_strip, z_f32, z_len);

        m3 = freeimg_open_memory(dng3, off_strip + z_len);
        d3 = m3 ? freeimg_load_from_memory(FREEIMG_FIF_RAW, m3, 0) : NULL;
        if (d3 && freeimg_get_image_type(d3) == FREEIMG_TYPE_RGBF &&
            freeimg_get_width(d3) == 16 && freeimg_get_height(d3) == 12) {
            const freeimg_rgbf *px = (const freeimg_rgbf *)freeimg_get_scanline(d3, 5);
            if (fabs((double)px[5].red - 2.5) < 1e-4 &&
                fabs((double)px[5].green - 1.25) < 1e-4 &&
                fabs((double)px[5].blue - 0.5) < 1e-4) {
                hdr_ok = 1;
            }
        }
        test_check(hdr_ok, "Adobe DNG 1.5 Floating-Point HDR (float32 Deflate + Predictor 3 -> RGBF)");
        if (d3) freeimg_unload(d3);
        if (m3) freeimg_close_memory(m3);
    }

    /* Adobe DNG 1.4 Lossy JPEG (compression 34892, Lightroom / iPhone ProRAW) */
    {
        freeimg_bitmap *src_j = make_gradient_rgb24(16, 16);
        freeimg_memory *jmem  = freeimg_open_memory(NULL, 0);
        fi_u8 *jptr = NULL;
        fi_u32 jsz = 0;
        int lossy_ok = 0;

        if (src_j && jmem && freeimg_save_to_memory(FREEIMG_FIF_JPEG, src_j, jmem, 95) &&
            freeimg_acquire_memory(jmem, &jptr, &jsz) && jptr && jsz > 0) {
            fi_u32 off_bps = 180;
            fi_u32 off_strip = 200;
            fi_u8 *dng4 = (fi_u8 *)calloc(1, off_strip + jsz);
            if (dng4) {
                size_t p4 = 10;
                freeimg_memory *m4;
                freeimg_bitmap *d4;
                dng4[0] = 'I'; dng4[1] = 'I'; dng4[2] = 42; dng4[3] = 0;
                dng4[4] = 8; dng4[5] = 0; dng4[6] = 0; dng4[7] = 0;
                dng4[8] = 10; dng4[9] = 0;
                #define PUT_TAG4(tag, type, cnt, val) do { \
                    PUT_LE16(dng4, p4, (tag)); PUT_LE16(dng4, p4+2, (type)); \
                    PUT_LE32(dng4, p4+4, (cnt)); PUT_LE32(dng4, p4+8, (val)); p4 += 12; \
                } while (0)
                PUT_TAG4(0x0100, 4, 1, 16);            /* ImageWidth = 16 */
                PUT_TAG4(0x0101, 4, 1, 16);            /* ImageLength = 16 */
                PUT_TAG4(0x0102, 3, 3, off_bps);       /* BitsPerSample = [8, 8, 8] */
                PUT_TAG4(0x0103, 3, 1, 34892);         /* Compression = Lossy JPEG */
                PUT_TAG4(0x0106, 3, 1, 34892);         /* Photometric = LinearRaw */
                PUT_TAG4(0x0111, 4, 1, off_strip);     /* StripOffsets */
                PUT_TAG4(0x0115, 3, 1, 3);             /* SamplesPerPixel = 3 */
                PUT_TAG4(0x0116, 4, 1, 16);            /* RowsPerStrip = 16 */
                PUT_TAG4(0x0117, 4, 1, jsz);           /* StripByteCounts */
                PUT_TAG4(0xC612, 1, 4, 0x00000401UL);  /* DNGVersion = 1.4.0.0 */
                #undef PUT_TAG4
                PUT_LE16(dng4, off_bps + 0, 8);
                PUT_LE16(dng4, off_bps + 2, 8);
                PUT_LE16(dng4, off_bps + 4, 8);
                memcpy(dng4 + off_strip, jptr, jsz);

                m4 = freeimg_open_memory(dng4, off_strip + jsz);
                d4 = m4 ? freeimg_load_from_memory(FREEIMG_FIF_RAW, m4, FREEIMG_RAW_DISPLAY) : NULL;
                if (d4 && freeimg_get_width(d4) == 16 && freeimg_get_height(d4) == 16 &&
                    freeimg_get_bpp(d4) == 24) {
                    lossy_ok = 1;
                }
                if (d4) freeimg_unload(d4);
                if (m4) freeimg_close_memory(m4);
                free(dng4);
            }
        }
        test_check(lossy_ok, "Adobe DNG 1.4 Lossy JPEG (compression 34892 / ProRAW LinearRaw)");
        if (jmem) freeimg_close_memory(jmem);
        if (src_j) freeimg_unload(src_j);
    }
    #undef PUT_LE16
    #undef PUT_LE32
}

/* =========================================================================
 * Test 2b: AVIF Codec (dav1d 1.6.0 + ISOBMFF + Pure-C AV1 Still Encoder)
 * ========================================================================= */

static int compare_bitmap_max_err(freeimg_bitmap *a, freeimg_bitmap *b, double *out_mae) {
    unsigned w, h, y, x, bpp, nch;
    int max_err = 0;
    double sum = 0.0;
    size_t cnt = 0;

    if (!a || !b) return 999999;
    w = freeimg_get_width(a);
    h = freeimg_get_height(a);
    bpp = freeimg_get_bpp(a);
    if (w != freeimg_get_width(b) || h != freeimg_get_height(b) || bpp != freeimg_get_bpp(b)) {
        return 999999;
    }
    nch = bpp / 8U;
    for (y = 0; y < h; y++) {
        const fi_u8 *ra = freeimg_get_scanline(a, y);
        const fi_u8 *rb = freeimg_get_scanline(b, y);
        for (x = 0; x < w * nch; x++) {
            int d = (int)ra[x] - (int)rb[x];
            if (d < 0) d = -d;
            if (d > max_err) max_err = d;
            sum += (double)d;
            cnt++;
        }
    }
    if (out_mae) *out_mae = (cnt > 0) ? (sum / (double)cnt) : 0.0;
    return max_err;
}

static void put_be32_buf(fi_u8 *p, fi_u32 v) {
    p[0] = (fi_u8)((v >> 24) & 0xFF);
    p[1] = (fi_u8)((v >> 16) & 0xFF);
    p[2] = (fi_u8)((v >> 8) & 0xFF);
    p[3] = (fi_u8)(v & 0xFF);
}

static void put_be16_buf(fi_u8 *p, fi_u16 v) {
    p[0] = (fi_u8)((v >> 8) & 0xFF);
    p[1] = (fi_u8)(v & 0xFF);
}

static void test_avif_codec(void) {
    freeimg_bitmap *rgb24  = make_gradient_rgb24(64, 48);
    freeimg_bitmap *rgba32 = make_gradient_rgba32(64, 48);
    freeimg_bitmap *odd24  = make_gradient_rgb24(37, 29);
    freeimg_bitmap *gray8  = freeimg_convert_to_8bits(rgb24);
    freeimg_bitmap *rgb16  = NULL;
    freeimg_memory *mem;
    freeimg_bitmap *dec;
    double mae = 0.0;
    int max_err;

    printf("\n--- [2b] AVIF Codec (dav1d 1.6.0 + ISOBMFF + Lossless/Lossy + Metadata + Grid) ---\n");
    test_check(freeimg_get_fif_from_format("AVIF") == FREEIMG_FIF_AVIF &&
               freeimg_get_fif_from_mime("image/avif") == FREEIMG_FIF_AVIF &&
               freeimg_get_fif_from_filename("photo.avif") == FREEIMG_FIF_AVIF,
               "AVIF plugin format/MIME/extension lookup (FREEIMG_FIF_AVIF)");

    /* 1. Lossless 24-bit RGB bit-exact + auto-detect + NOPIXELS */
    mem = freeimg_open_memory(NULL, 0);
    if (mem && freeimg_save_to_memory(FREEIMG_FIF_AVIF, rgb24, mem, FREEIMG_AVIF_LOSSLESS)) {
        freeimg_bitmap *hdr_only;
        freeimg_seek_memory(mem, 0, SEEK_SET);
        test_check(freeimg_get_file_type_from_memory(mem, 0) == FREEIMG_FIF_AVIF &&
                   freeimg_validate_from_memory(FREEIMG_FIF_AVIF, mem),
                   "AVIF auto-detect & validate from memory");

        freeimg_seek_memory(mem, 0, SEEK_SET);
        hdr_only = freeimg_load_from_memory(FREEIMG_FIF_AVIF, mem, FREEIMG_LOAD_NOPIXELS);
        test_check(hdr_only != NULL && freeimg_get_width(hdr_only) == 64 &&
                   freeimg_get_height(hdr_only) == 48 && !freeimg_has_pixels(hdr_only),
                   "AVIF header-only load (FREEIMG_LOAD_NOPIXELS)");
        if (hdr_only) freeimg_unload(hdr_only);

        freeimg_seek_memory(mem, 0, SEEK_SET);
        dec = freeimg_load_from_memory(FREEIMG_FIF_AVIF, mem, 0);
        max_err = compare_bitmap_max_err(rgb24, dec, &mae);
        test_check(dec != NULL && max_err == 0,
                   "AVIF lossless 24-bit RGB bit-exact round-trip (max_err == 0)");
        if (dec) freeimg_unload(dec);
    } else {
        test_check(0, "AVIF lossless 24-bit RGB encode");
    }
    if (mem) freeimg_close_memory(mem);

    /* 2. Lossless 32-bit RGBA (primary color + auxiliary alpha plane) bit-exact */
    mem = freeimg_open_memory(NULL, 0);
    if (mem && freeimg_save_to_memory(FREEIMG_FIF_AVIF, rgba32, mem, FREEIMG_AVIF_LOSSLESS)) {
        freeimg_seek_memory(mem, 0, SEEK_SET);
        dec = freeimg_load_from_memory(FREEIMG_FIF_AVIF, mem, 0);
        max_err = compare_bitmap_max_err(rgba32, dec, &mae);
        test_check(dec != NULL && freeimg_get_bpp(dec) == 32 && max_err == 0,
                   "AVIF lossless 32-bit RGBA + aux alpha bit-exact round-trip (max_err == 0)");
        if (dec) freeimg_unload(dec);
    } else {
        test_check(0, "AVIF lossless 32-bit RGBA encode");
    }
    if (mem) freeimg_close_memory(mem);

    /* 3. Lossy 4:2:0 (q=85) and Lossy 4:4:4 (q=85) */
    mem = freeimg_open_memory(NULL, 0);
    if (mem && freeimg_save_to_memory(FREEIMG_FIF_AVIF, rgb24, mem, 85)) {
        freeimg_seek_memory(mem, 0, SEEK_SET);
        dec = freeimg_load_from_memory(FREEIMG_FIF_AVIF, mem, 0);
        max_err = compare_bitmap_max_err(rgb24, dec, &mae);
        test_check(dec != NULL && freeimg_get_width(dec) == 64 &&
                   freeimg_get_height(dec) == 48 && mae < 8.0,
                   "AVIF lossy 4:2:0 (q=85) round-trip (MAE < 8)");
        if (dec) freeimg_unload(dec);
    } else {
        test_check(0, "AVIF lossy 4:2:0 encode");
    }
    if (mem) freeimg_close_memory(mem);

    mem = freeimg_open_memory(NULL, 0);
    if (mem && freeimg_save_to_memory(FREEIMG_FIF_AVIF, rgb24, mem, 85 | FREEIMG_AVIF_SUBSAMPLE_444)) {
        freeimg_seek_memory(mem, 0, SEEK_SET);
        dec = freeimg_load_from_memory(FREEIMG_FIF_AVIF, mem, 0);
        max_err = compare_bitmap_max_err(rgb24, dec, &mae);
        test_check(dec != NULL && freeimg_get_width(dec) == 64 &&
                   freeimg_get_height(dec) == 48 && mae < 8.0,
                   "AVIF lossy 4:4:4 (q=85) round-trip (MAE < 8)");
        if (dec) freeimg_unload(dec);
    } else {
        test_check(0, "AVIF lossy 4:4:4 encode");
    }
    if (mem) freeimg_close_memory(mem);

    /* 4. Odd non-multiple-of-8 dimensions (37x29) lossless & lossy */
    mem = freeimg_open_memory(NULL, 0);
    if (mem && freeimg_save_to_memory(FREEIMG_FIF_AVIF, odd24, mem, FREEIMG_AVIF_LOSSLESS)) {
        freeimg_seek_memory(mem, 0, SEEK_SET);
        dec = freeimg_load_from_memory(FREEIMG_FIF_AVIF, mem, 0);
        max_err = compare_bitmap_max_err(odd24, dec, &mae);
        test_check(dec != NULL && freeimg_get_width(dec) == 37 &&
                   freeimg_get_height(dec) == 29 && max_err == 0,
                   "AVIF odd dimensions (37x29) lossless bit-exact round-trip");
        if (dec) freeimg_unload(dec);
    } else {
        test_check(0, "AVIF odd dimensions lossless encode");
    }
    if (mem) freeimg_close_memory(mem);

    mem = freeimg_open_memory(NULL, 0);
    if (mem && freeimg_save_to_memory(FREEIMG_FIF_AVIF, odd24, mem, 80)) {
        freeimg_seek_memory(mem, 0, SEEK_SET);
        dec = freeimg_load_from_memory(FREEIMG_FIF_AVIF, mem, 0);
        max_err = compare_bitmap_max_err(odd24, dec, &mae);
        test_check(dec != NULL && freeimg_get_width(dec) == 37 &&
                   freeimg_get_height(dec) == 29 && mae < 10.0,
                   "AVIF odd dimensions (37x29) lossy 4:2:0 round-trip");
        if (dec) freeimg_unload(dec);
    } else {
        test_check(0, "AVIF odd dimensions lossy encode");
    }
    if (mem) freeimg_close_memory(mem);

    /* 5. Monochrome 8-bit greyscale (4:0:0) lossless round-trip */
    mem = freeimg_open_memory(NULL, 0);
    if (mem && freeimg_save_to_memory(FREEIMG_FIF_AVIF, gray8, mem, FREEIMG_AVIF_LOSSLESS)) {
        freeimg_seek_memory(mem, 0, SEEK_SET);
        dec = freeimg_load_from_memory(FREEIMG_FIF_AVIF, mem, 0);
        max_err = compare_bitmap_max_err(gray8, dec, &mae);
        test_check(dec != NULL && freeimg_get_bpp(dec) == 8 && max_err == 0,
                   "AVIF 8-bit greyscale (4:0:0) lossless bit-exact round-trip");
        if (dec) freeimg_unload(dec);
    } else {
        test_check(0, "AVIF 8-bit greyscale encode");
    }
    if (mem) freeimg_close_memory(mem);

    /* 6. 10-bit High-Bit-Depth (FREEIMG_TYPE_RGB16) round-trip */
    rgb16 = freeimg_allocate_t(FREEIMG_TYPE_RGB16, 32, 24, 48, 0, 0, 0);
    if (rgb16) {
        int y, x;
        for (y = 0; y < 24; y++) {
            freeimg_rgb16 *row = (freeimg_rgb16 *)freeimg_get_scanline(rgb16, (unsigned)y);
            for (x = 0; x < 32; x++) {
                row[x].red   = (fi_u16)((x * 65535) / 31);
                row[x].green = (fi_u16)((y * 65535) / 23);
                row[x].blue  = (fi_u16)(((x + y) * 65535) / 54);
            }
        }
        mem = freeimg_open_memory(NULL, 0);
        if (mem && freeimg_save_to_memory(FREEIMG_FIF_AVIF, rgb16, mem, FREEIMG_AVIF_LOSSLESS)) {
            int ok10 = 0;
            freeimg_seek_memory(mem, 0, SEEK_SET);
            dec = freeimg_load_from_memory(FREEIMG_FIF_AVIF, mem, 0);
            if (dec && freeimg_get_image_type(dec) == FREEIMG_TYPE_RGB16 &&
                freeimg_get_width(dec) == 32 && freeimg_get_height(dec) == 24) {
                int max10 = 0;
                for (y = 0; y < 24; y++) {
                    const freeimg_rgb16 *ra = (const freeimg_rgb16 *)freeimg_get_scanline(rgb16, (unsigned)y);
                    const freeimg_rgb16 *rb = (const freeimg_rgb16 *)freeimg_get_scanline(dec, (unsigned)y);
                    for (x = 0; x < 32; x++) {
                        int dr = abs((int)(ra[x].red >> 6) - (int)(rb[x].red >> 6));
                        int dg = abs((int)(ra[x].green >> 6) - (int)(rb[x].green >> 6));
                        int db = abs((int)(ra[x].blue >> 6) - (int)(rb[x].blue >> 6));
                        if (dr > max10) max10 = dr;
                        if (dg > max10) max10 = dg;
                        if (db > max10) max10 = db;
                    }
                }
                if (max10 == 0) ok10 = 1;
            }
            test_check(ok10, "AVIF 10-bit HDR (RGB16) lossless 10-bit-exact round-trip");
            if (dec) freeimg_unload(dec);
        } else {
            test_check(0, "AVIF 10-bit RGB16 encode");
        }
        if (mem) freeimg_close_memory(mem);
        freeimg_unload(rgb16);
    }

    /* 7. Full Metadata Round-Trip: EXIF 2.32 + GPS + ICC Profile + XMP */
    {
        freeimg_bitmap *msrc = make_gradient_rgb24(32, 24);
        static const char icc_dummy[] = "FREEIMG_AVIF_ICC_TEST_PROFILE_0123456789";
        static const char xmp_dummy[] = "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\"><rdf:RDF/></x:xmpmeta>";
        freeimg_gps_info gps_in, gps_out;
        freeimg_tag *xtag;
        int meta_ok = 0;

        memset(&gps_in, 0, sizeof(gps_in));
        gps_in.has_lat_lon  = 1;
        gps_in.latitude     = 13.756331;
        gps_in.longitude    = 100.501765;
        gps_in.has_altitude = 1;
        gps_in.altitude     = 14.5;
        freeimg_gps_set(msrc, &gps_in);
        freeimg_set_metadata_key_value(FREEIMG_MD_EXIF_MAIN, msrc, "Make", "FreeImgAVIF");
        freeimg_create_icc_profile(msrc, icc_dummy, (fi_u32)sizeof(icc_dummy));

        xtag = freeimg_create_tag();
        if (xtag) {
            freeimg_set_tag_key(xtag, "XMLPacket");
            freeimg_set_tag_type(xtag, FREEIMG_MDT_BYTE);
            freeimg_set_tag_count(xtag, (fi_u32)(sizeof(xmp_dummy) - 1));
            freeimg_set_tag_length(xtag, (fi_u32)(sizeof(xmp_dummy) - 1));
            freeimg_set_tag_value(xtag, xmp_dummy);
            freeimg_set_metadata(FREEIMG_MD_XMP, msrc, "XMLPacket", xtag);
            freeimg_delete_tag(xtag);
        }

        mem = freeimg_open_memory(NULL, 0);
        if (mem && freeimg_save_to_memory(FREEIMG_FIF_AVIF, msrc, mem, 85)) {
            freeimg_seek_memory(mem, 0, SEEK_SET);
            dec = freeimg_load_from_memory(FREEIMG_FIF_AVIF, mem, 0);
            if (dec) {
                freeimg_icc_profile *icc_out = freeimg_get_icc_profile(dec);
                freeimg_tag *xmp_out = NULL;
                freeimg_tag *make_out = NULL;
                int gps_ok = freeimg_gps_get(dec, &gps_out) &&
                             gps_out.has_lat_lon &&
                             fabs(gps_out.latitude - 13.756331) < 1e-4 &&
                             fabs(gps_out.longitude - 100.501765) < 1e-4 &&
                             gps_out.has_altitude &&
                             fabs(gps_out.altitude - 14.5) < 0.1;
                int icc_ok = (icc_out != NULL && icc_out->size == (fi_u32)sizeof(icc_dummy) &&
                              memcmp(icc_out->data, icc_dummy, sizeof(icc_dummy)) == 0);
                int xmp_ok = (freeimg_get_metadata(FREEIMG_MD_XMP, dec, "XMLPacket", &xmp_out) &&
                              xmp_out != NULL &&
                              freeimg_get_tag_length(xmp_out) == (fi_u32)(sizeof(xmp_dummy) - 1) &&
                              memcmp(freeimg_get_tag_value(xmp_out), xmp_dummy, sizeof(xmp_dummy) - 1) == 0);
                int mk_ok  = (freeimg_get_metadata(FREEIMG_MD_EXIF_MAIN, dec, "Make", &make_out) &&
                              make_out != NULL &&
                              strcmp((const char *)freeimg_get_tag_value(make_out), "FreeImgAVIF") == 0);
                if (gps_ok && icc_ok && xmp_ok && mk_ok) meta_ok = 1;
                freeimg_unload(dec);
            }
        }
        test_check(meta_ok, "AVIF metadata round-trip (EXIF 2.32 + GPS + ICC + XMP)");
        if (mem) freeimg_close_memory(mem);
        freeimg_unload(msrc);
    }

    /* 8. Synthetic 2x2 Tiled Grid (dimg) + irot(90 CCW) + imir(H) AVIF Decode */
    {
        freeimg_bitmap *tile = make_gradient_rgb24(16, 16);
        freeimg_memory *tmem = freeimg_open_memory(NULL, 0);
        fi_u8 *tptr = NULL;
        fi_u32 tsz = 0;
        const fi_u8 *obu = NULL;
        size_t obu_len = 0;
        int grid_ok = 0;

        if (tile && tmem && freeimg_save_to_memory(FREEIMG_FIF_AVIF, tile, tmem, FREEIMG_AVIF_LOSSLESS) &&
            freeimg_acquire_memory(tmem, &tptr, &tsz) && tptr && tsz > 16) {
            /* Locate mdat payload (raw AV1 OBU) */
            size_t pos = 0;
            while (pos + 8 <= (size_t)tsz) {
                fi_u32 bsz = ((fi_u32)tptr[pos] << 24) | ((fi_u32)tptr[pos+1] << 16) |
                             ((fi_u32)tptr[pos+2] << 8) | (fi_u32)tptr[pos+3];
                if (bsz < 8 || pos + bsz > (size_t)tsz) break;
                if (memcmp(tptr + pos + 4, "mdat", 4) == 0) {
                    obu = tptr + pos + 8;
                    obu_len = (size_t)bsz - 8;
                    break;
                }
                pos += bsz;
            }
        }

        if (obu && obu_len > 0) {
            /* Assemble minimal MIAF 2x2 grid AVIF (item 1 = 32x32 grid, items 2..5 = 16x16 tiles)
             * with irot(angle=1 -> 90 CCW) & imir(axis=1 -> H) on primary grid item */
            fi_u8 *gb = (fi_u8 *)calloc(1, 2048 + obu_len);
            if (gb) {
                size_t p = 0, meta_start, iprp_start, ipco_start, iloc_off_pos[5], mdat_start, grid_off, obu_off;
                int ti;
                /* ftyp (24 bytes): avif + mif1 + miaf */
                put_be32_buf(gb + p, 24); memcpy(gb + p + 4, "ftypavif", 8);
                put_be32_buf(gb + p + 12, 0); memcpy(gb + p + 16, "avifmif1", 8); p += 24;

                /* meta (FullBox) */
                meta_start = p; p += 12;
                memcpy(gb + meta_start + 4, "meta", 4);

                /* hdlr (33 bytes) */
                put_be32_buf(gb + p, 33); memcpy(gb + p + 4, "hdlr", 4);
                memcpy(gb + p + 16, "pict", 4); p += 33;

                /* pitm (14 bytes, item_id = 1) */
                put_be32_buf(gb + p, 14); memcpy(gb + p + 4, "pitm", 4);
                put_be16_buf(gb + p + 12, 1); p += 14;

                /* iinf (5 infe items: id 1 = grid, ids 2..5 = av01) */
                {
                    size_t iinf_s = p;
                    p += 14;
                    memcpy(gb + iinf_s + 4, "iinf", 4);
                    put_be16_buf(gb + iinf_s + 12, 5);
                    for (ti = 1; ti <= 5; ti++) {
                        put_be32_buf(gb + p, 21); memcpy(gb + p + 4, "infe", 4);
                        gb[p + 8] = 2; /* version 2 */
                        put_be16_buf(gb + p + 12, (fi_u16)ti);
                        memcpy(gb + p + 16, (ti == 1) ? "grid" : "av01", 4);
                        gb[p + 20] = 0;
                        p += 21;
                    }
                    put_be32_buf(gb + iinf_s, (fi_u32)(p - iinf_s));
                }

                /* iref -> dimg (from 1 -> [2, 3, 4, 5]) */
                {
                    size_t iref_s = p;
                    p += 12;
                    memcpy(gb + iref_s + 4, "iref", 4);
                    put_be32_buf(gb + p, 20); memcpy(gb + p + 4, "dimg", 4);
                    put_be16_buf(gb + p + 8, 1);  /* from_item_id = 1 */
                    put_be16_buf(gb + p + 10, 4); /* ref_count = 4 */
                    put_be16_buf(gb + p + 12, 2);
                    put_be16_buf(gb + p + 14, 3);
                    put_be16_buf(gb + p + 16, 4);
                    put_be16_buf(gb + p + 18, 5);
                    p += 20;
                    put_be32_buf(gb + iref_s, (fi_u32)(p - iref_s));
                }

                /* iprp -> ipco (1: ispe 32x32, 2: irot 90CCW, 3: imir H, 4: ispe 16x16) + ipma */
                iprp_start = p; p += 8;
                memcpy(gb + iprp_start + 4, "iprp", 4);
                ipco_start = p; p += 8;
                memcpy(gb + ipco_start + 4, "ipco", 4);
                /* prop 1: ispe 32x32 */
                put_be32_buf(gb + p, 20); memcpy(gb + p + 4, "ispe", 4);
                put_be32_buf(gb + p + 12, 32); put_be32_buf(gb + p + 16, 32); p += 20;
                /* prop 2: irot (angle=1 -> 90 CCW) */
                put_be32_buf(gb + p, 9); memcpy(gb + p + 4, "irot", 4);
                gb[p + 8] = 1; p += 9;
                /* prop 3: imir (axis=1 -> horizontal) */
                put_be32_buf(gb + p, 9); memcpy(gb + p + 4, "imir", 4);
                gb[p + 8] = 1; p += 9;
                /* prop 4: ispe 16x16 */
                put_be32_buf(gb + p, 20); memcpy(gb + p + 4, "ispe", 4);
                put_be32_buf(gb + p + 12, 16); put_be32_buf(gb + p + 16, 16); p += 20;
                put_be32_buf(gb + ipco_start, (fi_u32)(p - ipco_start));

                /* ipma: item 1 -> [1, 2, 3]; items 2..5 -> [4] */
                {
                    size_t ipma_s = p;
                    p += 16;
                    memcpy(gb + ipma_s + 4, "ipma", 4);
                    put_be32_buf(gb + ipma_s + 12, 5); /* entry_count = 5 */
                    put_be16_buf(gb + p, 1); gb[p + 2] = 3;
                    gb[p + 3] = 0x01; gb[p + 4] = 0x82; gb[p + 5] = 0x83; p += 6;
                    for (ti = 2; ti <= 5; ti++) {
                        put_be16_buf(gb + p, (fi_u16)ti); gb[p + 2] = 1; gb[p + 3] = 0x04; p += 4;
                    }
                    put_be32_buf(gb + ipma_s, (fi_u32)(p - ipma_s));
                }
                put_be32_buf(gb + iprp_start, (fi_u32)(p - iprp_start));

                /* iloc (v0: offset_size=4, length_size=4, base=0; 5 items) */
                {
                    size_t iloc_s = p;
                    p += 16;
                    memcpy(gb + iloc_s + 4, "iloc", 4);
                    gb[iloc_s + 12] = 0x44; gb[iloc_s + 13] = 0x00;
                    put_be16_buf(gb + iloc_s + 14, 5);
                    for (ti = 0; ti < 5; ti++) {
                        put_be16_buf(gb + p, (fi_u16)(ti + 1)); /* item_id */
                        put_be16_buf(gb + p + 2, 0); /* data_ref_idx */
                        put_be16_buf(gb + p + 4, 1); /* extent_count = 1 */
                        iloc_off_pos[ti] = p + 6;
                        put_be32_buf(gb + p + 6, 0); /* patched below */
                        put_be32_buf(gb + p + 10, (ti == 0) ? 8U : (fi_u32)obu_len);
                        p += 14;
                    }
                    put_be32_buf(gb + iloc_s, (fi_u32)(p - iloc_s));
                }
                put_be32_buf(gb + meta_start, (fi_u32)(p - meta_start));

                /* mdat: 8-byte ImageGrid descriptor + 1 shared AV1 OBU payload */
                mdat_start = p;
                p += 8;
                memcpy(gb + mdat_start + 4, "mdat", 4);
                grid_off = p;
                gb[p + 0] = 0; /* version = 0 */
                gb[p + 1] = 0; /* flags = 0 (16-bit output_w/h) */
                gb[p + 2] = 1; /* rows_minus_one = 1 (2 rows) */
                gb[p + 3] = 1; /* cols_minus_one = 1 (2 cols) */
                put_be16_buf(gb + p + 4, 32);
                put_be16_buf(gb + p + 6, 32);
                p += 8;
                obu_off = p;
                memcpy(gb + p, obu, obu_len);
                p += obu_len;
                put_be32_buf(gb + mdat_start, (fi_u32)(p - mdat_start));

                /* Patch iloc offsets */
                put_be32_buf(gb + iloc_off_pos[0], (fi_u32)grid_off);
                for (ti = 1; ti < 5; ti++) {
                    put_be32_buf(gb + iloc_off_pos[ti], (fi_u32)obu_off);
                }

                {
                    freeimg_memory *gmem = freeimg_open_memory(gb, (fi_u32)p);
                    freeimg_bitmap *gdec = gmem ? freeimg_load_from_memory(FREEIMG_FIF_AVIF, gmem, 0) : NULL;
                    if (gdec && freeimg_get_width(gdec) == 32 && freeimg_get_height(gdec) == 32 &&
                        freeimg_get_bpp(gdec) == 24) {
                        grid_ok = 1;
                    }
                    if (gdec) freeimg_unload(gdec);
                    if (gmem) freeimg_close_memory(gmem);
                }
                free(gb);
            }
        }
        test_check(grid_ok, "AVIF 2x2 tiled grid (dimg) + irot(90 CCW) + imir(H) decode");
        if (tmem) freeimg_close_memory(tmem);
        if (tile) freeimg_unload(tile);
    }

    /* 9. Multi-superblock image (160x120 = 3x2 64x64 SBs) lossless & lossy */
    {
        freeimg_bitmap *big24 = make_gradient_rgb24(160, 120);
        mem = freeimg_open_memory(NULL, 0);
        if (big24 && mem && freeimg_save_to_memory(FREEIMG_FIF_AVIF, big24, mem, FREEIMG_AVIF_LOSSLESS)) {
            freeimg_seek_memory(mem, 0, SEEK_SET);
            dec = freeimg_load_from_memory(FREEIMG_FIF_AVIF, mem, 0);
            max_err = compare_bitmap_max_err(big24, dec, &mae);
            test_check(dec != NULL && freeimg_get_width(dec) == 160 &&
                       freeimg_get_height(dec) == 120 && max_err == 0,
                       "AVIF multi-superblock (160x120) lossless bit-exact round-trip");
            if (dec) freeimg_unload(dec);
        } else {
            test_check(0, "AVIF multi-superblock (160x120) lossless encode");
        }
        if (mem) freeimg_close_memory(mem);

        mem = freeimg_open_memory(NULL, 0);
        if (big24 && mem && freeimg_save_to_memory(FREEIMG_FIF_AVIF, big24, mem, 80)) {
            freeimg_seek_memory(mem, 0, SEEK_SET);
            dec = freeimg_load_from_memory(FREEIMG_FIF_AVIF, mem, 0);
            max_err = compare_bitmap_max_err(big24, dec, &mae);
            test_check(dec != NULL && freeimg_get_width(dec) == 160 &&
                       freeimg_get_height(dec) == 120 && mae < 8.0,
                       "AVIF multi-superblock (160x120) lossy 4:2:0 round-trip");
            if (dec) freeimg_unload(dec);
        } else {
            test_check(0, "AVIF multi-superblock (160x120) lossy encode");
        }
        if (mem) freeimg_close_memory(mem);
        if (big24) freeimg_unload(big24);
    }

    freeimg_unload(rgb24);
    freeimg_unload(rgba32);
    freeimg_unload(odd24);
    freeimg_unload(gray8);
}

static void test_codecs_and_exr(void) {
    freeimg_bitmap *rgb24  = make_gradient_rgb24(64, 48);
    freeimg_bitmap *rgba32 = make_gradient_rgba32(64, 48);
    freeimg_bitmap *gray8  = freeimg_convert_to_8bits(rgb24);
    freeimg_bitmap *mono1  = freeimg_threshold(gray8, 128);
    freeimg_bitmap *hdr    = make_hdr_rgbf(64, 48);

    printf("\n--- [2] Multi-Format Codec Round-Trips (25+ Codecs + AVIF + EXR + DNG 1.6) ---\n");
    test_check(freeimg_get_fif_count() >= 38, "All 38 formats registered in O(1) plugin table");

    test_check(roundtrip_mem(FREEIMG_FIF_BMP,    rgb24,  0, 0), "BMP 24-bit round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_BMP,    gray8,  FREEIMG_BMP_SAVE_RLE, 0), "BMP 8-bit RLE round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_ICO,    rgba32, 0, 0), "ICO 32-bit RGBA round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_JPEG,   rgb24,  85, 0), "JPEG 24-bit round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_PNG,    rgba32, 0, 0), "PNG 32-bit RGBA round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_TIFF,   rgb24,  FREEIMG_TIFF_DEFLATE, 0), "TIFF Deflate round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_TIFF,   rgb24,  FREEIMG_TIFF_LZW, 0), "TIFF LZW round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_GIF,    gray8,  0, 0), "GIF 8-bit LZW round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_TARGA,  rgba32, FREEIMG_TARGA_SAVE_RLE, 0), "TGA 32-bit RLE round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_PPMRAW, rgb24,  0, 0), "PPMRAW round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_PPM,    rgb24,  FREEIMG_PNM_SAVE_ASCII, 0), "PPM ASCII round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_PGMRAW, gray8,  0, 0), "PGMRAW round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_PBMRAW, mono1,  0, 0), "PBMRAW round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_WBMP,   mono1,  0, 0), "WBMP 1-bit round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_XPM,    rgb24,  0, 0), "XPM round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_HDR,    hdr,    0, 0), "Radiance HDR (RGBE) round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_PFM,    hdr,    0, 0), "Portable FloatMap (PFM) round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_PSD,    rgba32, 0, 0), "Photoshop PSD round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_J2K,    rgb24,  0, 0), "JPEG 2000 (J2K) round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_JP2,    rgb24,  0, 0), "JPEG 2000 (JP2) round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_WEBP,   rgba32, FREEIMG_WEBP_LOSSLESS, 0), "WebP lossless RGBA round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_WEBP,   rgb24,  85, 0), "WebP lossy RGB round-trip");
    test_check(roundtrip_mem(FREEIMG_FIF_JXR,    rgb24,  85, 0), "JPEG-XR (JXR) round-trip");

    /* Native OpenEXR 2.0 across ALL compression modes */
    test_check(roundtrip_mem(FREEIMG_FIF_EXR, hdr, FREEIMG_EXR_NONE  | FREEIMG_EXR_FLOAT, 0), "OpenEXR 2.0 NONE (float32)");
    test_check(roundtrip_mem(FREEIMG_FIF_EXR, hdr, FREEIMG_EXR_ZIP   | FREEIMG_EXR_FLOAT, 0), "OpenEXR 2.0 ZIP (float32)");
    test_check(roundtrip_mem(FREEIMG_FIF_EXR, hdr, FREEIMG_EXR_PIZ, 0),                       "OpenEXR 2.0 PIZ (half16 wavelet+Huff)");
    test_check(roundtrip_mem(FREEIMG_FIF_EXR, hdr, FREEIMG_EXR_PXR24 | FREEIMG_EXR_FLOAT, 0), "OpenEXR 2.0 PXR24 (24-bit delta+ZLib)");
    test_check(roundtrip_mem(FREEIMG_FIF_EXR, hdr, FREEIMG_EXR_B44, 0),                       "OpenEXR 2.0 B44 (4x4 half block)");
    test_check(roundtrip_mem(FREEIMG_FIF_EXR, hdr, FREEIMG_EXR_LC    | FREEIMG_EXR_ZIP, 0),   "OpenEXR 2.0 Luminance/Chroma (Y/RY/BY)");

    /* Synthetic DNG 1.4-1.6 Camera RAW tests */
    test_synthetic_dng_raw();

    /* AVIF (dav1d 1.6.0 + ISOBMFF + Pure-C AV1 still encoder) tests */
    test_avif_codec();

    /* Multi-page TIFF and GIF */
    {
        freeimg_memory *mem = freeimg_open_memory(NULL, 0);
        freeimg_multibitmap *mb = freeimg_open_multibitmap(FREEIMG_FIF_TIFF, "test_mp_tmp.tif", 1, 0, 1, 0);
        int pages = 0;
        if (mb) {
            freeimg_append_page(mb, rgb24);
            freeimg_append_page(mb, rgb24);
            freeimg_append_page(mb, rgb24);
            freeimg_close_multibitmap(mb, FREEIMG_TIFF_DEFLATE);
            mb = freeimg_open_multibitmap(FREEIMG_FIF_TIFF, "test_mp_tmp.tif", 0, 1, 0, 0);
            if (mb) {
                pages = freeimg_get_page_count(mb);
                freeimg_close_multibitmap(mb, 0);
            }
            remove("test_mp_tmp.tif");
        }
        test_check(pages == 3, "Multi-page TIFF write & reload (3 pages)");
        if (mem) freeimg_close_memory(mem);
    }

    {
        freeimg_multibitmap *mb = freeimg_open_multibitmap(FREEIMG_FIF_GIF, "test_mp_tmp.gif", 1, 0, 1, 0);
        int pages = 0;
        if (mb) {
            freeimg_append_page(mb, gray8);
            freeimg_append_page(mb, gray8);
            freeimg_close_multibitmap(mb, 0);
            mb = freeimg_open_multibitmap(FREEIMG_FIF_GIF, "test_mp_tmp.gif", 0, 1, 0, 0);
            if (mb) {
                pages = freeimg_get_page_count(mb);
                freeimg_close_multibitmap(mb, 0);
            }
            remove("test_mp_tmp.gif");
        }
        test_check(pages == 2, "Multi-page GIF write & reload (2 frames)");
    }

    freeimg_unload(rgb24);
    freeimg_unload(rgba32);
    freeimg_unload(gray8);
    freeimg_unload(mono1);
    freeimg_unload(hdr);
}

/* =========================================================================
 * Test 3: Narrow / Wide Unicode / FILE* / Opaque void* / MMap I/O
 * ========================================================================= */

static void test_io_and_unicode(void) {
    freeimg_bitmap *src = make_gradient_rgb24(48, 32);
    static const wchar_t wpath[] = {
        'f','r','e','e','i','m','g','_','u','n','i','_',
        (wchar_t)0x00E9,'_',(wchar_t)0x0E44,'.','p','n','g', 0
    };
    FILE *fp;
    void *oh;
    freeimg_io io;
    mem_custom_stream cs;
    freeimg_filemap *fm;
    freeimg_bitmap *dib;

    printf("\n--- [3] Unicode (_w), FILE*, Opaque void*, Custom I/O & Zero-Copy MMap ---\n");

    /* Wide Unicode path save + auto mmap load */
    test_check(freeimg_save_w(FREEIMG_FIF_PNG, src, wpath, 0) == 1, "Save PNG via Unicode wchar_t path");
    dib = freeimg_load_auto_w(wpath, 0);
    test_check(dib != NULL && freeimg_get_width(dib) == 48, "Auto-detect & zero-copy mmap load via wchar_t path");
    if (dib) freeimg_unload(dib);

    /* Explicit filemap load */
    fm = freeimg_mopen_w(wpath);
    test_check(fm != NULL && freeimg_msize(fm) > 0, "Open zero-copy OS memory map (wide path)");
    if (fm) {
        dib = freeimg_load_from_mmap(FREEIMG_FIF_PNG, fm, 0);
        test_check(dib != NULL && freeimg_get_height(dib) == 32, "Decode PNG directly from OS filemap");
        if (dib) freeimg_unload(dib);
        freeimg_mclose(fm);
    }

    /* Remove wide test file */
#ifdef _WIN32
    _wremove(wpath);
#else
    remove("freeimg_uni_\xC3\xA9_\xE0\xB9\x84.png");
#endif

    /* FILE* save & load */
    fp = freeimg_create_file("test_fp_tmp.bmp");
    test_check(fp != NULL && freeimg_save_to_fp(FREEIMG_FIF_BMP, src, fp, 0), "Save BMP to FILE*");
    if (fp) freeimg_close_file(fp);
    fp = freeimg_open_file("test_fp_tmp.bmp", "rb");
    dib = fp ? freeimg_load_from_fp(FREEIMG_FIF_BMP, fp, 0) : NULL;
    if (fp) freeimg_close_file(fp);
    test_check(dib != NULL && freeimg_get_width(dib) == 48, "Load BMP from FILE*");
    if (dib) freeimg_unload(dib);
    remove("test_fp_tmp.bmp");

    /* Opaque void* handle file open/create + default io */
    oh = freeimg_create_handle("test_oh_tmp.png");
    freeimg_set_default_io(&io);
    test_check(oh != NULL && freeimg_save_to_handle(FREEIMG_FIF_PNG, src, &io, oh, 0),
               "Save PNG to opaque void* file handle");
    if (oh) freeimg_close_handle(oh);
    oh = freeimg_open_handle("test_oh_tmp.png", "rb");
    dib = oh ? freeimg_load_from_handle(FREEIMG_FIF_PNG, &io, oh, 0) : NULL;
    if (oh) freeimg_close_handle(oh);
    test_check(dib != NULL && freeimg_get_width(dib) == 48, "Load PNG from opaque void* file handle");
    if (dib) freeimg_unload(dib);
    remove("test_oh_tmp.png");

    /* Custom caller-implemented void* stream callbacks */
    memset(&cs, 0, sizeof(cs));
    freeimg_set_custom_io(&io, custom_read, custom_write, custom_seek, custom_tell);
    test_check(freeimg_save_to_handle(FREEIMG_FIF_PNG, src, &io, &cs, 0) == 1 && cs.len > 0,
               "Save PNG via custom void* stream vtable");
    cs.pos = 0;
    dib = freeimg_load_from_handle(FREEIMG_FIF_PNG, &io, &cs, 0);
    test_check(dib != NULL && freeimg_get_width(dib) == 48, "Load PNG via custom void* stream vtable");
    if (dib) freeimg_unload(dib);
    free(cs.buf);

    /* Lossless JPEG transform via memory streams */
    {
        freeimg_memory *src_j = freeimg_open_memory(NULL, 0);
        freeimg_memory *dst_j = freeimg_open_memory(NULL, 0);
        int ok = 0;
        if (src_j && dst_j && freeimg_save_to_memory(FREEIMG_FIF_JPEG, src, src_j, 90)) {
            freeimg_seek_memory(src_j, 0, SEEK_SET);
            if (freeimg_jpeg_transform_combined_from_memory(src_j, dst_j, FREEIMG_JPEG_OP_ROTATE_90,
                                                            NULL, NULL, NULL, NULL, 0)) {
                freeimg_seek_memory(dst_j, 0, SEEK_SET);
                dib = freeimg_load_from_memory(FREEIMG_FIF_JPEG, dst_j, 0);
                if (dib) {
                    ok = (freeimg_get_width(dib) == 32 && freeimg_get_height(dib) == 48);
                    freeimg_unload(dib);
                }
            }
        }
        test_check(ok, "Lossless JPEG DCT 90-deg rotation via memory stream");
        if (src_j) freeimg_close_memory(src_j);
        if (dst_j) freeimg_close_memory(dst_j);
    }

    freeimg_unload(src);
}

/* =========================================================================
 * Test 4: Conversions, Quantizers, Dithering, HDR Tonemapping & Toolkit
 * ========================================================================= */

static void test_processing_pipeline(void) {
    freeimg_bitmap *rgb24 = make_gradient_rgb24(128, 96);
    freeimg_bitmap *hdr   = make_hdr_rgbf(64, 64);
    freeimg_bitmap *tmp, *tmp2;

    printf("\n--- [4] Conversions, Quantizers, HDR Tonemapping, Toolkit & ZLib ---\n");

    /* Quantizers */
    tmp = freeimg_color_quantize(rgb24, FREEIMG_QUANT_WU);
    test_check(tmp != NULL && freeimg_get_bpp(tmp) == 8, "Xiaolin Wu 24->8 color quantizer");
    if (tmp) freeimg_unload(tmp);

    tmp = freeimg_color_quantize(rgb24, FREEIMG_QUANT_NN);
    test_check(tmp != NULL && freeimg_get_bpp(tmp) == 8, "NeuQuant neural-net quantizer");
    if (tmp) freeimg_unload(tmp);

    /* Dithering */
    tmp = freeimg_dither(rgb24, FREEIMG_DITHER_FS);
    test_check(tmp != NULL && freeimg_get_bpp(tmp) == 1, "Floyd-Steinberg dithering");
    if (tmp) freeimg_unload(tmp);

    tmp = freeimg_dither(rgb24, FREEIMG_DITHER_BAYER8X8);
    test_check(tmp != NULL && freeimg_get_bpp(tmp) == 1, "Bayer 8x8 ordered dithering");
    if (tmp) freeimg_unload(tmp);

    /* HDR Tone Mapping */
    tmp = freeimg_tmo_drago03(hdr, 2.2, 0.0);
    test_check(tmp != NULL && freeimg_get_bpp(tmp) == 24, "HDR Tone Mapping: Drago 2003");
    if (tmp) freeimg_unload(tmp);

    tmp = freeimg_tmo_reinhard05(hdr, 0.0, 0.0);
    test_check(tmp != NULL && freeimg_get_bpp(tmp) == 24, "HDR Tone Mapping: Reinhard 2005");
    if (tmp) freeimg_unload(tmp);

    tmp = freeimg_tmo_fattal02(hdr, 0.5, 0.05);
    test_check(tmp != NULL && freeimg_get_bpp(tmp) == 24, "HDR Tone Mapping: Fattal 2002 (Multigrid Poisson)");
    if (tmp) freeimg_unload(tmp);

    /* Parallel Toolkit: Rescale, Rotate, Flip, Channels, Histogram, Copy/Paste */
    tmp = freeimg_rescale(rgb24, 256, 192, FREEIMG_FILTER_LANCZOS3);
    test_check(tmp != NULL && freeimg_get_width(tmp) == 256 && freeimg_get_height(tmp) == 192,
               "Parallel Lanczos3 2-pass rescale");
    if (tmp) {
        fi_u32 hist[256];
        test_check(freeimg_flip_horizontal(tmp) && freeimg_flip_vertical(tmp), "Flip horizontal & vertical");
        test_check(freeimg_adjust_gamma(tmp, 1.2) && freeimg_adjust_contrast(tmp, 10.0), "Gamma & contrast adjustments");
        test_check(freeimg_get_histogram(tmp, hist, FREEIMG_CHAN_RED), "Red channel histogram");
        tmp2 = freeimg_rotate(tmp, 90.0, NULL);
        test_check(tmp2 != NULL && freeimg_get_width(tmp2) == 192 && freeimg_get_height(tmp2) == 256,
                   "Exact 90-degree rotation");
        if (tmp2) freeimg_unload(tmp2);
        tmp2 = freeimg_rotate(tmp, 33.5, NULL);
        test_check(tmp2 != NULL && freeimg_get_width(tmp2) > 256, "Parallel arbitrary-angle rotation (33.5 deg)");
        if (tmp2) freeimg_unload(tmp2);
        tmp2 = freeimg_get_channel(tmp, FREEIMG_CHAN_GREEN);
        test_check(tmp2 != NULL && freeimg_get_bpp(tmp2) == 8 && freeimg_set_channel(tmp, tmp2, FREEIMG_CHAN_BLUE),
                   "Channel extract & insert");
        if (tmp2) freeimg_unload(tmp2);
        freeimg_unload(tmp);
    }

    /* ZLib compress/uncompress + GZip/GUnzip + CRC32 */
    {
        const fi_u8 msg[] = "freeimg ANSI C89 standalone high-performance image library!";
        fi_u8 comp[256], out[256];
        fi_u32 clen, ulen, crc;
        clen = freeimg_zlib_compress(comp, sizeof(comp), msg, (fi_u32)sizeof(msg));
        ulen = freeimg_zlib_uncompress(out, sizeof(out), comp, clen);
        crc  = freeimg_zlib_crc32(0, msg, (fi_u32)sizeof(msg));
        test_check(ulen == (fi_u32)sizeof(msg) && memcmp(out, msg, sizeof(msg)) == 0 && crc != 0,
                   "ZLib compress/uncompress & CRC32");
    }

    freeimg_unload(rgb24);
    freeimg_unload(hdr);
}

/* =========================================================================
 * Test 4b: Extended Manipulation Suite (All 5 Groups — 37 Functions)
 * ========================================================================= */

static void test_manipulation_groups(void) {
    freeimg_bitmap *rgb24  = make_gradient_rgb24(64, 48);
    freeimg_bitmap *rgba32 = make_gradient_rgba32(64, 48);
    freeimg_bitmap *tmp, *tmp2;

    printf("\n--- [4b] Extended Manipulation Toolkit (Groups 1-5: 37 Functions) ---\n");

    /* Group 1: EXIF auto-orientation, unpremultiply alpha, auto-crop, blend modes */
    {
        freeimg_tag *otag = freeimg_create_tag();
        fi_u16 o6 = 6U;
        if (otag) {
            freeimg_set_tag_key(otag, "Orientation");
            freeimg_set_tag_id(otag, 0x0112U);
            freeimg_set_tag_type(otag, FREEIMG_MDT_SHORT);
            freeimg_set_tag_count(otag, 1U);
            freeimg_set_tag_length(otag, 2U);
            freeimg_set_tag_value(otag, &o6);
            freeimg_set_metadata(FREEIMG_MD_EXIF_MAIN, rgb24, "Orientation", otag);
            freeimg_delete_tag(otag);
        }
        tmp = freeimg_apply_exif_orientation(rgb24);
        {
            freeimg_tag *after = NULL;
            fi_u16 after_v = 0;
            if (tmp && freeimg_get_metadata(FREEIMG_MD_EXIF_MAIN, tmp, "Orientation", &after) && after) {
                after_v = *(const fi_u16 *)freeimg_get_tag_value(after);
            }
            test_check(tmp != NULL && freeimg_get_width(tmp) == 48 && freeimg_get_height(tmp) == 64 && after_v == 1U,
                       "EXIF auto-orientation (Orientation=6 -> 48x64 & reset to 1)");
        }
        if (tmp) freeimg_unload(tmp);
    }

    {
        freeimg_bitmap *p32 = freeimg_clone(rgba32);
        int ok_u = (p32 != NULL && freeimg_premultiply_alpha(p32) && freeimg_unpremultiply_alpha(p32));
        double psnr = (ok_u) ? freeimg_compare_psnr(rgba32, p32) : -1.0;
        test_check(ok_u && psnr > 40.0, "Premultiply / unpremultiply alpha round-trip (PSNR > 40 dB)");
        if (p32) freeimg_unload(p32);
    }

    {
        freeimg_rgbquad bk;
        freeimg_bitmap *pad;
        bk.red = 10; bk.green = 20; bk.blue = 30; bk.reserved = 255;
        pad = freeimg_enlarge_canvas(rgb24, 6, 4, 8, 5, &bk, FREEIMG_COLOR_IS_RGB_COLOR);
        tmp = pad ? freeimg_auto_crop(pad, &bk, 2) : NULL;
        test_check(tmp != NULL && freeimg_get_width(tmp) == 64 && freeimg_get_height(tmp) == 48,
                   "Auto-crop solid border back to exact 64x48");
        if (tmp) freeimg_unload(tmp);
        if (pad) freeimg_unload(pad);
    }

    {
        freeimg_bitmap *dst = freeimg_clone(rgba32);
        int ok = (dst != NULL &&
                  freeimg_blend(dst, rgba32, 4, 4, FREEIMG_BLEND_MULTIPLY, 0.5) &&
                  freeimg_blend(dst, rgba32, 8, 8, FREEIMG_BLEND_SCREEN, 0.5) &&
                  freeimg_blend(dst, rgba32, 0, 0, FREEIMG_BLEND_OVERLAY, 0.5) &&
                  freeimg_blend(dst, rgba32, 0, 0, FREEIMG_BLEND_SOFT_LIGHT, 0.4));
        test_check(ok, "Porter-Duff alpha blend modes (Multiply/Screen/Overlay/SoftLight)");
        if (dst) freeimg_unload(dst);
    }

    /* Group 2: Spatial Filters & Edge Detection */
    tmp = freeimg_blur_gaussian(rgb24, 1.5);
    test_check(tmp != NULL && freeimg_get_width(tmp) == 64 && freeimg_compare_psnr(rgb24, tmp) > 25.0,
               "Separable parallel Gaussian blur (sigma=1.5)");
    if (tmp) freeimg_unload(tmp);

    tmp = freeimg_blur_box(rgb24, 2);
    test_check(tmp != NULL && freeimg_get_width(tmp) == 64, "O(1) sliding-window parallel box blur");
    if (tmp) freeimg_unload(tmp);

    tmp = freeimg_unsharp_mask(rgb24, 1.2, 0.8, 2);
    test_check(tmp != NULL && freeimg_get_width(tmp) == 64, "Parallel unsharp mask");
    if (tmp) freeimg_unload(tmp);

    tmp = freeimg_sharpen(rgb24, 0.5);
    test_check(tmp != NULL && freeimg_get_width(tmp) == 64, "Parallel 3x3 sharpen");
    if (tmp) freeimg_unload(tmp);

    tmp = freeimg_median_filter(rgb24, 2);
    test_check(tmp != NULL && freeimg_get_width(tmp) == 64, "Parallel Huang histogram median filter");
    if (tmp) freeimg_unload(tmp);

    tmp = freeimg_bilateral_filter(rgb24, 2.0, 20.0);
    test_check(tmp != NULL && freeimg_get_width(tmp) == 64, "Parallel edge-preserving bilateral filter");
    if (tmp) freeimg_unload(tmp);

    {
        static const double emboss[9] = { -2, -1, 0, -1, 1, 1, 0, 1, 2 };
        tmp = freeimg_convolve(rgb24, emboss, 3, 3, 1.0, 0.0);
        test_check(tmp != NULL && freeimg_get_width(tmp) == 64, "Parallel arbitrary 2D convolution (3x3 emboss)");
        if (tmp) freeimg_unload(tmp);
    }

    {
        freeimg_bitmap *e_sob = freeimg_edge_detect(rgb24, FREEIMG_EDGE_SOBEL);
        freeimg_bitmap *e_sch = freeimg_edge_detect(rgb24, FREEIMG_EDGE_SCHARR);
        freeimg_bitmap *e_lap = freeimg_edge_detect(rgb24, FREEIMG_EDGE_LAPLACIAN);
        freeimg_bitmap *e_can = freeimg_edge_detect(rgb24, FREEIMG_EDGE_CANNY);
        test_check(e_sob && e_sch && e_lap && e_can &&
                   freeimg_get_bpp(e_sob) == 8 && freeimg_get_bpp(e_can) == 8,
                   "Edge detection (Sobel, Scharr, Laplacian, Canny)");
        if (e_sob) freeimg_unload(e_sob);
        if (e_sch) freeimg_unload(e_sch);
        if (e_lap) freeimg_unload(e_lap);
        if (e_can) freeimg_unload(e_can);
    }

    /* Group 3: Color Grading & Auto-Enhancement */
    {
        freeimg_bitmap *c = freeimg_clone(rgb24);
        static const double id20[20] = {
            1,0,0,0,0, 0,1,0,0,0, 0,0,1,0,0, 0,0,0,1,0
        };
        int ok = (c != NULL &&
                  freeimg_adjust_hsl(c, 15.0, 20.0, 5.0) &&
                  freeimg_adjust_vibrance(c, 25.0) &&
                  freeimg_adjust_white_balance(c, 10.0, -5.0) &&
                  freeimg_auto_white_balance(c) &&
                  freeimg_auto_levels(c, 0.5) &&
                  freeimg_equalize_histogram(c) &&
                  freeimg_clahe(c, 2.5, 16) &&
                  freeimg_color_matrix(c, id20) &&
                  freeimg_sepia(c, 0.8) &&
                  freeimg_posterize(c, 8) &&
                  freeimg_vignette(c, 0.5, 0.85));
        test_check(ok, "Color grading suite (HSL, vibrance, WB, auto-levels, histeq, CLAHE, matrix, sepia, posterize, vignette)");
        if (c) freeimg_unload(c);
    }

    /* Group 4: Affine/Perspective Warps, Morphology, Otsu/Adaptive Threshold, PSNR/SSIM, pHash */
    {
        static const double aff_id[6]  = { 1.0, 0.0, 0.0, 0.0, 1.0, 0.0 };
        static const double persp[9]   = { 1.0, 0.05, 0.0, 0.0, 1.0, 0.0, 0.001, 0.0, 1.0 };
        tmp  = freeimg_affine_transform(rgb24, aff_id, 64, 48, FREEIMG_FILTER_BILINEAR, NULL);
        tmp2 = freeimg_perspective_transform(rgb24, persp, 64, 48, FREEIMG_FILTER_BICUBIC, NULL);
        test_check(tmp != NULL && tmp2 != NULL &&
                   freeimg_compare_psnr(rgb24, tmp) >= 999.0 &&
                   freeimg_compare_ssim(rgb24, tmp) > 0.999,
                   "Affine identity (exact PSNR/SSIM) & Perspective homography warp");
        if (tmp) freeimg_unload(tmp);
        if (tmp2) freeimg_unload(tmp2);
    }

    {
        freeimg_bitmap *m1 = freeimg_morph(rgb24, FREEIMG_MORPH_ERODE, 1);
        freeimg_bitmap *m2 = freeimg_morph(rgb24, FREEIMG_MORPH_DILATE, 1);
        freeimg_bitmap *m3 = freeimg_morph(rgb24, FREEIMG_MORPH_OPEN, 1);
        freeimg_bitmap *m4 = freeimg_morph(rgb24, FREEIMG_MORPH_CLOSE, 1);
        freeimg_bitmap *m5 = freeimg_morph(rgb24, FREEIMG_MORPH_GRADIENT, 1);
        test_check(m1 && m2 && m3 && m4 && m5, "O(1) monotone-deque morphology (Erode/Dilate/Open/Close/Gradient)");
        if (m1) freeimg_unload(m1);
        if (m2) freeimg_unload(m2);
        if (m3) freeimg_unload(m3);
        if (m4) freeimg_unload(m4);
        if (m5) freeimg_unload(m5);
    }

    {
        fi_u8 otsu_t = 0;
        tmp  = freeimg_threshold_otsu(rgb24, &otsu_t);
        tmp2 = freeimg_threshold_adaptive(rgb24, 15, 2.0);
        test_check(tmp != NULL && freeimg_get_bpp(tmp) == 1 && otsu_t > 10 && otsu_t < 245 &&
                   tmp2 != NULL && freeimg_get_bpp(tmp2) == 1,
                   "Otsu auto-threshold & O(1) integral-image adaptive threshold");
        if (tmp) freeimg_unload(tmp);
        if (tmp2) freeimg_unload(tmp2);
    }

    {
        freeimg_bitmap *scene = freeimg_clone(rgb24);
        freeimg_bitmap *blur;
        freeimg_bitmap *inv;
        freeimg_rgbquad c1, c2;
        fi_u64 ha1, ha2, hd1, hd2, hp1, hp2, hp_inv;
        c1.red = 240; c1.green = 40; c1.blue = 40; c1.reserved = 255;
        c2.red = 20; c2.green = 220; c2.blue = 240; c2.reserved = 255;
        freeimg_draw_circle(scene, 20, 18, 12, &c1, 1, 1, 1);
        freeimg_draw_rect(scene, 34, 10, 58, 40, &c2, 1, 1);
        blur = freeimg_blur_gaussian(scene, 1.0);
        inv  = freeimg_clone(scene);
        if (inv) freeimg_invert(inv);

        ha1 = freeimg_perceptual_hash(scene, FREEIMG_PHASH_AHASH);
        ha2 = freeimg_perceptual_hash(blur,  FREEIMG_PHASH_AHASH);
        hd1 = freeimg_perceptual_hash(scene, FREEIMG_PHASH_DHASH);
        hd2 = freeimg_perceptual_hash(blur,  FREEIMG_PHASH_DHASH);
        hp1 = freeimg_perceptual_hash(scene, FREEIMG_PHASH_PHASH);
        hp2 = freeimg_perceptual_hash(blur,  FREEIMG_PHASH_PHASH);
        hp_inv = freeimg_perceptual_hash(inv, FREEIMG_PHASH_PHASH);

        test_check(freeimg_phash_distance(ha1, ha2) <= 4 &&
                   freeimg_phash_distance(hd1, hd2) <= 6 &&
                   freeimg_phash_distance(hp1, hp2) <= 6 &&
                   freeimg_phash_distance(hp1, hp_inv) >= 16 &&
                   freeimg_compare_ssim(scene, blur) > 0.90,
                   "Perceptual hashes (aHash/dHash/pHash) & SSIM invariance under light blur");
        if (inv) freeimg_unload(inv);
        if (blur) freeimg_unload(blur);
        if (scene) freeimg_unload(scene);
    }

    /* Group 5: 2D Anti-Aliased Drawing & Non-Recursive Flood Fill */
    {
        freeimg_bitmap *canvas = freeimg_allocate(64, 64, 32, 0, 0, 0);
        freeimg_rgbquad white, red, green, blue, yellow;
        int filled_px = 0;
        white.red = 255; white.green = 255; white.blue = 255; white.reserved = 255;
        red.red = 220; red.green = 30; red.blue = 30; red.reserved = 255;
        green.red = 30; green.green = 200; green.blue = 60; green.reserved = 200;
        blue.red = 40; blue.green = 100; blue.blue = 240; blue.reserved = 255;
        yellow.red = 240; yellow.green = 220; yellow.blue = 40; yellow.reserved = 255;

        if (canvas) {
            freeimg_fill_background(canvas, &white, FREEIMG_COLOR_IS_RGBA_COLOR);
            freeimg_draw_rect(canvas, 8, 8, 56, 56, &red, 2, 0);
            filled_px = freeimg_flood_fill(canvas, 32, 32, &yellow, 0);
            freeimg_draw_line(canvas, 4, 4, 60, 60, &blue, 1, 1);
            freeimg_draw_line(canvas, 60, 4, 4, 60, &blue, 3, 1);
            freeimg_draw_circle(canvas, 32, 32, 16, &green, 2, 1, 1);
            freeimg_draw_ellipse(canvas, 32, 32, 24, 12, &red, 2, 0, 1);
        }
        /* Interior of [8..56) with 2px border is [10..54) = 44x44 = 1936 pixels */
        test_check(canvas != NULL && filled_px == 44 * 44,
                   "2D AA drawing (line/rect/circle/ellipse) & exact span-queue flood fill (1936 px)");
        if (canvas) freeimg_unload(canvas);
    }

    freeimg_unload(rgb24);
    freeimg_unload(rgba32);
}

/* =========================================================================
 * Test 5: LRU Image Cache & Multi-Threaded Background Slider Prefetcher
 * ========================================================================= */

static void test_lru_cache_and_slider_prefetch(void) {
    char paths[10][64];
    const char *ptrs[10];
    freeimg_cache *cache;
    freeimg_prefetch *pf;
    freeimg_cache_stats cstats;
    freeimg_prefetch_stats pstats;
    freeimg_bitmap *pinned, *cur;
    double t0, dt_ms;
    int i;

    printf("\n--- [5] O(1) LRU Cache & Multi-Threaded Slider Prefetcher ---\n");

    /* Generate 10 test images on disk (256x256 PNGs) */
    for (i = 0; i < 10; i++) {
        freeimg_bitmap *img = make_gradient_rgb24(256, 256);
        sprintf(paths[i], "fi_slide_%02d.png", i);
        ptrs[i] = paths[i];
        freeimg_save(FREEIMG_FIF_PNG, img, paths[i], FREEIMG_PNG_Z_BEST_SPEED);
        freeimg_unload(img);
    }

    /* Create cache capped at 4 entries, 2 MB */
    cache = freeimg_cache_create(4, 2UL * 1024UL * 1024UL);
    pf    = freeimg_prefetch_create(cache, NULL, 128, 0); /* downscale thumbs to 128px */
    test_check(cache != NULL && pf != NULL, "Create byte-bounded LRU cache & slider prefetcher");

    t0 = now_ms();
    /* Slide window at index 2 (lookbehind=2, lookahead=2 -> 5 items, cache max=4 triggers LRU eviction) */
    freeimg_prefetch_set_window(pf, ptrs, 10, 2, 2, 2);
    freeimg_prefetch_wait_idle(pf);

    /* Pin slide 2 while sliding further ahead to verify safe ref-counted eviction */
    pinned = freeimg_prefetch_get_or_load(pf, paths[2]);
    test_check(pinned != NULL && freeimg_get_width(pinned) == 128,
               "Prefetched slide 2 cached & auto-scaled to 128px");

    /* Jump slider to index 7 */
    freeimg_prefetch_set_window(pf, ptrs, 10, 7, 1, 2);
    freeimg_prefetch_wait_idle(pf);
    dt_ms = now_ms() - t0;

    cur = freeimg_prefetch_get_or_load(pf, paths[7]);
    test_check(cur != NULL && freeimg_get_width(cur) == 128, "Slider jump to index 7 cache hit");
    if (cur) freeimg_cache_release(cache, cur);
    if (pinned) freeimg_cache_release(cache, pinned);

    freeimg_cache_get_stats(cache, &cstats);
    freeimg_prefetch_get_stats(pf, &pstats);
    test_check(cstats.entry_count <= 4 && cstats.evictions > 0 && cstats.hits >= 2 && pstats.completed >= 5,
               "LRU eviction limit enforced & prefetch stats verified");
    printf("  [BENCH] 10-slide prefetch & thumbnail pipeline: %.2f ms (hits=%lu, evictions=%lu, completed=%lu)\n",
           dt_ms, (unsigned long)cstats.hits, (unsigned long)cstats.evictions, (unsigned long)pstats.completed);

    freeimg_prefetch_destroy(pf);
    freeimg_cache_destroy(cache);

    for (i = 0; i < 10; i++) {
        remove(paths[i]);
    }
}

/* =========================================================================
 * Main Entry Point
 * ========================================================================= */

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("===================================================================\n");
    printf("  %s %s — Strict ANSI C89 Test & Benchmark Suite\n",
           freeimg_get_name(), freeimg_get_version());
    printf("  %s\n", freeimg_get_copyright_message());
    printf("===================================================================\n");

    init_alloc_lock();
    freeimg_alloc_set_hooks(tracked_malloc, tracked_calloc, tracked_realloc, tracked_free);
    freeimg_log_set_callback(test_log_cb, &g_log_count);
    freeimg_log_set_level(FREEIMG_LOG_WARNING);
    freeimg_init(0);

    test_exif_gps_roundtrip();
    test_codecs_and_exr();
    test_io_and_unicode();
    test_processing_pipeline();
    test_manipulation_groups();
    test_lru_cache_and_slider_prefetch();

    /* Symmetric zero-leak shutdown check */
    freeimg_shutdown();
    freeimg_log_set_callback(NULL, NULL);

    printf("\n--- [6] Custom Allocator Zero-Leak Verification ---\n");
    printf("  Total allocs: %ld, Total frees: %ld, Live remaining: %ld (logged warnings: %d)\n",
           g_total_allocs, g_total_frees, g_live_allocs, g_log_count);
    test_check(g_total_allocs > 100 && g_live_allocs == 0,
               "Zero memory leaks across entire library & all codecs (live == 0)");

    freeimg_alloc_reset();
    destroy_alloc_lock();

    printf("\n===================================================================\n");
    printf("  SUMMARY: %d PASSED, %d FAILED\n", g_pass, g_fail);
    printf("===================================================================\n");
    return (g_fail == 0) ? 0 : 1;
}
