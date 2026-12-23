/*
 * MIT License
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 *
 * Zero-dependency Java 22+ Foreign Function & Memory (FFM) wrapper for freeimg.
 * Directly loads freeimg.dll (Windows) or libfreeimg.so / libfreeimg.dylib (POSIX)
 * without JNI glue or third-party JARs.
 */
package com.freeimg;

import java.lang.foreign.*;
import java.lang.invoke.MethodHandle;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;

public final class FreeImg implements AutoCloseable {

    // Image format constants
    public static final int FIF_UNKNOWN = -1;
    public static final int FIF_BMP     = 0;
    public static final int FIF_ICO     = 1;
    public static final int FIF_JPEG    = 2;
    public static final int FIF_PNG     = 13;
    public static final int FIF_TARGA   = 17;
    public static final int FIF_TIFF    = 18;
    public static final int FIF_GIF     = 25;
    public static final int FIF_HDR     = 26;
    public static final int FIF_EXR     = 29;
    public static final int FIF_J2K     = 30;
    public static final int FIF_JP2     = 31;
    public static final int FIF_PFM     = 32;
    public static final int FIF_RAW     = 34;
    public static final int FIF_WEBP    = 35;
    public static final int FIF_JXR     = 36;
    public static final int FIF_AVIF    = 37;

    // Rescale filters, quantizers, EXR/TIFF flags
    public static final int FILTER_BOX        = 0;
    public static final int FILTER_BICUBIC    = 1;
    public static final int FILTER_BILINEAR   = 2;
    public static final int FILTER_BSPLINE    = 3;
    public static final int FILTER_CATMULLROM = 4;
    public static final int FILTER_LANCZOS3   = 5;

    public static final int QUANT_WU          = 0;
    public static final int QUANT_NN          = 1;
    public static final int QUANT_LFP         = 2;

    public static final int EXR_FLOAT         = 0x0001;
    public static final int EXR_NONE          = 0x0002;
    public static final int EXR_ZIP           = 0x0004;
    public static final int EXR_PIZ           = 0x0008;
    public static final int EXR_PXR24         = 0x0010;
    public static final int EXR_B44           = 0x0020;
    public static final int TIFF_DEFLATE      = 0x0200;
    public static final int WEBP_LOSSLESS     = 0x0100;
    public static final int AVIF_DEFAULT      = 0;
    public static final int AVIF_LOSSLESS     = 0x0100;
    public static final int AVIF_SUBSAMPLE_420= 0x0200;
    public static final int AVIF_SUBSAMPLE_444= 0x0400;
    public static final int SEEK_SET          = 0;

    // Blend modes, edge methods, morphological ops, perceptual hash algos
    public static final int BLEND_NORMAL     = 0;
    public static final int BLEND_MULTIPLY   = 1;
    public static final int BLEND_SCREEN     = 2;
    public static final int BLEND_OVERLAY    = 3;
    public static final int BLEND_DARKEN     = 4;
    public static final int BLEND_LIGHTEN    = 5;
    public static final int BLEND_ADD        = 6;
    public static final int BLEND_DIFFERENCE = 7;
    public static final int BLEND_SOFT_LIGHT = 8;

    public static final int EDGE_SOBEL     = 0;
    public static final int EDGE_SCHARR    = 1;
    public static final int EDGE_LAPLACIAN = 2;
    public static final int EDGE_CANNY     = 3;

    public static final int MORPH_ERODE    = 0;
    public static final int MORPH_DILATE   = 1;
    public static final int MORPH_OPEN     = 2;
    public static final int MORPH_CLOSE    = 3;
    public static final int MORPH_GRADIENT = 4;

    public static final int PHASH_AHASH = 0;
    public static final int PHASH_DHASH = 1;
    public static final int PHASH_PHASH = 2;

    public record GpsCoords(double latitude, double longitude, Double altitude) {}
    public record CacheStats(long entryCount, long maxEntries, long bytesUsed, long maxBytes,
                             long hits, long misses, long evictions) {}
    public record PrefetchStats(long submitted, long completed, long skippedCached,
                                long cancelled, long failed, long inFlight) {}

    private static final boolean IS_WINDOWS =
        System.getProperty("os.name", "").toLowerCase().contains("win");
    private static final ValueLayout C_LONG =
        IS_WINDOWS ? ValueLayout.JAVA_INT : ValueLayout.JAVA_LONG;

    private final Arena libArena;
    private final SymbolLookup lookup;
    private final Linker linker;

    private final MethodHandle fnInit;
    private final MethodHandle fnShutdown;
    private final MethodHandle fnGetName;
    private final MethodHandle fnGetVersion;
    private final MethodHandle fnGetFifCount;

    private final MethodHandle fnAllocate;
    private final MethodHandle fnUnload;
    private final MethodHandle fnGetWidth;
    private final MethodHandle fnGetHeight;
    private final MethodHandle fnGetBpp;
    private final MethodHandle fnGetPitch;
    private final MethodHandle fnGetScanline;

