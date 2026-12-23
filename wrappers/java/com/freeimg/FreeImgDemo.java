package com.freeimg;

import java.nio.file.Files;
import java.nio.file.Path;

public final class FreeImgDemo {

    private static int pass = 0;
    private static int fail = 0;

    private static void check(boolean cond, String msg) {
        if (cond) {
            pass++;
            System.out.println("  [PASS] " + msg);
        } else {
            fail++;
            System.out.println("  [FAIL] " + msg);
        }
    }

    public static void main(String[] args) throws Exception {
        try (FreeImg fi = new FreeImg()) {
            System.out.println("=== freeimg Java 22+ FFM Wrapper Demo (" + fi.getName() + " " + fi.getVersion() + ") ===");
            check(fi.getFormatCount() >= 38, "38+ image formats registered (" + fi.getFormatCount() + ")");

            try (FreeImg.Bitmap img = fi.allocate(64, 48, 24)) {
                img.fillGradientRgb24();
                check(img.width() == 64 && img.height() == 48 && img.bpp() == 24, "Allocate & fill 64x48x24 bitmap");

                // EXIF 2.32 GPS round-trip in TIFF GPSIFD
                check(img.setGpsCoords(13.756331, 100.501765, 14.5), "Attach EXIF 2.32 GPS coordinates");
                try (FreeImg.MemoryStream mem = fi.openMemory()) {
                    check(img.saveToMemory(FreeImg.FIF_TIFF, mem, FreeImg.TIFF_DEFLATE), "Save TIFF Deflate + GPS to memory");
                    mem.seekStart();
                    try (FreeImg.Bitmap loaded = fi.loadFromMemory(FreeImg.FIF_TIFF, mem, 0)) {
                        FreeImg.GpsCoords c = (loaded != null) ? loaded.getGpsCoords() : null;
                        check(c != null &&
                              Math.abs(c.latitude() - 13.756331) < 1e-4 &&
                              Math.abs(c.longitude() - 100.501765) < 1e-4 &&
                              c.altitude() != null && Math.abs(c.altitude() - 14.5) < 0.1,
                              "Reload TIFF + verify GPS coords: " + c);
                    }
                }

                // AVIF lossless round-trip via dav1d + PSNR/SSIM/pHash + filters/drawing
                try (FreeImg.MemoryStream avifMem = fi.openMemory()) {
                    check(img.saveToMemory(FreeImg.FIF_AVIF, avifMem, FreeImg.AVIF_LOSSLESS),
                          "Save AVIF lossless to memory");
                    avifMem.seekStart();
                    try (FreeImg.Bitmap avifIn = fi.loadFromMemory(FreeImg.FIF_AVIF, avifMem, 0)) {
                        long h1 = img.perceptualHash(FreeImg.PHASH_PHASH);
                        long h2 = (avifIn != null) ? avifIn.perceptualHash(FreeImg.PHASH_PHASH) : 0L;
                        check(avifIn != null && avifIn.width() == 64 && avifIn.height() == 48 &&
                              img.comparePsnr(avifIn) >= 999.0 && img.compareSsim(avifIn) > 0.999 &&
                              fi.phashDistance(h1, h2) == 0,
                              "Reload AVIF lossless via dav1d + PSNR/SSIM/pHash");
                    }
                }
                try (FreeImg.Bitmap blur = img.blurGaussian(1.2);
                     FreeImg.Bitmap edges = img.edgeDetect(FreeImg.EDGE_CANNY);
                     FreeImg.Bitmap grad = img.morph(FreeImg.MORPH_GRADIENT, 1);
                     FreeImg.Bitmap otsu = img.thresholdOtsu()) {
                    check(blur != null && edges != null && grad != null && otsu != null &&
                          blur.drawCircle(32, 24, 10, 240, 120, 40, 255, 1, true, true) &&
                          blur.clahe(2.5, 16) && blur.sepia(0.6),
                          "Extended manipulation suite (Gaussian/Canny/Morph/Otsu/Draw/CLAHE/Sepia)");
                }

                // Parallel rescale + native OpenEXR 2.0 ZIP round-trip
                try (FreeImg.Bitmap scaled = img.rescale(128, 96, FreeImg.FILTER_LANCZOS3)) {
                    check(scaled != null && scaled.width() == 128 && scaled.height() == 96, "Parallel Lanczos3 rescale");

                    String p0 = "java_slide_0_caf\u00E9.png";
                    String p1 = "java_slide_1_\u0E44\u0E17\u0E22.png";
                    check(scaled.save(FreeImg.FIF_PNG, p0, 0), "Save Unicode PNG slide 0");
                    check(scaled.save(FreeImg.FIF_PNG, p1, 0), "Save Unicode PNG slide 1");

                    try (FreeImg.ImageCache cache = fi.createCache(8, 4L * 1024 * 1024);
                         FreeImg.SliderPrefetcher pf = fi.createPrefetcher(cache, 64, 0)) {
                        pf.setWindow(new String[] { p0, p1 }, 0, 0, 1);
                        pf.waitIdle();
                        int w = pf.getOrLoadWidth(p1);
                        FreeImg.CacheStats cs = cache.stats();
                        FreeImg.PrefetchStats ps = pf.stats();
                        check(w == 64 && cs.hits() >= 1 && ps.completed() >= 2,
                              "Unicode SliderPrefetcher hit + 64px scale (hits=" + cs.hits() + ", completed=" + ps.completed() + ")");
                    }
                    Files.deleteIfExists(Path.of(p0));
                    Files.deleteIfExists(Path.of(p1));
                }

                try (FreeImg.Bitmap rgbf = img.toRgbf();
                     FreeImg.MemoryStream exrMem = fi.openMemory()) {
                    check(rgbf != null && rgbf.saveToMemory(FreeImg.FIF_EXR, exrMem, FreeImg.EXR_ZIP),
                          "Native OpenEXR 2.0 ZIP encode");
                    exrMem.seekStart();
                    try (FreeImg.Bitmap exrIn = fi.loadFromMemory(FreeImg.FIF_EXR, exrMem, 0)) {
                        check(exrIn != null && exrIn.width() == 64, "Native OpenEXR 2.0 ZIP decode");
                    }
                }
            }

            // Half-float & SVG color lookup
            short h = fi.floatToHalf(2.75f);
            check(Math.abs(fi.halfToFloat(h) - 2.75f) < 1e-3f, "IEEE-754 half-float round-trip");
            int[] rgb = fi.lookupSvgColor("cornflowerblue");
            check(rgb != null && rgb[0] == 100 && rgb[1] == 149 && rgb[2] == 237, "SVG color lookup (cornflowerblue)");
        }

        System.out.println("Java FFM Demo Summary: " + pass + " PASSED, " + fail + " FAILED");
        if (fail != 0) System.exit(1);
    }
}
