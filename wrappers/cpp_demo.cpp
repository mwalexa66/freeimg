/******************************************************************************
 * MIT License
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 ******************************************************************************/

/**
 * @file cpp_demo.cpp
 * @brief Live C++11 RAII wrapper verification demo for @c freeimgcpp.h.
 */

#include "freeimgcpp.h"
#include <cmath>
#include <cstdio>
#include <iostream>
#include <vector>

static int g_pass = 0;
static int g_fail = 0;

static void check(bool cond, const char *msg) {
    if (cond) {
        g_pass++;
        std::cout << "  [PASS] " << msg << "\n";
    } else {
        g_fail++;
        std::cout << "  [FAIL] " << msg << "\n";
    }
}

int main() {
    freeimg::LibraryGuard guard;

    std::cout << "=== freeimg C++11 RAII Wrapper Demo (" << freeimg::Library::name()
              << " " << freeimg::Library::version() << ") ===\n";

    check(freeimg::Plugins::count() >= 38, "38+ plugins available via C++ wrapper");

    /* Create 64x48 gradient bitmap via RAII */
    auto img = freeimg::Bitmap::allocate(64, 48, 24);
    check(static_cast<bool>(img) && img.width() == 64 && img.height() == 48, "RAII Bitmap::allocate");
    for (unsigned y = 0; y < img.height(); ++y) {
        fi_u8 *row = img.scanline(static_cast<int>(y));
        for (unsigned x = 0; x < img.width(); ++x) {
            row[x * 3 + FREEIMG_RGBA_RED]   = static_cast<fi_u8>(x * 4);
            row[x * 3 + FREEIMG_RGBA_GREEN] = static_cast<fi_u8>(y * 5);
            row[x * 3 + FREEIMG_RGBA_BLUE]  = 160;
        }
    }

    /* GPS geotagging round-trip via WebP memory stream */
    check(img.gps_set_coords(13.756331, 100.501765, 14.5, true), "Bitmap::gps_set_coords");
    {
        auto mem = freeimg::Memory::open();
        check(img.save_to_memory(FREEIMG_FIF_WEBP, mem, 85), "Save WebP + EXIF GPS to Memory");
        mem.seek(0, SEEK_SET);
        auto loaded = freeimg::Bitmap::load_from_memory(FREEIMG_FIF_WEBP, mem);
        double lat = 0, lon = 0, alt = 0;
        bool has_alt = false;
        check(loaded && loaded.gps_get_coords(lat, lon, alt, has_alt) &&
              std::fabs(lat - 13.756331) < 1e-4 && std::fabs(lon - 100.501765) < 1e-4,
              "Reload WebP + verify GPS coords");
    }

    /* AVIF lossless round-trip via dav1d */
    {
        auto avif_mem = freeimg::Memory::open();
        check(img.save_to_memory(FREEIMG_FIF_AVIF, avif_mem, FREEIMG_AVIF_LOSSLESS), "Save AVIF lossless to Memory");
        avif_mem.seek(0, SEEK_SET);
        auto avif_in = freeimg::Bitmap::load_from_memory(FREEIMG_FIF_AVIF, avif_mem);
        check(avif_in && avif_in.width() == 64 && avif_in.height() == 48, "Reload AVIF lossless via dav1d");
    }

    /* Rescale, rotate, quantize & OpenEXR round-trip */
    auto scaled = img.rescale(128, 96, FREEIMG_FILTER_LANCZOS3);
    check(scaled && scaled.width() == 128 && scaled.height() == 96, "Bitmap::rescale Lanczos3");

    auto q8 = scaled.quantize(FREEIMG_QUANT_WU);
    check(q8 && q8.bpp() == 8, "Bitmap::quantize Wu");

    auto rgbf = img.to_rgbf();
    {
        auto exr_mem = freeimg::Memory::open();
        check(rgbf && rgbf.save_to_memory(FREEIMG_FIF_EXR, exr_mem, FREEIMG_EXR_ZIP),
              "Bitmap::to_rgbf + OpenEXR ZIP save");
        exr_mem.seek(0, SEEK_SET);
        auto exr_in = freeimg::Bitmap::load_from_memory(FREEIMG_FIF_EXR, exr_mem);
        check(exr_in && exr_in.width() == 64, "OpenEXR ZIP reload");
    }

    /* Unicode save + LRU cache + SliderPrefetcher with RAII Lease */
    const char *p0 = "cpp_demo_0.png";
    const char *p1 = "cpp_demo_1.png";
    check(scaled.save(FREEIMG_FIF_PNG, p0), "Save PNG slide 0");
    check(scaled.save(FREEIMG_FIF_PNG, p1), "Save PNG slide 1");
    {
        auto cache = freeimg::ImageCache::create(8, 4 * 1024 * 1024);
        auto pf = freeimg::SliderPrefetcher::create(&cache, 64);
        std::vector<const char *> files = { p0, p1 };
        pf.set_window(files, 0, 0, 1);
        pf.wait_idle();
        auto lease = pf.get_or_load(p1);
        check(static_cast<bool>(lease) && lease.width() == 64, "SliderPrefetcher RAII Lease hit");
    }
    std::remove(p0);
    std::remove(p1);

    /* Half-float & X11 color lookup */
    fi_u16 h = freeimg::HalfFloat::from_float(1.5f);
    check(std::fabs(freeimg::HalfFloat::to_float(h) - 1.5f) < 1e-3f, "HalfFloat round-trip");
    fi_u8 r = 0, g = 0, b = 0;
    check(freeimg::ColorLookup::svg("cornflowerblue", r, g, b) && r == 100 && g == 149 && b == 237,
          "ColorLookup::svg cornflowerblue");

    /* Extended manipulation toolkit (filters, color grading, metrics, pHash, drawing) */
    {
        auto blur = img.blur_gaussian(1.2);
        auto edges = img.edge_detect(FREEIMG_EDGE_CANNY);
        auto grad = img.morph(FREEIMG_MORPH_GRADIENT, 1);
        auto otsu = img.threshold_otsu();
        freeimg_rgbquad col = { 240, 120, 40, 255 };
        bool draw_ok = blur && blur.draw_circle(32, 24, 10, col, 1, true, true) && blur.sepia(0.5);
        fi_u64 ph = img.perceptual_hash(FREEIMG_PHASH_PHASH);
        check(blur && edges && grad && otsu && draw_ok &&
              img.compare_psnr(img) >= 999.0 && img.compare_ssim(img) > 0.999 &&
              freeimg::Bitmap::phash_distance(ph, ph) == 0,
              "Extended manipulation suite (Gaussian/Canny/Morph/Otsu/Sepia/Draw/PSNR/SSIM/pHash)");
    }

    std::cout << "C++ Demo Summary: " << g_pass << " PASSED, " << g_fail << " FAILED\n";
    return (g_fail == 0) ? 0 : 1;
}
