# freeimg — Standalone Strict ANSI C89 Image Library

**freeimg 1.0.0** is a ground-up, pure ANSI C89/C90 refactoring of the
discontinued FreeImage library, engineered for maximum throughput, zero C++
overhead, GUI safety, Unicode support across Windows NT and POSIX, and
complete standalone portability.

## Architecture Highlights

- **Pure ANSI C89/C90**: Zero C++ code, zero exceptions, zero RTTI, zero
  `C++ -> C` thunk overhead. Compiles cleanly with MinGW/TDM-GCC
  (`-ansi -pedantic -Wall -Wextra`), GCC/Clang on Linux/POSIX, and Microsoft
  Visual Studio 2022 (`/TC`).
- **Zero-Overhead Customizable Runtime**:
  - Global function-pointer allocator table (`g_freeimg_alloc`) wired into
    every core module and every bundled C codec (`zlib`, `libpng`, `libjpeg`,
    `libtiff4`, `libopenjpeg`, `libwebp`, `libjxr`, `dav1d`).
  - Silent-by-default GUI-safe logging (`freeimg_log_set_callback`) with zero
    unsolicited `fprintf(stderr)` or `printf` calls.
  - Pluggable stream I/O (`freeimg_io`) with narrow (`char *`), Unicode
    (`wchar_t *`, Windows `\\?\` extended-length path aware), `FILE *`,
    cross-compiler opaque `void *` handles, slab-pooled memory streams, and
    zero-copy OS memory-mapped files (`freeimg_filemap`).
- **High-Performance Primitives**:
  - Tiered slab pools (`fi_mpool`), bump arenas (`fi_arena`), bitsets
    (`fi_bitset`), intrusive doubly-linked lists (`fi_dlist`), and O(1)
    open-addressing hash tables (`fi_htab`).
  - Persistent worker thread pool (`freeimg_threadpool`) parallelizing
    pixel conversions, resampling, rotation, HDR tone mapping, OpenEXR chunk
    coding, and Bayer RAW demosaicing.
  - Thread-safe O(1) byte-bounded LRU image cache (`freeimg_cache`) and
    generation-tagged multi-threaded background slider prefetcher
    (`freeimg_prefetch`).
- **38 Image Formats**:
  - BMP, ICO, JPEG (including lossless DCT transforms), JNG, KOALA, IFF/LBM,
    MNG, PBM/PGM/PPM (ASCII & RAW), PCD, PCX, PNG, RAS, TGA, TIFF (single &
    multi-page + Fax G3), WBMP, PSD, CUT, XBM, XPM, DDS, GIF (multi-page LZW),
    HDR, SGI, native OpenEXR 2.0 (NO_COMP, RLE, ZIPS, ZIP, PIZ, PXR24, B44,
    B44A, scanline & tiled), J2K, JP2, PFM, PICT, reentrant non-Foveon camera
    RAW & Adobe DNG 1.4–1.6 (DNG/CR2/NEF/ARW/ORF/RW2/PEF/RAF/MRW, including
    Deflate + Predictor 2/3, float16/24/32 HDR, Lossy JPEG `34892`, LUT,
    BlackLevel, ColorMatrix1, ActiveArea/Crop, and Orientation), WebP, JPEG-XR,
    and AVIF (bundled pure-C `dav1d 1.6.0` + native ISOBMFF + pure-C AV1 still
    encoder).
- **Full EXIF 2.32 & GPS Geotagging**:
  - Read and write EXIF IFD0, Exif, Interop, and full GPS Sub-IFD
    (`0x0000..0x001F`, including EXIF 2.32 `GPSHPositioningError`) across
    JPEG (`APP1`), PNG (`eXIf`), TIFF (`GPSIFD`), WebP (`EXIF`), and AVIF (`Exif`).
- **Complete Parallel Manipulation Toolkit (`freeimg_filter.h`, `freeimg_transform.h`, `freeimg_draw.h`)**:
  - EXIF auto-orientation, unpremultiply alpha, auto-crop, 9 Porter-Duff blend
    modes, Gaussian/box/unsharp/sharpen/median/bilateral/convolution filters,
    Sobel/Scharr/Laplacian/Canny edge detection, HSL/vibrance/WB/auto-levels/
    histogram equalization/CLAHE/color matrix/sepia/posterize/vignette,
    affine & perspective warps, O(1) morphology, Otsu & integral-image adaptive
    thresholding, PSNR, SSIM, 64-bit `aHash`/`dHash`/`pHash`, and anti-aliased
    2D drawing primitives with non-recursive flood fill.
  - High-level decimal-degree GPS API (`freeimg_gps_get`, `freeimg_gps_set`,
    `freeimg_gps_get_coords`, `freeimg_gps_set_coords`, `freeimg_gps_format`).

## Quick Start

```c
#include "freeimg.h"

int main(void) {
    freeimg_bitmap *dib;
    freeimg_gps_info gps;

    freeimg_init(0);

    dib = freeimg_load_auto("photo.jpg", 0);
    if (dib) {
        if (freeimg_gps_get(dib, &gps) && gps.has_lat_lon) {
            char text[128];
            freeimg_gps_format(&gps, text, sizeof(text));
            /* e.g. "13.756331 N, 100.501765 E" */
        }
        freeimg_save(FREEIMG_FIF_WEBP, dib, "photo.webp", 85);
        freeimg_unload(dib);
    }

    freeimg_shutdown();
    return 0;
}
```

## License

Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand).
Released under the **MIT License**.
