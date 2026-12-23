# freeimg

**Standalone, High-Performance, Pure ANSI C89/C90 Refactoring of FreeImage**

`freeimg` is a complete from-scratch C89 refactoring of the discontinued C++ FreeImage library. It eliminates every C++ dependency, wrapper thunk, exception boundary, and hidden `stderr` print while providing 38-format coverage (including AVIF and full Adobe DNG 1.4–1.6) and modern high-throughput systems primitives (slab pools, bump arenas, O(1) hash tables, zero-copy OS memory mapping, multi-threaded pipelines, byte-bounded LRU caching, background slider prefetching, and full EXIF 2.32 GPS geotagging read/write).

---

## Key Features

- **100% Plain ANSI C89/C90 (`-ansi -pedantic -Wall -Wextra`)**
  - Zero `.cpp` files, zero C++ runtime dependencies, zero dependency on external frameworks or `libdglib` (100% standalone and link-compatible alongside `libdglib`).
  - Every public API symbol uses consistent lowercase `snake_case` prefixed with `freeimg_` (e.g. `freeimg_load`, `freeimg_load_w`, `freeimg_create_file`, `freeimg_gps_set_coords`).
- **GUI-Safe Customizable Runtime Hooks**
  - **Custom Allocator (`g_freeimg_alloc`)**: Direct function-pointer dispatch wired into every core module *and* all 8 bundled pure-C codecs (`zlib`, `libpng`, `libjpeg`, `libtiff4`, `libopenjpeg`, `libwebp`, `libjxr`, `dav1d`). Enables custom arena/pool allocators and 0-byte leak verification.
  - **Custom Logger (`freeimg_log_set_callback`)**: Silent by default; zero unsolicited `fprintf(stderr)` or `printf` calls anywhere in the library or bundled codecs.
  - **Custom I/O (`freeimg_io`)**: Every file API provides narrow `char *`, wide `wchar_t *` (`_w` suffix with Windows `\\?\` extended-length path and POSIX UTF-8 bridge support), `FILE *`, cross-compiler opaque `void *` handle, slab-pooled `freeimg_memory`, and zero-copy OS `freeimg_filemap` variants.
- **Engineered for Speed**
  - Fixed-block intrusive slab pools (`fi_mpool`) for bitmaps, metadata tags, memory streams, multipage nodes, and cache entries.
  - Bump arenas (`fi_arena`) for transient quantizer, rescaler, and codec scratch buffers.
  - Bitsets (`fi_bitset`), intrusive doubly-linked lists (`fi_dlist`), O(1) open-addressing hash tables (`fi_htab`), and O(log n) sorted binary-search tag & named-color dictionaries.
  - Cross-platform zero-copy memory-mapped files (`CreateFileMapping`/`MapViewOfFile` on Windows, `mmap` on POSIX).
  - Persistent worker thread pool (`freeimg_threadpool`) parallelizing pixel conversions, 6-filter resampling, rotation, HDR tone mapping, OpenEXR chunk coding, and RAW Bayer demosaicing.
  - **Thread-Safe LRU Image Cache & Background Slider Prefetcher** (`freeimg_cache` / `freeimg_prefetch`): O(1) byte- and entry-bounded cache with zero-copy reference-counted checkout and distance-priority background prefetching (`current, +1, -1, +2, -2, ...`) with instant stale-job cancellation when scrubbing a slider.
- **Complete EXIF 2.32 & GPS Geotagging (`0x0000..0x001F`)**
  - Full read & write support for EXIF IFD0, Exif, Interop, and GPS Sub-IFD (including `GPSLatitude`/`Ref`, `GPSLongitude`/`Ref`, `GPSAltitude`/`Ref`, `GPSTimeStamp`, `GPSDateStamp`, `GPSImgDirection`/`Ref`, `GPSSpeed`/`Ref`, `GPSTrack`/`Ref`, `GPSDOP`, `GPSMapDatum`, `GPSProcessingMethod`, and EXIF 2.32 `GPSHPositioningError`).
  - Persists GPS metadata cleanly across **JPEG (`APP1`)**, **PNG (`eXIf`)**, **TIFF (`TIFFTAG_GPSIFD` custom directory)**, **WebP (`EXIF` chunk)**, and **AVIF (`Exif` ISOBMFF item)**.
  - High-level decimal-degree API: `freeimg_gps_get`, `freeimg_gps_set`, `freeimg_gps_get_coords`, `freeimg_gps_set_coords`, `freeimg_gps_clear`, `freeimg_gps_format`, `freeimg_gps_dms_to_deg`, `freeimg_gps_deg_to_dms`.
- **38 Supported Image Formats**
  - Native pure-C codecs: BMP, ICO, TGA, PNM (PBM/PGM/PPM ASCII & RAW), PFM, GIF (single & multi-page LZW), HDR (RGBE), PSD, DDS (DXT1/3/5), PCX, RAS, SGI, WBMP, CUT, KOALA, IFF/LBM, PCD, PICT, XBM, XPM, MNG, JNG, **native OpenEXR 2.0** (NO_COMPRESSION, RLE, ZIPS, ZIP, PIZ, PXR24, B44, B44A, scanline & tiled, Y/RY/BY), and **reentrant non-Foveon camera RAW & Adobe DNG 1.4–1.6** (DNG, CR2, NEF, ARW, ORF, RW2, PEF, RAF, MRW, CRW, SR2 — Uncompressed, Lossless JPEG SOF3, Adobe Deflate/ZLib `8`/`32946` + TIFF Predictor `2` & floating-point HDR Predictor `3` for 16/24/32-bit float `RGBF`/`FLOAT`, Lossy JPEG DNG `34892`, `LinearizationTable`, per-channel `BlackLevel`/`WhiteLevel`, `ColorMatrix1` XYZ_D50→sRGB, `ActiveArea`/`DefaultCrop`, EXIF `Orientation`, embedded preview, and Bayer demosaic).
  - Bundled pure-C codecs (allocator & logger wired): **AVIF** (`dav1d 1.6.0` pure-C decoder + native ANSI C89 ISOBMFF/MIAF demuxer/muxer + pure-C AV1 still-image lossless/lossy intra encoder, 8/10/12-bit, 4:0:0/4:2:0/4:2:2/4:4:4, tiled `grid`, auxiliary alpha, `clap`/`irot`/`imir`, ICC, EXIF+GPS, XMP), JPEG (+ lossless DCT transform/crop), PNG, TIFF (single & multi-page + Fax G3), JPEG 2000 (J2K / JP2), WebP, JPEG-XR (JXR), and ZLib.
- **Complete Parallel Image Manipulation Toolkit (409 Exported Symbols)**
  - **Viewer Essentials (`freeimg_filter.h`)**: `freeimg_apply_exif_orientation` (EXIF 1–8 upright + reset), `freeimg_unpremultiply_alpha`, `freeimg_auto_crop`, and `freeimg_blend` (9 Porter-Duff / Photoshop blend modes).
  - **Spatial Filters & Edge Detection (`freeimg_filter.h`)**: Separable 2-pass Gaussian blur, O(1) sliding-window box blur, unsharp mask, sharpen, Huang O(r) histogram median denoise, edge-preserving bilateral filter, arbitrary 2D convolution, and Sobel / Scharr / Laplacian / Canny edge detection.
  - **Color Grading & Auto-Enhancement (`freeimg_filter.h`)**: HSL, skin-tone-aware vibrance, temperature/tint & auto white balance, auto-levels, luminance-preserving histogram equalization, CLAHE, 4×5 RGBA color matrix, sepia, posterize, and vignette.
  - **Warps, Morphology, Thresholding & Analysis (`freeimg_transform.h`)**: Parallel affine & perspective homography warps, O(1) monotone-deque morphology (erode, dilate, open, close, gradient), Otsu & integral-image adaptive thresholding, PSNR, SSIM, and 64-bit perceptual hashing (`aHash`, `dHash`, 2D-DCT `pHash` + Hamming distance).
  - **Anti-Aliased 2D Drawing (`freeimg_draw.h`)**: Xiaolin Wu / capsule lines, rectangles, SDF anti-aliased circles & ellipses, and non-recursive `fi_bitset` span-queue flood fill.

---

## Directory Layout

```text
free_image/
├── LICENSE                 # MIT License
├── README.md               # This file
├── Makefile                # Top-level cross-platform wrapper (DLL/.so + static)
├── Makefile.srcs           # Shared pure-C source list
├── Makefile.dll            # Windows MinGW/TDM-GCC DLL + .def + .dll.a
├── Makefile.static         # Windows & Linux static archive (libfreeimg_static.a)
├── Makefile.so             # Linux/POSIX shared library (libfreeimg.so.1.0.0)
├── src/
│   ├── freeimg.h           # Master umbrella header
│   ├── freeimg_*.h / .c    # Public modules (alloc, avif, log, io, filemap, thread, bitmap,
│   │                       # plugin, multipage, metadata, exif, convert, quantize,
│   │                       # tonemap, toolkit, filter, transform, draw, exr, dcraw,
│   │                       # cache, version, zlib)
│   ├── core/               # Standalone data structures (fi_mpool, fi_arena, fi_bitset,
│   │                       # fi_dlist, fi_htab, fi_sbuf)
│   ├── plugins/            # All 38 format plugins
│   ├── third_party/        # Pure-C codecs (zlib, libpng, libjpeg, libtiff4,
│   │                       # libopenjpeg, libwebp, libjxr, dav1d)
│   ├── dllmain.c           # Windows DLL entry point
│   └── freeimg_private.rc  # Windows DLL version resource
├── msvc/
│   ├── freeimg.sln         # Visual Studio 2022 solution (x64 & Win32, Debug & Release)
│   ├── freeimg_dll.vcxproj
│   └── freeimg_static.vcxproj
├── help/
│   ├── Doxyfile            # Doxygen configuration (0 warnings)
│   └── mainpage.md
├── samples/
│   ├── test_freeimg.c      # Strict ANSI C89 test suite & throughput benchmark
│   ├── valgrind_all_demo.c # Exhaustive Valgrind demo covering all 371 functions + g_freeimg_alloc
│   ├── build.bat / build.sh
│   └── run_valgrind.bat / run_valgrind.sh
├── wrappers/
│   ├── freeimgcpp.h        # Header-only C++11+ RAII wrapper + cpp_demo.cpp
│   ├── freeimg.pas         # Delphi (Win32/Win64) & FreePascal static DLL wrapper
│   ├── freeimg_dyn.pas     # Delphi / FPC runtime LoadLibrary dynamic wrapper + delphi_demo.dpr
│   ├── rust/               # Zero-dependency Rust crate (ffi.rs, RAII lib.rs, examples/demo.rs)
│   └── java/               # Zero-dependency Java 22+ FFM wrapper (FreeImg.java, FreeImgDemo.java)
└── lib/                    # Built binaries (DLL, .def, .dll.a, .a, .so)
```

---

## Building

### Windows — MinGW / TDM-GCC

```bat
mingw32-make               # Builds lib\freeimg.dll, lib\freeimg_def.def, lib\freeimg.dll.a, and lib\libfreeimg_static.a
mingw32-make dll           # Windows DLL only
mingw32-make static        # Static library only
mingw32-make debug         # Debug builds (-g3 -O0)
mingw32-make rebuild       # Clean + rebuild all
```

### Windows — Microsoft Visual Studio 2022

Open `msvc\freeimg.sln` in Visual Studio 2022, or build from the command line:

```bat
MSBuild.exe msvc\freeimg.sln /t:Rebuild /p:Configuration=Release /p:Platform=x64
MSBuild.exe msvc\freeimg.sln /t:Rebuild /p:Configuration=Release /p:Platform=x86
```

Outputs are placed in `msvc\bin\x64\Release\` and `msvc\bin\Win32\Release\` (`freeimg.dll`, `freeimg.lib`, `freeimg_static.lib`).

### Linux / POSIX (GCC or Clang)

```bash
make                       # Builds lib/libfreeimg.so.1.0.0 (+ symlinks) and lib/libfreeimg_static.a
make so                    # Shared .so only (-fPIC -fvisibility=hidden -DBUILDING_SO=1)
make static                # Static .a only
make BUILD=debug           # Debug symbols for gdb / Valgrind
```

### Generating API Documentation (Doxygen)

```bash
cd help
doxygen Doxyfile
```

HTML documentation is generated into `help/html/index.html`.

---

## Usage Examples

### 1. Basic Auto-Detect Load, Rescale, and Save (Unicode + Zero-Copy MMap)

```c
#include "freeimg.h"

int main(void) {
    freeimg_bitmap *src, *thumb;

    freeimg_init(0);

    /* Automatically detects format and loads via OS memory-mapped I/O */
    src = freeimg_load_auto_w(L"C:\\Photos\\sunset_caf\u00E9.jpg", 0);
    if (src) {
        thumb = freeimg_rescale(src, 800, 600, FREEIMG_FILTER_LANCZOS3);
        if (thumb) {
            freeimg_save_w(FREEIMG_FIF_PNG, thumb, L"C:\\Photos\\thumb.png", 0);
            freeimg_unload(thumb);
        }
        freeimg_unload(src);
    }

    freeimg_shutdown();
    return 0;
}
```

### 2. EXIF 2.32 GPS Geotagging (JPEG, PNG, TIFF, WebP, AVIF)

```c
#include "freeimg.h"
#include <stdio.h>

void tag_and_read_gps(freeimg_bitmap *dib) {
    freeimg_gps_info gps, readback;
    char formatted[128];

    memset(&gps, 0, sizeof(gps));
    gps.has_lat_lon   = 1;
    gps.latitude      = 13.756331;    /* Bangkok (+North) */
    gps.longitude     = 100.501765;   /* (+East) */
    gps.has_altitude  = 1;
    gps.altitude      = 14.5;         /* 14.5 m above sea level */
    gps.has_h_error   = 1;
    gps.h_positioning_error = 3.2;    /* EXIF 2.32 GPSHPositioningError */

    freeimg_gps_set(dib, &gps);
    freeimg_save(FREEIMG_FIF_JPEG, dib, "tagged.jpg", 90);
    freeimg_save(FREEIMG_FIF_PNG,  dib, "tagged.png", 0);
    freeimg_save(FREEIMG_FIF_TIFF, dib, "tagged.tif", FREEIMG_TIFF_DEFLATE);
    freeimg_save(FREEIMG_FIF_WEBP, dib, "tagged.webp", 85);
    freeimg_save(FREEIMG_FIF_AVIF, dib, "tagged.avif", 85);

    if (freeimg_gps_get(dib, &readback)) {
        freeimg_gps_format(&readback, formatted, sizeof(formatted));
        puts(formatted);
    }
}
```

### 3. Slider App: Byte-Bounded LRU Cache + Multi-Threaded Prefetcher

```c
#include "freeimg.h"

void slider_demo(const char * const *files, size_t count, size_t cur_index) {
    /* 128-entry, 256 MB LRU cache */
    freeimg_cache *cache = freeimg_cache_create(128, 256UL * 1024UL * 1024UL);
    /* Background prefetcher scaling previews to <= 1920 px */
    freeimg_prefetch *pf = freeimg_prefetch_create(cache, NULL, 1920, 0);
    freeimg_bitmap *cur;

    /* Prefetch [cur, +1, -1, +2, -2, +3, -3]; cancels stale jobs automatically */
    freeimg_prefetch_set_window(pf, files, count, cur_index, 3, 3);

    /* Zero-copy ref-counted checkout (or synchronous decode on cold miss) */
    cur = freeimg_prefetch_get_or_load(pf, files[cur_index]);
    if (cur) {
        /* Render cur in GUI... */
        freeimg_cache_release(cache, cur);
    }

    freeimg_prefetch_destroy(pf);
    freeimg_cache_destroy(cache);
}
```

### 4. Custom Allocator, GUI-Safe Logging & Opaque `void *` Handle I/O

```c
#include "freeimg.h"

static void my_log_cb(freeimg_format fif, freeimg_log_level lvl,
                      const char *msg, void *user_ctx) {
    /* Route diagnostics to GUI status bar or log file instead of stderr */
    (void)fif; (void)lvl; (void)msg; (void)user_ctx;
}

void setup_runtime(void) {
    freeimg_log_set_callback(my_log_cb, NULL);
    freeimg_log_set_level(FREEIMG_LOG_WARNING);
    /* Optional custom allocator (call before freeimg_init):
       freeimg_set_allocator(&my_alloc_table); */
    freeimg_init(0);
}
```

---

## Language Wrappers (`wrappers/`)

Official idiomatic wrappers are provided in `wrappers/` for four languages, all binding directly to the C89 ABI with Unicode paths, EXIF 2.32 GPS geotagging, native OpenEXR, and the multi-threaded slider prefetcher:

- **C++11+ (`wrappers/freeimgcpp.h`)**: Header-only RAII wrapper (`freeimg::LibraryGuard`, `Bitmap`, `MultiBitmap`, `Memory`, `FileMap`, `Tag`, `ImageCache`, `SliderPrefetcher`, `JpegTransform`). Build & run with `wrappers\build_cpp.bat` or `wrappers/build_cpp.sh`.
- **Delphi & FreePascal (`wrappers/freeimg.pas`, `wrappers/freeimg_dyn.pas`)**: Win32/Win64 & POSIX C-ABI bindings (`{$ALIGN 8}`, `{$MINENUMSIZE 4}`, `{$POINTERMATH OFF}`), runtime `LoadLibrary` loader, and Unicode `TFreeImg` helper namespace. Build & run with `wrappers\build_delphi.bat`.
- **Rust (`wrappers/rust/`)**: Zero-dependency crate with raw FFI (`freeimg::ffi`) and safe RAII types (`LibraryGuard`, `Bitmap`, `MemoryStream`, `FileMap`, `ImageCache`, `CacheLease`, `SliderPrefetcher`). Supports both dynamic (`cargo run --example demo`) and static (`FREEIMG_STATIC=1 cargo run --example demo`) linking.
- **Java 22+ FFM (`wrappers/java/`)**: Pure-Java zero-JNI wrapper built on `java.lang.foreign` (`AutoCloseable` `Bitmap`, `MemoryStream`, `ImageCache`, `SliderPrefetcher`). Build & run with `wrappers\java\build_and_run.bat` or `wrappers/java/build_and_run.sh`.

---

## Running the Test Suite, Benchmarks & Valgrind All-Functions Demo

### Core Test Suite & Throughput Benchmark
```bat
cd samples
build.bat
```

On Linux/POSIX:
```bash
cd samples
./build.sh
```

### Exhaustive Valgrind All-Functions Demo (100% Exported API Coverage)
`samples/valgrind_all_demo.c` exercises **every exported symbol** in `freeimg` (all 408 public functions + `g_freeimg_alloc`) with thread-safe zero-leak tracking:

```bash
cd samples
./run_valgrind.sh    # Linux: builds debug binary & runs Valgrind --leak-check=full --error-exitcode=1
```

On Windows (tests both `libfreeimg_static.a` and `freeimg.dll` with `live_allocs == 0`):
```bat
cd samples
run_valgrind.bat
```

---

## License

`freeimg` is released under the **MIT License**. See [LICENSE](LICENSE) for full details.
Bundled third-party pure-C codecs (`zlib`, `libpng`, `libjpeg`, `libtiff4`, `libopenjpeg`, `libwebp`, `libjxr`, `dav1d`) retain their respective permissive open-source licenses in `src/third_party/`.