    private final MethodHandle fnOpenMemory;
    private final MethodHandle fnCloseMemory;
    private final MethodHandle fnSeekMemory;

    private final MethodHandle fnLoadAutoW;
    private final MethodHandle fnLoadFromMemory;
    private final MethodHandle fnSaveW;
    private final MethodHandle fnSaveToMemory;

    private final MethodHandle fnRescale;
    private final MethodHandle fnQuantize;
    private final MethodHandle fnToRgbf;

    private final MethodHandle fnApplyExifOrient;
    private final MethodHandle fnUnpremultiplyAlpha;
    private final MethodHandle fnAutoCrop;
    private final MethodHandle fnBlend;
    private final MethodHandle fnBlurGaussian;
    private final MethodHandle fnUnsharpMask;
    private final MethodHandle fnEdgeDetect;
    private final MethodHandle fnAdjustHsl;
    private final MethodHandle fnSepia;
    private final MethodHandle fnClahe;
    private final MethodHandle fnMorph;
    private final MethodHandle fnThresholdOtsu;
    private final MethodHandle fnThresholdAdaptive;
    private final MethodHandle fnComparePsnr;
    private final MethodHandle fnCompareSsim;
    private final MethodHandle fnPerceptualHash;
    private final MethodHandle fnPhashDistance;
    private final MethodHandle fnDrawLine;
    private final MethodHandle fnDrawRect;
    private final MethodHandle fnDrawCircle;
    private final MethodHandle fnFloodFill;

    private final MethodHandle fnGpsSetCoords;
    private final MethodHandle fnGpsGetCoords;
    private final MethodHandle fnHalfToFloat;
    private final MethodHandle fnFloatToHalf;
    private final MethodHandle fnLookupSvgColor;

    private final MethodHandle fnCacheCreate;
    private final MethodHandle fnCacheDestroy;
    private final MethodHandle fnCacheRelease;
    private final MethodHandle fnCacheGetStats;

    private final MethodHandle fnPrefetchCreate;
    private final MethodHandle fnPrefetchDestroy;
    private final MethodHandle fnPrefetchGetCache;
    private final MethodHandle fnPrefetchSetWindowW;
    private final MethodHandle fnPrefetchGetOrLoadW;
    private final MethodHandle fnPrefetchWaitIdle;
    private final MethodHandle fnPrefetchGetStats;

    public FreeImg() {
        this(resolveLibraryPath());
    }

