use freeimg::{
    ffi, float_to_half, format_count, half_to_float, library_name, library_version,
    lookup_svg_color, Bitmap, ImageCache, LibraryGuard, MemoryStream, SliderPrefetcher,
};

fn main() {
    let _guard = LibraryGuard::new();
    println!("=== freeimg Rust Wrapper Demo ({} {}) ===", library_name(), library_version());

    assert!(format_count() >= 38, "Expected 38+ registered formats");
    println!("  [PASS] 38+ image formats registered ({})", format_count());

    let mut img = Bitmap::allocate(64, 48, 24).expect("allocate 64x48x24");
    for y in 0..48 {
        let row = img.scanline_mut(y).unwrap();
        for x in 0..64usize {
            row[x * 3] = 160;
            row[x * 3 + 1] = (y * 5) as u8;
            row[x * 3 + 2] = (x * 4) as u8;
        }
    }
    println!("  [PASS] Bitmap::allocate & scanline fill");

    /* EXIF 2.32 GPS round-trip in PNG eXIf */
    assert!(img.set_gps_coords(13.756331, 100.501765, Some(14.5)));
    let mut mem = MemoryStream::new().unwrap();
    assert!(img.save_to_memory(ffi::FREEIMG_FIF_PNG, &mut mem, 0));
    assert!(mem.seek_start());
    let loaded = Bitmap::load_from_memory(ffi::FREEIMG_FIF_PNG, &mut mem, 0).unwrap();
    let (lat, lon, alt) = loaded.get_gps_coords().expect("GPS coords present");
    assert!((lat - 13.756331).abs() < 1e-4);
    assert!((lon - 100.501765).abs() < 1e-4);
    assert!((alt.unwrap() - 14.5).abs() < 0.1);
    let info = loaded.gps_info().unwrap();
    println!("  [PASS] PNG eXIf GPS round-trip: {}", Bitmap::format_gps(&info));

    /* AVIF lossless round-trip via dav1d */
    {
        let mut avif_mem = MemoryStream::new().unwrap();
        assert!(img.save_to_memory(ffi::FREEIMG_FIF_AVIF, &mut avif_mem, ffi::FREEIMG_AVIF_LOSSLESS));
        avif_mem.seek_start();
        let avif_in = Bitmap::load_from_memory(ffi::FREEIMG_FIF_AVIF, &mut avif_mem, 0).unwrap();
        assert_eq!((avif_in.width(), avif_in.height()), (64, 48));
        assert!(img.compare_psnr(&avif_in) >= 999.0);
        assert!(img.compare_ssim(&avif_in) > 0.999);
        let h1 = img.perceptual_hash(ffi::FREEIMG_PHASH_PHASH);
        let h2 = avif_in.perceptual_hash(ffi::FREEIMG_PHASH_PHASH);
        assert_eq!(freeimg::phash_distance(h1, h2), 0);
        println!("  [PASS] AVIF lossless round-trip via dav1d + PSNR/SSIM/pHash");
    }

    /* Extended manipulation suite (Gaussian blur, Canny edge, CLAHE, morph, drawing) */
    {
        let mut blur = img.blur_gaussian(1.2).unwrap();
        let col = ffi::freeimg_rgbquad { blue: 40, green: 200, red: 240, reserved: 255 };
        assert!(blur.draw_circle(32, 24, 10, &col, 1, true, true));
        assert!(blur.clahe(2.5, 16));
        let edges = blur.edge_detect(ffi::FREEIMG_EDGE_CANNY).unwrap();
        let morph = blur.morph(ffi::FREEIMG_MORPH_GRADIENT, 1).unwrap();
        assert_eq!((edges.bpp(), morph.width()), (8, 64));
        println!("  [PASS] Extended manipulation suite (Gaussian/Draw/CLAHE/Canny/Morph)");
    }

    /* Parallel Lanczos3 rescale + native OpenEXR ZIP */
    let mut scaled = img.rescale(128, 96, ffi::FREEIMG_FILTER_LANCZOS3).unwrap();
    assert_eq!((scaled.width(), scaled.height()), (128, 96));
    println!("  [PASS] Parallel Lanczos3 rescale (128x96)");

    let mut rgbf = img.to_rgbf().unwrap();
    let mut exr_mem = MemoryStream::new().unwrap();
    assert!(rgbf.save_to_memory(ffi::FREEIMG_FIF_EXR, &mut exr_mem, ffi::FREEIMG_EXR_ZIP));
    exr_mem.seek_start();
    let exr_in = Bitmap::load_from_memory(ffi::FREEIMG_FIF_EXR, &mut exr_mem, 0).unwrap();
    assert_eq!((exr_in.width(), exr_in.height()), (64, 48));
    println!("  [PASS] Native OpenEXR 2.0 ZIP round-trip");

    /* Unicode paths + LRU Cache + Background Slider Prefetcher */
    let p0 = "rust_slide_0_caf\u{00E9}.png";
    let p1 = "rust_slide_1_\u{0E44}\u{0E17}\u{0E22}.png";
    assert!(scaled.save(ffi::FREEIMG_FIF_PNG, p0, 0));
    assert!(scaled.save(ffi::FREEIMG_FIF_PNG, p1, 0));
    {
        let cache = ImageCache::new(8, 4 * 1024 * 1024).unwrap();
        let pf = SliderPrefetcher::new(Some(&cache), 64, 0).unwrap();
        assert!(pf.set_window(&[p0, p1], 0, 0, 1));
        pf.wait_idle();
        let lease = pf.get_or_load(p1).expect("prefetched slide 1");
        assert_eq!(lease.width(), 64);
        let st = cache.stats();
        assert!(st.hits >= 1);
        println!("  [PASS] Unicode SliderPrefetcher + CacheLease (hits={})", st.hits);
    }
    let _ = std::fs::remove_file(p0);
    let _ = std::fs::remove_file(p1);

    /* Half-float & SVG color lookup */
    assert!((half_to_float(float_to_half(3.5)) - 3.5).abs() < 1e-3);
    assert_eq!(lookup_svg_color("cornflowerblue"), Some((100, 149, 237)));
    println!("  [PASS] Half-float & SVG color lookup");
    println!("Rust Demo Summary: ALL PASSED");
}
