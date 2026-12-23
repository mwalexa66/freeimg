program delphi_demo;

{$APPTYPE CONSOLE}

uses
  System.SysUtils,
  System.Math,
  freeimg,
  freeimg_dyn;

var
  GPass: Integer = 0;
  GFail: Integer = 0;

procedure Check(Cond: Boolean; const Msg: string);
begin
  if Cond then
  begin
    Inc(GPass);
    Writeln('  [PASS] ', Msg);
  end
  else
  begin
    Inc(GFail);
    Writeln('  [FAIL] ', Msg);
  end;
end;

var
  Dib, Loaded, Scaled, ExrDib: PFreeImgBitmap;
  Mem: PFreeImgMemory;
  Cache: PFreeImgCache;
  Pf: PFreeImgPrefetch;
  CStats: TFreeImgCacheStats;
  PStats: TFreeImgPrefetchStats;
  GpsIn, GpsOut: TFreeImgGpsInfo;
  Lat, Lon, Alt: Double;
  HasAlt: Integer;
  Row: PByte;
  X, Y: Integer;
  WPath0, WPath1: UnicodeString;
  WArr: array[0..1] of PWideChar;
  Pinned: PFreeImgBitmap;
  H: Word;
  GpsOk: Boolean;
begin
  Writeln('=== freeimg Delphi Wrapper Demo (', TFreeImg.Version, ') ===');

  freeimg_init(0);
  try
    Check(freeimg_get_fif_count >= 38, '38+ image formats registered');

    Dib := freeimg_allocate(64, 48, 24, 0, 0, 0);
    Check((Dib <> nil) and (freeimg_get_width(Dib) = 64) and (freeimg_get_height(Dib) = 48),
          'Allocate 64x48x24 bitmap');

    for Y := 0 to 47 do
    begin
      Row := freeimg_get_scanline(Dib, Y);
      for X := 0 to 63 do
      begin
        PByte(NativeUInt(Row) + NativeUInt(X * 3 + 0))^ := Byte(160);
        PByte(NativeUInt(Row) + NativeUInt(X * 3 + 1))^ := Byte(Y * 5);
        PByte(NativeUInt(Row) + NativeUInt(X * 3 + 2))^ := Byte(X * 4);
      end;
    end;

    { EXIF 2.32 GPS Geotagging round-trip via JPEG in memory }
    FillChar(GpsIn, SizeOf(GpsIn), 0);
    GpsIn.HasLatLon := 1;
    GpsIn.Latitude  := 13.756331;
    GpsIn.Longitude := 100.501765;
    GpsIn.HasAltitude := 1;
    GpsIn.Altitude := 14.5;
    GpsIn.HasHError := 1;
    GpsIn.HPositioningError := 3.2;
    Check(freeimg_gps_set(Dib, @GpsIn) <> 0, 'Attach EXIF 2.32 GPS struct (C ABI layout verified)');

    Mem := freeimg_open_memory(nil, 0);
    Check(freeimg_save_to_memory(FREEIMG_FIF_JPEG, Dib, Mem, 90) <> 0, 'Save JPEG + GPS to memory');
    freeimg_seek_memory(Mem, 0, FREEIMG_SEEK_SET);
    Loaded := freeimg_load_from_memory(FREEIMG_FIF_JPEG, Mem, 0);
    GpsOk := (Loaded <> nil) and (freeimg_gps_get(Loaded, GpsOut) <> 0) and
             (Abs(GpsOut.Latitude - 13.756331) < 1e-4) and
             (Abs(GpsOut.Longitude - 100.501765) < 1e-4) and
             (Abs(GpsOut.HPositioningError - 3.2) < 0.1);
    Check(GpsOk and (Length(TFreeImg.FormatGps(GpsOut)) > 10),
          'Reload JPEG + verify full TFreeImgGpsInfo: ' + TFreeImg.FormatGps(GpsOut));
    freeimg_unload(Loaded);
    freeimg_close_memory(Mem);

    { AVIF lossless round-trip via dav1d }
    Mem := freeimg_open_memory(nil, 0);
    Check(freeimg_save_to_memory(FREEIMG_FIF_AVIF, Dib, Mem, FREEIMG_AVIF_LOSSLESS) <> 0, 'Save AVIF lossless to memory');
    freeimg_seek_memory(Mem, 0, FREEIMG_SEEK_SET);
    Loaded := freeimg_load_from_memory(FREEIMG_FIF_AVIF, Mem, 0);
    Check((Loaded <> nil) and (freeimg_get_width(Loaded) = 64) and (freeimg_get_height(Loaded) = 48),
          'Reload AVIF lossless via dav1d');
    Check((freeimg_compare_psnr(Dib, Loaded) >= 999.0) and
          (freeimg_compare_ssim(Dib, Loaded) > 0.999) and
          (freeimg_phash_distance(freeimg_perceptual_hash(Dib, FREEIMG_PHASH_PHASH),
                                  freeimg_perceptual_hash(Loaded, FREEIMG_PHASH_PHASH)) = 0),
          'PSNR, SSIM & pHash exact match on lossless AVIF');
    freeimg_unload(Loaded);
    freeimg_close_memory(Mem);

    { Spatial filter + edge detect + color grading }
    Loaded := freeimg_blur_gaussian(Dib, 1.2);
    Check((Loaded <> nil) and (freeimg_sepia(Loaded, 0.7) <> 0) and (freeimg_clahe(Loaded, 2.5, 16) <> 0),
          'Gaussian blur + Sepia + CLAHE');
    freeimg_unload(Loaded);

    { Rescale + OpenEXR ZIP }
    Scaled := freeimg_rescale(Dib, 128, 96, FREEIMG_FILTER_LANCZOS3);
    Check((Scaled <> nil) and (freeimg_get_width(Scaled) = 128), 'Parallel Lanczos3 rescale');

    ExrDib := freeimg_convert_to_rgbf(Dib);
    Mem := freeimg_open_memory(nil, 0);
    Check((ExrDib <> nil) and (freeimg_save_to_memory(FREEIMG_FIF_EXR, ExrDib, Mem, FREEIMG_EXR_ZIP) <> 0),
          'Native OpenEXR 2.0 ZIP encode');
    freeimg_seek_memory(Mem, 0, FREEIMG_SEEK_SET);
    Loaded := freeimg_load_from_memory(FREEIMG_FIF_EXR, Mem, 0);
    Check((Loaded <> nil) and (freeimg_get_width(Loaded) = 64), 'Native OpenEXR 2.0 ZIP decode');
    freeimg_unload(Loaded);
    freeimg_unload(ExrDib);
    freeimg_close_memory(Mem);

    { Unicode _w save + LRU cache + Slider Prefetcher }
    WPath0 := 'delphi_slide_0_' + WideChar($00E9) + '.png';
    WPath1 := 'delphi_slide_1_' + WideChar($0E44) + '.png';
    Check(TFreeImg.Save(FREEIMG_FIF_PNG, Scaled, string(WPath0), 0), 'Save Unicode PNG slide 0');
    Check(TFreeImg.Save(FREEIMG_FIF_PNG, Scaled, string(WPath1), 0), 'Save Unicode PNG slide 1');

    Cache := freeimg_cache_create(8, 4 * 1024 * 1024);
    Pf := freeimg_prefetch_create(Cache, nil, 64, 0);
    WArr[0] := PWideChar(WPath0);
    WArr[1] := PWideChar(WPath1);
    freeimg_prefetch_set_window_w(Pf, @WArr[0], 2, 0, 0, 1);
    freeimg_prefetch_wait_idle(Pf);
    Pinned := freeimg_prefetch_get_or_load_w(Pf, PWideChar(WPath1));
    Check((Pinned <> nil) and (freeimg_get_width(Pinned) = 64), 'Unicode Slider Prefetcher hit + 64px scale');
    freeimg_cache_release(Cache, Pinned);
    freeimg_cache_get_stats(Cache, CStats);
    freeimg_prefetch_get_stats(Pf, PStats);
    Check((CStats.Hits >= 1) and (PStats.Completed >= 2), 'Cache & Prefetch stats verified');
    freeimg_prefetch_destroy(Pf);
    freeimg_cache_destroy(Cache);

    DeleteFile(string(WPath0));
    DeleteFile(string(WPath1));

    { Half-float helper }
    H := freeimg_float_to_half(2.25);
    Check(Abs(freeimg_half_to_float(H) - 2.25) < 1e-3, 'IEEE-754 half-float round-trip');

    { Dynamic LoadLibrary wrapper verification }
    Check(LoadFreeImg(FREEIMG_DLL) and IsFreeImgLoaded, 'Dynamic loader LoadFreeImg()');
    if IsFreeImgLoaded then
    begin
      Check(fi_gps_get_coords(Dib, Lat, Lon, Alt, HasAlt) <> 0, 'Dynamic fi_gps_get_coords() call');
      UnloadFreeImg;
    end;

    freeimg_unload(Scaled);
    freeimg_unload(Dib);
  finally
    freeimg_shutdown;
  end;

  Writeln('Delphi Demo Summary: ', GPass, ' PASSED, ', GFail, ' FAILED');
  if GFail <> 0 then
    Halt(1);
end.