    public FreeImg(Path libraryPath) {
        this.libArena = Arena.ofShared();
        this.linker = Linker.nativeLinker();
        this.lookup = SymbolLookup.libraryLookup(libraryPath, libArena);

        fnInit        = downcall("freeimg_init", FunctionDescriptor.ofVoid(ValueLayout.JAVA_INT));
        fnShutdown    = downcall("freeimg_shutdown", FunctionDescriptor.ofVoid());
        fnGetName     = downcall("freeimg_get_name", FunctionDescriptor.of(ValueLayout.ADDRESS));
        fnGetVersion  = downcall("freeimg_get_version", FunctionDescriptor.of(ValueLayout.ADDRESS));
        fnGetFifCount = downcall("freeimg_get_fif_count", FunctionDescriptor.of(ValueLayout.JAVA_INT));

        fnAllocate    = downcall("freeimg_allocate", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT,
            ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT));
        fnUnload      = downcall("freeimg_unload", FunctionDescriptor.ofVoid(ValueLayout.ADDRESS));
        fnGetWidth    = downcall("freeimg_get_width", FunctionDescriptor.of(ValueLayout.JAVA_INT, ValueLayout.ADDRESS));
        fnGetHeight   = downcall("freeimg_get_height", FunctionDescriptor.of(ValueLayout.JAVA_INT, ValueLayout.ADDRESS));
        fnGetBpp      = downcall("freeimg_get_bpp", FunctionDescriptor.of(ValueLayout.JAVA_INT, ValueLayout.ADDRESS));
        fnGetPitch    = downcall("freeimg_get_pitch", FunctionDescriptor.of(ValueLayout.JAVA_INT, ValueLayout.ADDRESS));
        fnGetScanline = downcall("freeimg_get_scanline", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.ADDRESS, ValueLayout.JAVA_INT));

        fnOpenMemory  = downcall("freeimg_open_memory", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.ADDRESS, ValueLayout.JAVA_INT));
        fnCloseMemory = downcall("freeimg_close_memory", FunctionDescriptor.ofVoid(ValueLayout.ADDRESS));
        fnSeekMemory  = downcall("freeimg_seek_memory", FunctionDescriptor.of(ValueLayout.JAVA_INT,
            ValueLayout.ADDRESS, C_LONG, ValueLayout.JAVA_INT));

        fnLoadAutoW      = downcall("freeimg_load_auto_w", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.ADDRESS, ValueLayout.JAVA_INT));
        fnLoadFromMemory = downcall("freeimg_load_from_memory", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.JAVA_INT, ValueLayout.ADDRESS, ValueLayout.JAVA_INT));
        fnSaveW          = downcall("freeimg_save_w", FunctionDescriptor.of(ValueLayout.JAVA_INT,
            ValueLayout.JAVA_INT, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_INT));
        fnSaveToMemory   = downcall("freeimg_save_to_memory", FunctionDescriptor.of(ValueLayout.JAVA_INT,
            ValueLayout.JAVA_INT, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_INT));

        fnRescale   = downcall("freeimg_rescale", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT));
        fnQuantize  = downcall("freeimg_color_quantize", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.ADDRESS, ValueLayout.JAVA_INT));
        fnToRgbf    = downcall("freeimg_convert_to_rgbf", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.ADDRESS));

        fnApplyExifOrient    = downcall("freeimg_apply_exif_orientation", FunctionDescriptor.of(ValueLayout.ADDRESS, ValueLayout.ADDRESS));
        fnUnpremultiplyAlpha = downcall("freeimg_unpremultiply_alpha", FunctionDescriptor.of(ValueLayout.JAVA_INT, ValueLayout.ADDRESS));
        fnAutoCrop           = downcall("freeimg_auto_crop", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_INT));
        fnBlend              = downcall("freeimg_blend", FunctionDescriptor.of(ValueLayout.JAVA_INT,
            ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT,
            ValueLayout.JAVA_INT, ValueLayout.JAVA_DOUBLE));
        fnBlurGaussian       = downcall("freeimg_blur_gaussian", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.ADDRESS, ValueLayout.JAVA_DOUBLE));
        fnUnsharpMask        = downcall("freeimg_unsharp_mask", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.ADDRESS, ValueLayout.JAVA_DOUBLE, ValueLayout.JAVA_DOUBLE, ValueLayout.JAVA_INT));
        fnEdgeDetect         = downcall("freeimg_edge_detect", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.ADDRESS, ValueLayout.JAVA_INT));
        fnAdjustHsl          = downcall("freeimg_adjust_hsl", FunctionDescriptor.of(ValueLayout.JAVA_INT,
            ValueLayout.ADDRESS, ValueLayout.JAVA_DOUBLE, ValueLayout.JAVA_DOUBLE, ValueLayout.JAVA_DOUBLE));
        fnSepia              = downcall("freeimg_sepia", FunctionDescriptor.of(ValueLayout.JAVA_INT,
            ValueLayout.ADDRESS, ValueLayout.JAVA_DOUBLE));
        fnClahe              = downcall("freeimg_clahe", FunctionDescriptor.of(ValueLayout.JAVA_INT,
            ValueLayout.ADDRESS, ValueLayout.JAVA_DOUBLE, ValueLayout.JAVA_INT));
        fnMorph              = downcall("freeimg_morph", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT));
        fnThresholdOtsu      = downcall("freeimg_threshold_otsu", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.ADDRESS, ValueLayout.ADDRESS));
        fnThresholdAdaptive  = downcall("freeimg_threshold_adaptive", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_DOUBLE));
        fnComparePsnr        = downcall("freeimg_compare_psnr", FunctionDescriptor.of(ValueLayout.JAVA_DOUBLE,
            ValueLayout.ADDRESS, ValueLayout.ADDRESS));
        fnCompareSsim        = downcall("freeimg_compare_ssim", FunctionDescriptor.of(ValueLayout.JAVA_DOUBLE,
            ValueLayout.ADDRESS, ValueLayout.ADDRESS));
        fnPerceptualHash     = downcall("freeimg_perceptual_hash", FunctionDescriptor.of(ValueLayout.JAVA_LONG,
            ValueLayout.ADDRESS, ValueLayout.JAVA_INT));
        fnPhashDistance      = downcall("freeimg_phash_distance", FunctionDescriptor.of(ValueLayout.JAVA_INT,
            ValueLayout.JAVA_LONG, ValueLayout.JAVA_LONG));
        fnDrawLine           = downcall("freeimg_draw_line", FunctionDescriptor.of(ValueLayout.JAVA_INT,
            ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT,
            ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT));
        fnDrawRect           = downcall("freeimg_draw_rect", FunctionDescriptor.of(ValueLayout.JAVA_INT,
            ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT,
            ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT));
        fnDrawCircle         = downcall("freeimg_draw_circle", FunctionDescriptor.of(ValueLayout.JAVA_INT,
            ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT,
            ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT));
        fnFloodFill          = downcall("freeimg_flood_fill", FunctionDescriptor.of(ValueLayout.JAVA_INT,
            ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT,
            ValueLayout.ADDRESS, ValueLayout.JAVA_INT));

        fnGpsSetCoords   = downcall("freeimg_gps_set_coords", FunctionDescriptor.of(ValueLayout.JAVA_INT,
            ValueLayout.ADDRESS, ValueLayout.JAVA_DOUBLE, ValueLayout.JAVA_DOUBLE,
            ValueLayout.JAVA_DOUBLE, ValueLayout.JAVA_INT));
        fnGpsGetCoords   = downcall("freeimg_gps_get_coords", FunctionDescriptor.of(ValueLayout.JAVA_INT,
            ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS,
            ValueLayout.ADDRESS, ValueLayout.ADDRESS));
        fnHalfToFloat    = downcall("freeimg_half_to_float", FunctionDescriptor.of(ValueLayout.JAVA_FLOAT, ValueLayout.JAVA_SHORT));
        fnFloatToHalf    = downcall("freeimg_float_to_half", FunctionDescriptor.of(ValueLayout.JAVA_SHORT, ValueLayout.JAVA_FLOAT));
        fnLookupSvgColor = downcall("freeimg_lookup_svg_color", FunctionDescriptor.of(ValueLayout.JAVA_INT,
            ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS));

        fnCacheCreate   = downcall("freeimg_cache_create", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.JAVA_LONG, ValueLayout.JAVA_LONG));
        fnCacheDestroy  = downcall("freeimg_cache_destroy", FunctionDescriptor.ofVoid(ValueLayout.ADDRESS));
        fnCacheRelease  = downcall("freeimg_cache_release", FunctionDescriptor.ofVoid(ValueLayout.ADDRESS, ValueLayout.ADDRESS));
        fnCacheGetStats = downcall("freeimg_cache_get_stats", FunctionDescriptor.ofVoid(ValueLayout.ADDRESS, ValueLayout.ADDRESS));

        fnPrefetchCreate     = downcall("freeimg_prefetch_create", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT));
        fnPrefetchDestroy    = downcall("freeimg_prefetch_destroy", FunctionDescriptor.ofVoid(ValueLayout.ADDRESS));
        fnPrefetchGetCache   = downcall("freeimg_prefetch_get_cache", FunctionDescriptor.of(ValueLayout.ADDRESS, ValueLayout.ADDRESS));
        fnPrefetchSetWindowW = downcall("freeimg_prefetch_set_window_w", FunctionDescriptor.of(ValueLayout.JAVA_INT,
            ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_LONG,
            ValueLayout.JAVA_LONG, ValueLayout.JAVA_LONG, ValueLayout.JAVA_LONG));
        fnPrefetchGetOrLoadW = downcall("freeimg_prefetch_get_or_load_w", FunctionDescriptor.of(ValueLayout.ADDRESS,
            ValueLayout.ADDRESS, ValueLayout.ADDRESS));
        fnPrefetchWaitIdle   = downcall("freeimg_prefetch_wait_idle", FunctionDescriptor.ofVoid(ValueLayout.ADDRESS));
        fnPrefetchGetStats   = downcall("freeimg_prefetch_get_stats", FunctionDescriptor.ofVoid(ValueLayout.ADDRESS, ValueLayout.ADDRESS));

        try {
            fnInit.invokeExact(0);
        } catch (Throwable t) {
            throw new RuntimeException(t);
        }
    }

    private MethodHandle downcall(String name, FunctionDescriptor desc) {
        MemorySegment sym = lookup.find(name)
            .orElseThrow(() -> new UnsatisfiedLinkError("Symbol not found in freeimg: " + name));
        return linker.downcallHandle(sym, desc);
    }

    private static Path resolveLibraryPath() {
        String env = System.getenv("FREEIMG_LIB_PATH");
        if (env != null && !env.isBlank()) {
            return Path.of(env).toAbsolutePath();
        }
        String libName = IS_WINDOWS ? "freeimg.dll"
            : (System.getProperty("os.name", "").toLowerCase().contains("mac")
               ? "libfreeimg.dylib" : "libfreeimg.so");
        Path[] candidates = new Path[] {
            Path.of("../../lib", libName),
            Path.of("../../msvc/bin/x64/Release", libName),
            Path.of("lib", libName),
            Path.of(libName)
        };
        for (Path p : candidates) {
            if (Files.exists(p)) return p.toAbsolutePath();
        }
        return Path.of(libName).toAbsolutePath();
    }

    private static MemorySegment toWide(Arena arena, String s) {
        if (IS_WINDOWS) {
            char[] chars = s.toCharArray();
            MemorySegment seg = arena.allocate(ValueLayout.JAVA_CHAR, chars.length + 1L);
            for (int i = 0; i < chars.length; i++) {
                seg.setAtIndex(ValueLayout.JAVA_CHAR, i, chars[i]);
            }
            seg.setAtIndex(ValueLayout.JAVA_CHAR, chars.length, '\0');
            return seg;
        } else {
            int[] cps = s.codePoints().toArray();
            MemorySegment seg = arena.allocate(ValueLayout.JAVA_INT, cps.length + 1L);
            for (int i = 0; i < cps.length; i++) {
                seg.setAtIndex(ValueLayout.JAVA_INT, i, cps[i]);
            }
            seg.setAtIndex(ValueLayout.JAVA_INT, cps.length, 0);
            return seg;
        }
    }

    private static String readCString(MemorySegment ptr) {
        if (ptr == null || ptr.equals(MemorySegment.NULL)) return "";
        return ptr.reinterpret(4096).getString(0, StandardCharsets.UTF_8);
    }

    public String getName() {
        try { return readCString((MemorySegment) fnGetName.invokeExact()); }
        catch (Throwable t) { throw new RuntimeException(t); }
    }

    public String getVersion() {
        try { return readCString((MemorySegment) fnGetVersion.invokeExact()); }
        catch (Throwable t) { throw new RuntimeException(t); }
    }

    public int getFormatCount() {
        try { return (int) fnGetFifCount.invokeExact(); }
        catch (Throwable t) { throw new RuntimeException(t); }
    }

    public float halfToFloat(short h) {
        try { return (float) fnHalfToFloat.invokeExact(h); }
        catch (Throwable t) { throw new RuntimeException(t); }
    }

    public short floatToHalf(float f) {
        try { return (short) fnFloatToHalf.invokeExact(f); }
        catch (Throwable t) { throw new RuntimeException(t); }
    }

    public int[] lookupSvgColor(String name) {
        try (Arena a = Arena.ofConfined()) {
            MemorySegment cname = a.allocateFrom(name, StandardCharsets.UTF_8);
            MemorySegment r = a.allocate(ValueLayout.JAVA_BYTE);
            MemorySegment g = a.allocate(ValueLayout.JAVA_BYTE);
            MemorySegment b = a.allocate(ValueLayout.JAVA_BYTE);
            int ok = (int) fnLookupSvgColor.invokeExact(cname, r, g, b);
            if (ok == 0) return null;
            return new int[] {
                Byte.toUnsignedInt(r.get(ValueLayout.JAVA_BYTE, 0)),
                Byte.toUnsignedInt(g.get(ValueLayout.JAVA_BYTE, 0)),
                Byte.toUnsignedInt(b.get(ValueLayout.JAVA_BYTE, 0))
            };
        } catch (Throwable t) { throw new RuntimeException(t); }
    }

    public MemoryStream openMemory() {
        try {
            MemorySegment raw = (MemorySegment) fnOpenMemory.invokeExact(MemorySegment.NULL, 0);
            if (raw.equals(MemorySegment.NULL)) throw new OutOfMemoryError("freeimg_open_memory");
            return new MemoryStream(raw);
        } catch (Throwable t) { throw new RuntimeException(t); }
    }

    public int phashDistance(long a, long b) {
        try { return (int) fnPhashDistance.invokeExact(a, b); }
        catch (Throwable t) { throw new RuntimeException(t); }
    }

    public Bitmap allocate(int w, int h, int bpp) {
        try {
            MemorySegment raw = (MemorySegment) fnAllocate.invokeExact(w, h, bpp, 0, 0, 0);
            if (raw.equals(MemorySegment.NULL)) throw new OutOfMemoryError("freeimg_allocate");
            return new Bitmap(raw, true);
        } catch (Throwable t) { throw new RuntimeException(t); }
    }

    public Bitmap loadAuto(String path, int flags) {
        try (Arena a = Arena.ofConfined()) {
            MemorySegment raw = (MemorySegment) fnLoadAutoW.invokeExact(toWide(a, path), flags);
            return raw.equals(MemorySegment.NULL) ? null : new Bitmap(raw, true);
        } catch (Throwable t) { throw new RuntimeException(t); }
    }

    public Bitmap loadFromMemory(int fif, MemoryStream mem, int flags) {
        try {
            MemorySegment raw = (MemorySegment) fnLoadFromMemory.invokeExact(fif, mem.raw, flags);
            return raw.equals(MemorySegment.NULL) ? null : new Bitmap(raw, true);
        } catch (Throwable t) { throw new RuntimeException(t); }
    }

    public ImageCache createCache(long maxEntries, long maxBytes) {
        try {
            MemorySegment raw = (MemorySegment) fnCacheCreate.invokeExact(maxEntries, maxBytes);
            if (raw.equals(MemorySegment.NULL)) throw new OutOfMemoryError("freeimg_cache_create");
            return new ImageCache(raw);
        } catch (Throwable t) { throw new RuntimeException(t); }
    }

    public SliderPrefetcher createPrefetcher(ImageCache cache, int maxThumbDim, int loadFlags) {
        try {
            MemorySegment cptr = (cache != null) ? cache.raw : MemorySegment.NULL;
            MemorySegment raw = (MemorySegment) fnPrefetchCreate.invokeExact(
                cptr, MemorySegment.NULL, maxThumbDim, loadFlags);
            if (raw.equals(MemorySegment.NULL)) throw new OutOfMemoryError("freeimg_prefetch_create");
            return new SliderPrefetcher(raw);
        } catch (Throwable t) { throw new RuntimeException(t); }
    }

    @Override
    public void close() {
        try {
            fnShutdown.invokeExact();
        } catch (Throwable t) {
            throw new RuntimeException(t);
        } finally {
            libArena.close();
        }
    }

    public final class MemoryStream implements AutoCloseable {
        final MemorySegment raw;
        private boolean closed = false;

        MemoryStream(MemorySegment raw) { this.raw = raw; }

        public boolean seekStart() {
            try {
                if (IS_WINDOWS) {
                    return (int) fnSeekMemory.invokeExact(raw, 0, SEEK_SET) != 0;
                } else {
                    return (int) fnSeekMemory.invokeExact(raw, 0L, SEEK_SET) != 0;
                }
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        @Override
        public void close() {
            if (!closed) {
                closed = true;
                try { fnCloseMemory.invokeExact(raw); }
                catch (Throwable t) { throw new RuntimeException(t); }
            }
        }
    }

    public final class Bitmap implements AutoCloseable {
        final MemorySegment raw;
        private final boolean owned;
        private boolean closed = false;

        Bitmap(MemorySegment raw, boolean owned) {
            this.raw = raw;
            this.owned = owned;
        }

        public int width()  { try { return (int) fnGetWidth.invokeExact(raw); }  catch (Throwable t) { throw new RuntimeException(t); } }
        public int height() { try { return (int) fnGetHeight.invokeExact(raw); } catch (Throwable t) { throw new RuntimeException(t); } }
        public int bpp()    { try { return (int) fnGetBpp.invokeExact(raw); }    catch (Throwable t) { throw new RuntimeException(t); } }
        public int pitch()  { try { return (int) fnGetPitch.invokeExact(raw); }  catch (Throwable t) { throw new RuntimeException(t); } }

        public void fillGradientRgb24() {
            int w = width(), h = height(), p = pitch();
            try {
                for (int y = 0; y < h; y++) {
                    MemorySegment row = ((MemorySegment) fnGetScanline.invokeExact(raw, y)).reinterpret(p);
                    for (int x = 0; x < w; x++) {
                        row.set(ValueLayout.JAVA_BYTE, x * 3L + 0L, (byte) 160);
                        row.set(ValueLayout.JAVA_BYTE, x * 3L + 1L, (byte) ((y * 255) / Math.max(1, h - 1)));
                        row.set(ValueLayout.JAVA_BYTE, x * 3L + 2L, (byte) ((x * 255) / Math.max(1, w - 1)));
                    }
                }
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public boolean save(int fif, String path, int flags) {
            try (Arena a = Arena.ofConfined()) {
                return (int) fnSaveW.invokeExact(fif, raw, toWide(a, path), flags) != 0;
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public boolean saveToMemory(int fif, MemoryStream mem, int flags) {
            try { return (int) fnSaveToMemory.invokeExact(fif, raw, mem.raw, flags) != 0; }
            catch (Throwable t) { throw new RuntimeException(t); }
        }

        public Bitmap rescale(int dstW, int dstH, int filter) {
            try {
                MemorySegment r = (MemorySegment) fnRescale.invokeExact(raw, dstW, dstH, filter);
                return r.equals(MemorySegment.NULL) ? null : new Bitmap(r, true);
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public Bitmap quantize(int algo) {
            try {
                MemorySegment r = (MemorySegment) fnQuantize.invokeExact(raw, algo);
                return r.equals(MemorySegment.NULL) ? null : new Bitmap(r, true);
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public Bitmap toRgbf() {
            try {
                MemorySegment r = (MemorySegment) fnToRgbf.invokeExact(raw);
                return r.equals(MemorySegment.NULL) ? null : new Bitmap(r, true);
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public Bitmap applyExifOrientation() {
            try {
                MemorySegment r = (MemorySegment) fnApplyExifOrient.invokeExact(raw);
                return r.equals(MemorySegment.NULL) ? null : new Bitmap(r, true);
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public boolean unpremultiplyAlpha() {
            try { return (int) fnUnpremultiplyAlpha.invokeExact(raw) != 0; }
            catch (Throwable t) { throw new RuntimeException(t); }
        }

        public Bitmap autoCrop(int tolerance) {
            try {
                MemorySegment r = (MemorySegment) fnAutoCrop.invokeExact(raw, MemorySegment.NULL, tolerance);
                return r.equals(MemorySegment.NULL) ? null : new Bitmap(r, true);
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public boolean blend(Bitmap src, int left, int top, int mode, double opacity) {
            try { return (int) fnBlend.invokeExact(raw, src.raw, left, top, mode, opacity) != 0; }
            catch (Throwable t) { throw new RuntimeException(t); }
        }

        public Bitmap blurGaussian(double sigma) {
            try {
                MemorySegment r = (MemorySegment) fnBlurGaussian.invokeExact(raw, sigma);
                return r.equals(MemorySegment.NULL) ? null : new Bitmap(r, true);
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public Bitmap unsharpMask(double sigma, double amount, int threshold) {
            try {
                MemorySegment r = (MemorySegment) fnUnsharpMask.invokeExact(raw, sigma, amount, threshold);
                return r.equals(MemorySegment.NULL) ? null : new Bitmap(r, true);
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public Bitmap edgeDetect(int method) {
            try {
                MemorySegment r = (MemorySegment) fnEdgeDetect.invokeExact(raw, method);
                return r.equals(MemorySegment.NULL) ? null : new Bitmap(r, true);
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public boolean adjustHsl(double hueDeg, double satPct, double lightPct) {
            try { return (int) fnAdjustHsl.invokeExact(raw, hueDeg, satPct, lightPct) != 0; }
            catch (Throwable t) { throw new RuntimeException(t); }
        }

        public boolean sepia(double strength) {
            try { return (int) fnSepia.invokeExact(raw, strength) != 0; }
            catch (Throwable t) { throw new RuntimeException(t); }
        }

        public boolean clahe(double clipLimit, int tileSize) {
            try { return (int) fnClahe.invokeExact(raw, clipLimit, tileSize) != 0; }
            catch (Throwable t) { throw new RuntimeException(t); }
        }

        public Bitmap morph(int op, int radius) {
            try {
                MemorySegment r = (MemorySegment) fnMorph.invokeExact(raw, op, radius);
                return r.equals(MemorySegment.NULL) ? null : new Bitmap(r, true);
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public Bitmap thresholdOtsu() {
            try {
                MemorySegment r = (MemorySegment) fnThresholdOtsu.invokeExact(raw, MemorySegment.NULL);
                return r.equals(MemorySegment.NULL) ? null : new Bitmap(r, true);
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public Bitmap thresholdAdaptive(int blockSize, double cOffset) {
            try {
                MemorySegment r = (MemorySegment) fnThresholdAdaptive.invokeExact(raw, blockSize, cOffset);
                return r.equals(MemorySegment.NULL) ? null : new Bitmap(r, true);
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public double comparePsnr(Bitmap other) {
            try { return (double) fnComparePsnr.invokeExact(raw, other.raw); }
            catch (Throwable t) { throw new RuntimeException(t); }
        }

        public double compareSsim(Bitmap other) {
            try { return (double) fnCompareSsim.invokeExact(raw, other.raw); }
            catch (Throwable t) { throw new RuntimeException(t); }
        }

        public long perceptualHash(int algo) {
            try { return (long) fnPerceptualHash.invokeExact(raw, algo); }
            catch (Throwable t) { throw new RuntimeException(t); }
        }

        public boolean drawLine(int x0, int y0, int x1, int y1, int r, int g, int b, int a, int thickness, boolean aa) {
            try (Arena ar = Arena.ofConfined()) {
                MemorySegment q = ar.allocate(4);
                q.set(ValueLayout.JAVA_BYTE, 0, (byte) b);
                q.set(ValueLayout.JAVA_BYTE, 1, (byte) g);
                q.set(ValueLayout.JAVA_BYTE, 2, (byte) r);
                q.set(ValueLayout.JAVA_BYTE, 3, (byte) a);
                return (int) fnDrawLine.invokeExact(raw, x0, y0, x1, y1, q, thickness, aa ? 1 : 0) != 0;
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public boolean drawRect(int left, int top, int right, int bottom, int r, int g, int b, int a, int thickness, boolean filled) {
            try (Arena ar = Arena.ofConfined()) {
                MemorySegment q = ar.allocate(4);
                q.set(ValueLayout.JAVA_BYTE, 0, (byte) b);
                q.set(ValueLayout.JAVA_BYTE, 1, (byte) g);
                q.set(ValueLayout.JAVA_BYTE, 2, (byte) r);
                q.set(ValueLayout.JAVA_BYTE, 3, (byte) a);
                return (int) fnDrawRect.invokeExact(raw, left, top, right, bottom, q, thickness, filled ? 1 : 0) != 0;
            } catch (Throwable ex) { throw new RuntimeException(ex); }
        }

        public boolean drawCircle(int cx, int cy, int radius, int r, int g, int b, int a, int thickness, boolean filled, boolean aa) {
            try (Arena ar = Arena.ofConfined()) {
                MemorySegment q = ar.allocate(4);
                q.set(ValueLayout.JAVA_BYTE, 0, (byte) b);
                q.set(ValueLayout.JAVA_BYTE, 1, (byte) g);
                q.set(ValueLayout.JAVA_BYTE, 2, (byte) r);
                q.set(ValueLayout.JAVA_BYTE, 3, (byte) a);
                return (int) fnDrawCircle.invokeExact(raw, cx, cy, radius, q, thickness, filled ? 1 : 0, aa ? 1 : 0) != 0;
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public int floodFill(int sx, int sy, int r, int g, int b, int a, int tolerance) {
            try (Arena ar = Arena.ofConfined()) {
                MemorySegment q = ar.allocate(4);
                q.set(ValueLayout.JAVA_BYTE, 0, (byte) b);
                q.set(ValueLayout.JAVA_BYTE, 1, (byte) g);
                q.set(ValueLayout.JAVA_BYTE, 2, (byte) r);
                q.set(ValueLayout.JAVA_BYTE, 3, (byte) a);
                return (int) fnFloodFill.invokeExact(raw, sx, sy, q, tolerance);
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public boolean setGpsCoords(double lat, double lon, Double alt) {
            try {
                double a = (alt != null) ? alt : 0.0;
                int hasA = (alt != null) ? 1 : 0;
                return (int) fnGpsSetCoords.invokeExact(raw, lat, lon, a, hasA) != 0;
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public GpsCoords getGpsCoords() {
            try (Arena a = Arena.ofConfined()) {
                MemorySegment lat = a.allocate(ValueLayout.JAVA_DOUBLE);
                MemorySegment lon = a.allocate(ValueLayout.JAVA_DOUBLE);
                MemorySegment alt = a.allocate(ValueLayout.JAVA_DOUBLE);
                MemorySegment hasA = a.allocate(ValueLayout.JAVA_INT);
                int ok = (int) fnGpsGetCoords.invokeExact(raw, lat, lon, alt, hasA);
                if (ok == 0) return null;
                Double altVal = (hasA.get(ValueLayout.JAVA_INT, 0) != 0)
                    ? alt.get(ValueLayout.JAVA_DOUBLE, 0) : null;
                return new GpsCoords(
                    lat.get(ValueLayout.JAVA_DOUBLE, 0),
                    lon.get(ValueLayout.JAVA_DOUBLE, 0),
                    altVal);
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        @Override
        public void close() {
            if (!closed && owned) {
                closed = true;
                try { fnUnload.invokeExact(raw); }
                catch (Throwable t) { throw new RuntimeException(t); }
            }
        }
    }

    public final class ImageCache implements AutoCloseable {
        final MemorySegment raw;
        private boolean closed = false;

        ImageCache(MemorySegment raw) { this.raw = raw; }

        public CacheStats stats() {
            try (Arena a = Arena.ofConfined()) {
                MemorySegment s = a.allocate(56, 8); // 7 x 64-bit fields on 64-bit JVM
                fnCacheGetStats.invokeExact(raw, s);
                return new CacheStats(
                    s.get(ValueLayout.JAVA_LONG, 0),
                    s.get(ValueLayout.JAVA_LONG, 8),
                    s.get(ValueLayout.JAVA_LONG, 16),
                    s.get(ValueLayout.JAVA_LONG, 24),
                    s.get(ValueLayout.JAVA_LONG, 32),
                    s.get(ValueLayout.JAVA_LONG, 40),
                    s.get(ValueLayout.JAVA_LONG, 48));
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        @Override
        public void close() {
            if (!closed) {
                closed = true;
                try { fnCacheDestroy.invokeExact(raw); }
                catch (Throwable t) { throw new RuntimeException(t); }
            }
        }
    }

    public final class SliderPrefetcher implements AutoCloseable {
        final MemorySegment raw;
        private boolean closed = false;

        SliderPrefetcher(MemorySegment raw) { this.raw = raw; }

        public boolean setWindow(String[] paths, long current, long lookbehind, long lookahead) {
            try (Arena a = Arena.ofConfined()) {
                MemorySegment ptrArr = a.allocate(ValueLayout.ADDRESS, paths.length);
                for (int i = 0; i < paths.length; i++) {
                    ptrArr.setAtIndex(ValueLayout.ADDRESS, i, toWide(a, paths[i]));
                }
                return (int) fnPrefetchSetWindowW.invokeExact(
                    raw, ptrArr, (long) paths.length, current, lookbehind, lookahead) != 0;
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public void waitIdle() {
            try { fnPrefetchWaitIdle.invokeExact(raw); }
            catch (Throwable t) { throw new RuntimeException(t); }
        }

        public int getOrLoadWidth(String path) {
            try (Arena a = Arena.ofConfined()) {
                MemorySegment dib = (MemorySegment) fnPrefetchGetOrLoadW.invokeExact(raw, toWide(a, path));
                if (dib.equals(MemorySegment.NULL)) return 0;
                int w = (int) fnGetWidth.invokeExact(dib);
                MemorySegment cache = (MemorySegment) fnPrefetchGetCache.invokeExact(raw);
                fnCacheRelease.invokeExact(cache, dib);
                return w;
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        public PrefetchStats stats() {
            try (Arena a = Arena.ofConfined()) {
                MemorySegment s = a.allocate(48, 8);
                fnPrefetchGetStats.invokeExact(raw, s);
                return new PrefetchStats(
                    s.get(ValueLayout.JAVA_LONG, 0),
                    s.get(ValueLayout.JAVA_LONG, 8),
                    s.get(ValueLayout.JAVA_LONG, 16),
                    s.get(ValueLayout.JAVA_LONG, 24),
                    s.get(ValueLayout.JAVA_LONG, 32),
                    s.get(ValueLayout.JAVA_LONG, 40));
            } catch (Throwable t) { throw new RuntimeException(t); }
        }

        @Override
        public void close() {
            if (!closed) {
                closed = true;
                try { fnPrefetchDestroy.invokeExact(raw); }
                catch (Throwable t) { throw new RuntimeException(t); }
            }
        }
    }
}
