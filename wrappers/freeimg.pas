{===============================================================================
  MIT License
  Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)

  freeimg.pas - Static DLL / Shared Library Import Wrapper for freeimg 1.0.0

  - Compatible with Embarcadero Delphi (Win32 / Win64, RAD Studio 13.2+)
    and Free Pascal (FPC).
  - Strict C ABI record alignment ($ALIGN 8 / $PACKRECORDS C), 32-bit C enums
    ($MINENUMSIZE 4), and $POINTERMATH OFF.
  - Exposes full Unicode (_w / PWideChar), opaque Pointer handle, memory
    stream, zero-copy filemap, EXIF 2.32 + GPS geotagging, LRU cache, and
    multi-threaded slider prefetcher APIs.
  - C FILE * routines are intentionally omitted; use opaque Pointer handle
    or TFreeImgIO custom stream callbacks instead.
===============================================================================}
unit freeimg;

{$IFDEF FPC}
  {$MODE DELPHI}
  {$PACKRECORDS C}
{$ELSE}
  {$ALIGN 8}
{$ENDIF}
{$MINENUMSIZE 4}
{$POINTERMATH OFF}

interface

uses
{$IFDEF FPC}
  SysUtils;
{$ELSE}
  {$IF CompilerVersion >= 23.0}
  System.SysUtils;
  {$ELSE}
  SysUtils;
  {$IFEND}
{$ENDIF}

const
{$IFDEF MSWINDOWS}
  FREEIMG_DLL = 'freeimg.dll';
{$ELSE}
  {$IFDEF DARWIN}
  FREEIMG_DLL = 'libfreeimg.dylib';
  {$ELSE}
  FREEIMG_DLL = 'libfreeimg.so';
  {$ENDIF}
{$ENDIF}

  FREEIMG_MAJOR_VERSION  = 1;
  FREEIMG_MINOR_VERSION  = 0;
  FREEIMG_RELEASE_SERIAL = 0;

  { Load / Save Flags }
  FREEIMG_LOAD_NOPIXELS          = $8000;
  FREEIMG_BMP_DEFAULT            = 0;
  FREEIMG_BMP_SAVE_RLE           = 1;
  FREEIMG_EXR_DEFAULT            = 0;
  FREEIMG_EXR_FLOAT              = $0001;
  FREEIMG_EXR_NONE               = $0002;
  FREEIMG_EXR_ZIP                = $0004;
  FREEIMG_EXR_PIZ                = $0008;
  FREEIMG_EXR_PXR24              = $0010;
  FREEIMG_EXR_B44                = $0020;
  FREEIMG_EXR_LC                 = $0040;
  FREEIMG_GIF_DEFAULT            = 0;
  FREEIMG_GIF_LOAD256            = 1;
  FREEIMG_GIF_PLAYBACK           = 2;
  FREEIMG_ICO_DEFAULT            = 0;
  FREEIMG_ICO_MAKEALPHA          = 1;
  FREEIMG_JPEG_DEFAULT           = 0;
  FREEIMG_JPEG_FAST              = $0001;
  FREEIMG_JPEG_ACCURATE          = $0002;
  FREEIMG_JPEG_CMYK              = $0004;
  FREEIMG_JPEG_EXIFROTATE        = $0008;
  FREEIMG_JPEG_GREYSCALE         = $0010;
  FREEIMG_JPEG_QUALITYSUPERB     = $0080;
  FREEIMG_JPEG_QUALITYGOOD       = $0100;
  FREEIMG_JPEG_QUALITYNORMAL     = $0200;
  FREEIMG_JPEG_QUALITYAVERAGE    = $0400;
  FREEIMG_JPEG_QUALITYBAD        = $0800;
  FREEIMG_JPEG_PROGRESSIVE       = $2000;
  FREEIMG_PNG_DEFAULT            = 0;
  FREEIMG_PNG_Z_BEST_SPEED       = $0001;
  FREEIMG_PNG_Z_DEFAULT_COMP     = $0006;
  FREEIMG_PNG_Z_BEST_COMP        = $0009;
  FREEIMG_PNG_Z_NO_COMPRESSION   = $0100;
  FREEIMG_PNG_INTERLACED         = $0200;
  FREEIMG_PNM_SAVE_RAW           = 0;
  FREEIMG_PNM_SAVE_ASCII         = 1;
  FREEIMG_RAW_DEFAULT            = 0;
  FREEIMG_RAW_PREVIEW            = 1;
  FREEIMG_RAW_DISPLAY            = 2;
  FREEIMG_RAW_HALFSIZE           = 4;
  FREEIMG_RAW_UNPROCESSED        = 8;
  FREEIMG_TARGA_LOAD_RGB888      = 1;
  FREEIMG_TARGA_SAVE_RLE         = 2;
  FREEIMG_TIFF_DEFAULT           = 0;
  FREEIMG_TIFF_PACKBITS          = $0100;
  FREEIMG_TIFF_DEFLATE           = $0200;
  FREEIMG_TIFF_ADOBE_DEFLATE     = $0400;
  FREEIMG_TIFF_NONE              = $0800;
  FREEIMG_TIFF_CCITTFAX3         = $1000;
  FREEIMG_TIFF_CCITTFAX4         = $2000;
  FREEIMG_TIFF_LZW               = $4000;
  FREEIMG_TIFF_JPEG              = $8000;
  FREEIMG_WEBP_DEFAULT           = 0;
  FREEIMG_WEBP_LOSSLESS          = $0100;
  FREEIMG_JXR_DEFAULT            = 0;
  FREEIMG_JXR_LOSSLESS           = $0064;
  FREEIMG_JXR_PROGRESSIVE        = $2000;
  FREEIMG_AVIF_DEFAULT           = 0;
  FREEIMG_AVIF_LOSSLESS          = $0100;
  FREEIMG_AVIF_SUBSAMPLE_420     = $0200;
  FREEIMG_AVIF_SUBSAMPLE_444     = $0400;

  FREEIMG_SEEK_SET               = 0;
  FREEIMG_SEEK_CUR               = 1;
  FREEIMG_SEEK_END               = 2;
  FREEIMG_WAIT_INFINITE          = $FFFFFFFF;

type
{$IFDEF MSWINDOWS}
  TC_Long  = LongInt;
  TC_ULong = LongWord;
{$ELSE}
  TC_Long  = NativeInt;
  TC_ULong = NativeUInt;
{$ENDIF}
  TSizeT   = NativeUInt;

  PFreeImgBitmap      = Pointer;
  PFreeImgMultiBitmap = Pointer;
  PFreeImgMemory      = Pointer;
  PFreeImgTag         = Pointer;
  PFreeImgMdIter      = Pointer;
  PFreeImgFileMap     = Pointer;
  PFreeImgMutex       = Pointer;
  PFreeImgEvent       = Pointer;
  PFreeImgThreadPool  = Pointer;
  PFreeImgCache       = Pointer;
  PFreeImgPrefetch    = Pointer;
  TFreeImgHandle      = Pointer;

  TFreeImgFormat = (
    FREEIMG_FIF_UNKNOWN = -1,
    FREEIMG_FIF_BMP     = 0,
    FREEIMG_FIF_ICO     = 1,
    FREEIMG_FIF_JPEG    = 2,
    FREEIMG_FIF_JNG     = 3,
    FREEIMG_FIF_KOALA   = 4,
    FREEIMG_FIF_LBM     = 5,
    FREEIMG_FIF_MNG     = 6,
    FREEIMG_FIF_PBM     = 7,
    FREEIMG_FIF_PBMRAW  = 8,
    FREEIMG_FIF_PCD     = 9,
    FREEIMG_FIF_PCX     = 10,
    FREEIMG_FIF_PGM     = 11,
    FREEIMG_FIF_PGMRAW  = 12,
    FREEIMG_FIF_PNG     = 13,
    FREEIMG_FIF_PPM     = 14,
    FREEIMG_FIF_PPMRAW  = 15,
    FREEIMG_FIF_RAS     = 16,
    FREEIMG_FIF_TARGA   = 17,
    FREEIMG_FIF_TIFF    = 18,
    FREEIMG_FIF_WBMP    = 19,
    FREEIMG_FIF_PSD     = 20,
    FREEIMG_FIF_CUT     = 21,
    FREEIMG_FIF_XBM     = 22,
    FREEIMG_FIF_XPM     = 23,
    FREEIMG_FIF_DDS     = 24,
    FREEIMG_FIF_GIF     = 25,
    FREEIMG_FIF_HDR     = 26,
    FREEIMG_FIF_FAXG3   = 27,
    FREEIMG_FIF_SGI     = 28,
    FREEIMG_FIF_EXR     = 29,
    FREEIMG_FIF_J2K     = 30,
    FREEIMG_FIF_JP2     = 31,
    FREEIMG_FIF_PFM     = 32,
    FREEIMG_FIF_PICT    = 33,
    FREEIMG_FIF_RAW     = 34,
    FREEIMG_FIF_WEBP    = 35,
    FREEIMG_FIF_JXR     = 36,
    FREEIMG_FIF_AVIF    = 37
  );

  TFreeImgType = (
    FREEIMG_TYPE_UNKNOWN = 0,
    FREEIMG_TYPE_BITMAP  = 1,
    FREEIMG_TYPE_UINT16  = 2,
    FREEIMG_TYPE_INT16   = 3,
    FREEIMG_TYPE_UINT32  = 4,
    FREEIMG_TYPE_INT32   = 5,
    FREEIMG_TYPE_FLOAT   = 6,
    FREEIMG_TYPE_DOUBLE  = 7,
    FREEIMG_TYPE_COMPLEX = 8,
    FREEIMG_TYPE_RGB16   = 9,
    FREEIMG_TYPE_RGBA16  = 10,
    FREEIMG_TYPE_RGBF    = 11,
    FREEIMG_TYPE_RGBAF   = 12
  );

  TFreeImgColorType = (
    FREEIMG_COLOR_MINISWHITE = 0,
    FREEIMG_COLOR_MINISBLACK = 1,
    FREEIMG_COLOR_RGB        = 2,
    FREEIMG_COLOR_PALETTE    = 3,
    FREEIMG_COLOR_RGBALPHA   = 4,
    FREEIMG_COLOR_CMYK       = 5
  );

  TFreeImgQuantize = (
    FREEIMG_QUANT_WU  = 0,
    FREEIMG_QUANT_NN  = 1,
    FREEIMG_QUANT_LFP = 2
  );

  TFreeImgDitherAlgo = (
    FREEIMG_DITHER_FS           = 0,
    FREEIMG_DITHER_BAYER4X4     = 1,
    FREEIMG_DITHER_BAYER8X8     = 2,
    FREEIMG_DITHER_CLUSTER6X6   = 3,
    FREEIMG_DITHER_CLUSTER8X8   = 4,
    FREEIMG_DITHER_CLUSTER16X16 = 5,
    FREEIMG_DITHER_BAYER16X16   = 6
  );

  TFreeImgJpegOp = (
    FREEIMG_JPEG_OP_NONE       = 0,
    FREEIMG_JPEG_OP_FLIP_H     = 1,
    FREEIMG_JPEG_OP_FLIP_V     = 2,
    FREEIMG_JPEG_OP_TRANSPOSE  = 3,
    FREEIMG_JPEG_OP_TRANSVERSE = 4,
    FREEIMG_JPEG_OP_ROTATE_90  = 5,
    FREEIMG_JPEG_OP_ROTATE_180 = 6,
    FREEIMG_JPEG_OP_ROTATE_270 = 7
  );

  TFreeImgTmo = (
    FITMO_DRAGO03    = 0,
    FITMO_REINHARD05 = 1,
    FITMO_FATTAL02   = 2
  );

  TFreeImgFilter = (
    FREEIMG_FILTER_BOX        = 0,
    FREEIMG_FILTER_BICUBIC    = 1,
    FREEIMG_FILTER_BILINEAR   = 2,
    FREEIMG_FILTER_BSPLINE    = 3,
    FREEIMG_FILTER_CATMULLROM = 4,
    FREEIMG_FILTER_LANCZOS3   = 5
  );

  TFreeImgBlendMode = (
    FREEIMG_BLEND_NORMAL     = 0,
    FREEIMG_BLEND_MULTIPLY   = 1,
    FREEIMG_BLEND_SCREEN     = 2,
    FREEIMG_BLEND_OVERLAY    = 3,
    FREEIMG_BLEND_DARKEN     = 4,
    FREEIMG_BLEND_LIGHTEN    = 5,
    FREEIMG_BLEND_ADD        = 6,
    FREEIMG_BLEND_DIFFERENCE = 7,
    FREEIMG_BLEND_SOFT_LIGHT = 8
  );

  TFreeImgEdgeMethod = (
    FREEIMG_EDGE_SOBEL     = 0,
    FREEIMG_EDGE_SCHARR    = 1,
    FREEIMG_EDGE_LAPLACIAN = 2,
    FREEIMG_EDGE_CANNY     = 3
  );

  TFreeImgMorphOp = (
    FREEIMG_MORPH_ERODE    = 0,
    FREEIMG_MORPH_DILATE   = 1,
    FREEIMG_MORPH_OPEN     = 2,
    FREEIMG_MORPH_CLOSE    = 3,
    FREEIMG_MORPH_GRADIENT = 4
  );

  TFreeImgPhashAlgo = (
    FREEIMG_PHASH_AHASH = 0,
    FREEIMG_PHASH_DHASH = 1,
    FREEIMG_PHASH_PHASH = 2
  );

  TFreeImgChannel = (
    FREEIMG_CHAN_RGB   = 0,
    FREEIMG_CHAN_RED   = 1,
    FREEIMG_CHAN_GREEN = 2,
    FREEIMG_CHAN_BLUE  = 3,
    FREEIMG_CHAN_ALPHA = 4,
    FREEIMG_CHAN_BLACK = 5,
    FREEIMG_CHAN_REAL  = 6,
    FREEIMG_CHAN_IMAG  = 7,
    FREEIMG_CHAN_MAG   = 8,
    FREEIMG_CHAN_PHASE = 9
  );

  TFreeImgMdType = (
    FREEIMG_MDT_NOTYPE    = 0,
    FREEIMG_MDT_BYTE      = 1,
    FREEIMG_MDT_ASCII     = 2,
    FREEIMG_MDT_SHORT     = 3,
    FREEIMG_MDT_LONG      = 4,
    FREEIMG_MDT_RATIONAL  = 5,
    FREEIMG_MDT_SBYTE     = 6,
    FREEIMG_MDT_UNDEFINED = 7,
    FREEIMG_MDT_SSHORT    = 8,
    FREEIMG_MDT_SLONG     = 9,
    FREEIMG_MDT_SRATIONAL = 10,
    FREEIMG_MDT_FLOAT     = 11,
    FREEIMG_MDT_DOUBLE    = 12,
    FREEIMG_MDT_IFD       = 13,
    FREEIMG_MDT_PALETTE   = 14,
    FREEIMG_MDT_LONG8     = 16,
    FREEIMG_MDT_SLONG8    = 17,
    FREEIMG_MDT_IFD8      = 18
  );

  TFreeImgMdModel = (
    FREEIMG_MD_NODATA         = -1,
    FREEIMG_MD_COMMENTS       = 0,
    FREEIMG_MD_EXIF_MAIN      = 1,
    FREEIMG_MD_EXIF_EXIF      = 2,
    FREEIMG_MD_EXIF_GPS       = 3,
    FREEIMG_MD_EXIF_MAKERNOTE = 4,
    FREEIMG_MD_EXIF_INTEROP   = 5,
    FREEIMG_MD_IPTC           = 6,
    FREEIMG_MD_XMP            = 7,
    FREEIMG_MD_GEOTIFF        = 8,
    FREEIMG_MD_ANIMATION      = 9,
    FREEIMG_MD_CUSTOM         = 10,
    FREEIMG_MD_EXIF_RAW       = 11
  );

  TFreeImgLogLevel = (
    FREEIMG_LOG_INFO    = 0,
    FREEIMG_LOG_VERBOSE = 1,
    FREEIMG_LOG_DEBUG   = 2,
    FREEIMG_LOG_WARNING = 3,
    FREEIMG_LOG_ERROR   = 4
  );

  PFreeImgRgbQuad = ^TFreeImgRgbQuad;
  TFreeImgRgbQuad = record
    Blue: Byte;
    Green: Byte;
    Red: Byte;
    Reserved: Byte;
  end;

  PFreeImgBitmapInfoHeader = ^TFreeImgBitmapInfoHeader;
  TFreeImgBitmapInfoHeader = record
    Size: Cardinal;
    Width: LongInt;
    Height: LongInt;
    Planes: Word;
    BitCount: Word;
    Compression: Cardinal;
    SizeImage: Cardinal;
    XPelsPerMeter: LongInt;
    YPelsPerMeter: LongInt;
    ClrUsed: Cardinal;
    ClrImportant: Cardinal;
  end;

  PFreeImgBitmapInfo = ^TFreeImgBitmapInfo;
  TFreeImgBitmapInfo = record
    Header: TFreeImgBitmapInfoHeader;
    Colors: array[0..0] of TFreeImgRgbQuad;
  end;

  PFreeImgRgbTriple = ^TFreeImgRgbTriple;
  TFreeImgRgbTriple = record
    Blue: Byte;
    Green: Byte;
    Red: Byte;
  end;

  PFreeImgRgb16 = ^TFreeImgRgb16;
  TFreeImgRgb16 = record
    Red: Word;
    Green: Word;
    Blue: Word;
  end;

  PFreeImgRgba16 = ^TFreeImgRgba16;
  TFreeImgRgba16 = record
    Red: Word;
    Green: Word;
    Blue: Word;
    Alpha: Word;
  end;

  PFreeImgRgbF = ^TFreeImgRgbF;
  TFreeImgRgbF = record
    Red: Single;
    Green: Single;
    Blue: Single;
  end;

  PFreeImgRgbaF = ^TFreeImgRgbaF;
  TFreeImgRgbaF = record
    Red: Single;
    Green: Single;
    Blue: Single;
    Alpha: Single;
  end;

  PFreeImgIccProfile = ^TFreeImgIccProfile;
  TFreeImgIccProfile = record
    Flags: Word;
    Size: Cardinal;
    Data: Pointer;
  end;

  TFreeImgReadProc  = function(Buffer: Pointer; Size, Count: Cardinal; Handle: TFreeImgHandle): Cardinal; cdecl;
  TFreeImgWriteProc = function(Buffer: Pointer; Size, Count: Cardinal; Handle: TFreeImgHandle): Cardinal; cdecl;
  TFreeImgSeekProc  = function(Handle: TFreeImgHandle; Offset: TC_Long; Origin: Integer): Integer; cdecl;
  TFreeImgTellProc  = function(Handle: TFreeImgHandle): TC_Long; cdecl;

  PFreeImgIO = ^TFreeImgIO;
  TFreeImgIO = record
    ReadProc: TFreeImgReadProc;
    WriteProc: TFreeImgWriteProc;
    SeekProc: TFreeImgSeekProc;
    TellProc: TFreeImgTellProc;
  end;

  TFreeImgLogFn = procedure(Fif: Integer; Level: TFreeImgLogLevel; Msg: PAnsiChar; UserCtx: Pointer); cdecl;
  TFreeImgPrefetchCb = procedure(Key: PAnsiChar; Dib: PFreeImgBitmap; Success: Integer; UserCtx: Pointer); cdecl;

  PFreeImgGpsInfo = ^TFreeImgGpsInfo;
  TFreeImgGpsInfo = record
    HasLatLon: Integer;
    Latitude: Double;
    Longitude: Double;
    HasAltitude: Integer;
    Altitude: Double;
    HasTimestamp: Integer;
    Year: Integer;
    Month: Integer;
    Day: Integer;
    Hour: Integer;
    Minute: Integer;
    Second: Double;
    HasImgDirection: Integer;
    ImgDirection: Double;
    ImgDirectionRef: AnsiChar;
    HasSpeed: Integer;
    SpeedKmh: Double;
    HasTrack: Integer;
    Track: Double;
    TrackRef: AnsiChar;
    HasDop: Integer;
    Dop: Double;
    HasHError: Integer;
    HPositioningError: Double;
    Satellites: array[0..63] of AnsiChar;
    MapDatum: array[0..63] of AnsiChar;
    ProcessingMethod: array[0..63] of AnsiChar;
  end;

  PFreeImgCacheStats = ^TFreeImgCacheStats;
  TFreeImgCacheStats = record
    EntryCount: TSizeT;
    MaxEntries: TSizeT;
    BytesUsed: TSizeT;
    MaxBytes: TSizeT;
    Hits: UInt64;
    Misses: UInt64;
    Evictions: UInt64;
  end;

  PFreeImgPrefetchStats = ^TFreeImgPrefetchStats;
  TFreeImgPrefetchStats = record
    Submitted: UInt64;
    Completed: UInt64;
    SkippedCached: UInt64;
    Cancelled: UInt64;
    Failed: UInt64;
    InFlight: TSizeT;
  end;

{ ============================================================================
  Library Lifecycle, Allocator, Logging & Threads
  ============================================================================ }
procedure freeimg_init(LoadLocalPluginsOnly: Integer); cdecl; external FREEIMG_DLL;
procedure freeimg_shutdown; cdecl; external FREEIMG_DLL;
function  freeimg_get_name: PAnsiChar; cdecl; external FREEIMG_DLL;
function  freeimg_get_version: PAnsiChar; cdecl; external FREEIMG_DLL;
function  freeimg_get_copyright_message: PAnsiChar; cdecl; external FREEIMG_DLL;
function  freeimg_is_little_endian: Integer; cdecl; external FREEIMG_DLL;

procedure freeimg_alloc_init; cdecl; external FREEIMG_DLL;
procedure freeimg_alloc_reset; cdecl; external FREEIMG_DLL;
function  freeimg_alloc_is_custom: Integer; cdecl; external FREEIMG_DLL;
function  freeimg_aligned_malloc(Size, Alignment: TSizeT): Pointer; cdecl; external FREEIMG_DLL;
procedure freeimg_aligned_free(Ptr: Pointer); cdecl; external FREEIMG_DLL;
procedure freeimg_mem_free(Ptr: Pointer); cdecl; external FREEIMG_DLL;

procedure freeimg_log_set_callback(Fn: TFreeImgLogFn; UserCtx: Pointer); cdecl; external FREEIMG_DLL;
procedure freeimg_log_set_level(MinLevel: TFreeImgLogLevel); cdecl; external FREEIMG_DLL;
function  freeimg_log_get_level: TFreeImgLogLevel; cdecl; external FREEIMG_DLL;
procedure freeimg_log_puts(Fif: Integer; Level: TFreeImgLogLevel; Msg: PAnsiChar); cdecl; external FREEIMG_DLL;

function  freeimg_cpu_count: Cardinal; cdecl; external FREEIMG_DLL;
procedure freeimg_sleep_ms(Ms: TC_ULong); cdecl; external FREEIMG_DLL;
procedure freeimg_set_thread_count(NumThreads: Cardinal); cdecl; external FREEIMG_DLL;
function  freeimg_get_thread_count: Cardinal; cdecl; external FREEIMG_DLL;
function  freeimg_get_threadpool: PFreeImgThreadPool; cdecl; external FREEIMG_DLL;

{ ============================================================================
  I/O, Opaque void* Handles, Memory Streams & Zero-Copy FileMap
  ============================================================================ }
procedure freeimg_set_default_io(IO: PFreeImgIO); cdecl; external FREEIMG_DLL;
procedure freeimg_set_memory_io(IO: PFreeImgIO); cdecl; external FREEIMG_DLL;
procedure freeimg_set_mmap_io(IO: PFreeImgIO); cdecl; external FREEIMG_DLL;
procedure freeimg_set_custom_io(IO: PFreeImgIO; R: TFreeImgReadProc; W: TFreeImgWriteProc;
                                S: TFreeImgSeekProc; T: TFreeImgTellProc); cdecl; external FREEIMG_DLL;

function  freeimg_open_handle(Filename, Mode: PAnsiChar): Pointer; cdecl; external FREEIMG_DLL;
function  freeimg_open_handle_w(Filename, Mode: PWideChar): Pointer; cdecl; external FREEIMG_DLL;
function  freeimg_create_handle(Filename: PAnsiChar): Pointer; cdecl; external FREEIMG_DLL;
function  freeimg_create_handle_w(Filename: PWideChar): Pointer; cdecl; external FREEIMG_DLL;
function  freeimg_close_handle(Handle: Pointer): Integer; cdecl; external FREEIMG_DLL;

function  freeimg_open_memory(Data: PByte; SizeInBytes: Cardinal): PFreeImgMemory; cdecl; external FREEIMG_DLL;
procedure freeimg_close_memory(Stream: PFreeImgMemory); cdecl; external FREEIMG_DLL;
function  freeimg_tell_memory(Stream: PFreeImgMemory): TC_Long; cdecl; external FREEIMG_DLL;
function  freeimg_seek_memory(Stream: PFreeImgMemory; Offset: TC_Long; Origin: Integer): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_acquire_memory(Stream: PFreeImgMemory; out Data: PByte; out SizeInBytes: Cardinal): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_read_memory(Buffer: Pointer; Size, Count: Cardinal; Stream: PFreeImgMemory): Cardinal; cdecl; external FREEIMG_DLL;
function  freeimg_write_memory(Buffer: Pointer; Size, Count: Cardinal; Stream: PFreeImgMemory): Cardinal; cdecl; external FREEIMG_DLL;

function  freeimg_mopen(Path: PAnsiChar): PFreeImgFileMap; cdecl; external FREEIMG_DLL;
function  freeimg_mopen_w(Path: PWideChar): PFreeImgFileMap; cdecl; external FREEIMG_DLL;
function  freeimg_mopen_mem(Data: Pointer; Size: TSizeT): PFreeImgFileMap; cdecl; external FREEIMG_DLL;
procedure freeimg_mclose(Fm: PFreeImgFileMap); cdecl; external FREEIMG_DLL;
function  freeimg_mdata(Fm: PFreeImgFileMap): PByte; cdecl; external FREEIMG_DLL;
function  freeimg_msize(Fm: PFreeImgFileMap): TSizeT; cdecl; external FREEIMG_DLL;
function  freeimg_mtell(Fm: PFreeImgFileMap): TSizeT; cdecl; external FREEIMG_DLL;
function  freeimg_mseek(Fm: PFreeImgFileMap; Offset: TC_Long; Origin: Integer): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_mread(Dst: Pointer; Size, Count: TSizeT; Fm: PFreeImgFileMap): TSizeT; cdecl; external FREEIMG_DLL;

{ ============================================================================
  Bitmap Allocation, Accessors, Transparency & ICC
  ============================================================================ }
function  freeimg_allocate(Width, Height, Bpp: Integer; RedMask, GreenMask, BlueMask: Cardinal): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_allocate_t(ImgType: TFreeImgType; Width, Height, Bpp: Integer; RedMask, GreenMask, BlueMask: Cardinal): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_clone(Dib: PFreeImgBitmap): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
procedure freeimg_unload(Dib: PFreeImgBitmap); cdecl; external FREEIMG_DLL;
function  freeimg_has_pixels(Dib: PFreeImgBitmap): Integer; cdecl; external FREEIMG_DLL;

function  freeimg_get_image_type(Dib: PFreeImgBitmap): TFreeImgType; cdecl; external FREEIMG_DLL;
function  freeimg_get_color_type(Dib: PFreeImgBitmap): TFreeImgColorType; cdecl; external FREEIMG_DLL;
function  freeimg_get_bits(Dib: PFreeImgBitmap): PByte; cdecl; external FREEIMG_DLL;
function  freeimg_get_scanline(Dib: PFreeImgBitmap; Scanline: Integer): PByte; cdecl; external FREEIMG_DLL;
function  freeimg_get_colors_used(Dib: PFreeImgBitmap): Cardinal; cdecl; external FREEIMG_DLL;
function  freeimg_get_bpp(Dib: PFreeImgBitmap): Cardinal; cdecl; external FREEIMG_DLL;
function  freeimg_get_width(Dib: PFreeImgBitmap): Cardinal; cdecl; external FREEIMG_DLL;
function  freeimg_get_height(Dib: PFreeImgBitmap): Cardinal; cdecl; external FREEIMG_DLL;
function  freeimg_get_line(Dib: PFreeImgBitmap): Cardinal; cdecl; external FREEIMG_DLL;
function  freeimg_get_pitch(Dib: PFreeImgBitmap): Cardinal; cdecl; external FREEIMG_DLL;
function  freeimg_get_dib_size(Dib: PFreeImgBitmap): Cardinal; cdecl; external FREEIMG_DLL;
function  freeimg_get_memory_size(Dib: PFreeImgBitmap): TSizeT; cdecl; external FREEIMG_DLL;
function  freeimg_get_palette(Dib: PFreeImgBitmap): PFreeImgRgbQuad; cdecl; external FREEIMG_DLL;
function  freeimg_get_dots_per_meter_x(Dib: PFreeImgBitmap): Cardinal; cdecl; external FREEIMG_DLL;
function  freeimg_get_dots_per_meter_y(Dib: PFreeImgBitmap): Cardinal; cdecl; external FREEIMG_DLL;
procedure freeimg_set_dots_per_meter_x(Dib: PFreeImgBitmap; Res: Cardinal); cdecl; external FREEIMG_DLL;
procedure freeimg_set_dots_per_meter_y(Dib: PFreeImgBitmap; Res: Cardinal); cdecl; external FREEIMG_DLL;
function  freeimg_get_info_header(Dib: PFreeImgBitmap): PFreeImgBitmapInfoHeader; cdecl; external FREEIMG_DLL;
function  freeimg_get_info(Dib: PFreeImgBitmap): PFreeImgBitmapInfo; cdecl; external FREEIMG_DLL;
function  freeimg_is_transparent(Dib: PFreeImgBitmap): Integer; cdecl; external FREEIMG_DLL;
procedure freeimg_set_transparent(Dib: PFreeImgBitmap; Enabled: Integer); cdecl; external FREEIMG_DLL;
function  freeimg_get_pixel_color(Dib: PFreeImgBitmap; X, Y: Cardinal; out Value: TFreeImgRgbQuad): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_set_pixel_color(Dib: PFreeImgBitmap; X, Y: Cardinal; const Value: TFreeImgRgbQuad): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_get_pixel_index(Dib: PFreeImgBitmap; X, Y: Cardinal; out Value: Byte): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_set_pixel_index(Dib: PFreeImgBitmap; X, Y: Cardinal; const Value: Byte): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_lookup_x11_color(ColorName: PAnsiChar; out R, G, B: Byte): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_lookup_svg_color(ColorName: PAnsiChar; out R, G, B: Byte): Integer; cdecl; external FREEIMG_DLL;

{ ============================================================================
  Plugins, Detection, Load & Save (Narrow, Wide, Opaque Handle, Memory, MMap)
  ============================================================================ }
function  freeimg_get_fif_count: Integer; cdecl; external FREEIMG_DLL;
function  freeimg_get_fif_from_format(Format: PAnsiChar): TFreeImgFormat; cdecl; external FREEIMG_DLL;
function  freeimg_get_fif_from_mime(Mime: PAnsiChar): TFreeImgFormat; cdecl; external FREEIMG_DLL;
function  freeimg_get_format_from_fif(Fif: TFreeImgFormat): PAnsiChar; cdecl; external FREEIMG_DLL;
function  freeimg_get_fif_extension_list(Fif: TFreeImgFormat): PAnsiChar; cdecl; external FREEIMG_DLL;
function  freeimg_get_fif_description(Fif: TFreeImgFormat): PAnsiChar; cdecl; external FREEIMG_DLL;
function  freeimg_get_fif_mime_type(Fif: TFreeImgFormat): PAnsiChar; cdecl; external FREEIMG_DLL;
function  freeimg_get_fif_from_filename(Filename: PAnsiChar): TFreeImgFormat; cdecl; external FREEIMG_DLL;
function  freeimg_get_fif_from_filename_w(Filename: PWideChar): TFreeImgFormat; cdecl; external FREEIMG_DLL;
function  freeimg_fif_supports_reading(Fif: TFreeImgFormat): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_fif_supports_writing(Fif: TFreeImgFormat): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_fif_supports_export_bpp(Fif: TFreeImgFormat; Bpp: Integer): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_fif_supports_export_type(Fif: TFreeImgFormat; ImgType: TFreeImgType): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_fif_supports_icc_profiles(Fif: TFreeImgFormat): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_fif_supports_no_pixels(Fif: TFreeImgFormat): Integer; cdecl; external FREEIMG_DLL;

function  freeimg_get_file_type(Filename: PAnsiChar; Size: Integer): TFreeImgFormat; cdecl; external FREEIMG_DLL;
function  freeimg_get_file_type_w(Filename: PWideChar; Size: Integer): TFreeImgFormat; cdecl; external FREEIMG_DLL;
function  freeimg_get_file_type_from_handle(IO: PFreeImgIO; Handle: TFreeImgHandle; Size: Integer): TFreeImgFormat; cdecl; external FREEIMG_DLL;
function  freeimg_get_file_type_from_memory(Stream: PFreeImgMemory; Size: Integer): TFreeImgFormat; cdecl; external FREEIMG_DLL;
function  freeimg_get_file_type_from_mmap(Fm: PFreeImgFileMap; Size: Integer): TFreeImgFormat; cdecl; external FREEIMG_DLL;

function  freeimg_validate(Fif: TFreeImgFormat; Filename: PAnsiChar): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_validate_w(Fif: TFreeImgFormat; Filename: PWideChar): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_validate_from_memory(Fif: TFreeImgFormat; Stream: PFreeImgMemory): Integer; cdecl; external FREEIMG_DLL;

function  freeimg_load(Fif: TFreeImgFormat; Filename: PAnsiChar; Flags: Integer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_load_w(Fif: TFreeImgFormat; Filename: PWideChar; Flags: Integer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_load_auto(Filename: PAnsiChar; Flags: Integer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_load_auto_w(Filename: PWideChar; Flags: Integer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_load_from_handle(Fif: TFreeImgFormat; IO: PFreeImgIO; Handle: TFreeImgHandle; Flags: Integer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_load_from_memory(Fif: TFreeImgFormat; Stream: PFreeImgMemory; Flags: Integer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_load_from_mmap(Fif: TFreeImgFormat; Fm: PFreeImgFileMap; Flags: Integer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;

function  freeimg_save(Fif: TFreeImgFormat; Dib: PFreeImgBitmap; Filename: PAnsiChar; Flags: Integer): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_save_w(Fif: TFreeImgFormat; Dib: PFreeImgBitmap; Filename: PWideChar; Flags: Integer): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_save_to_handle(Fif: TFreeImgFormat; Dib: PFreeImgBitmap; IO: PFreeImgIO; Handle: TFreeImgHandle; Flags: Integer): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_save_to_memory(Fif: TFreeImgFormat; Dib: PFreeImgBitmap; Stream: PFreeImgMemory; Flags: Integer): Integer; cdecl; external FREEIMG_DLL;

{ ============================================================================
  Multi-Page Bitmaps
  ============================================================================ }
function  freeimg_open_multibitmap(Fif: TFreeImgFormat; Filename: PAnsiChar;
                                   CreateNew, ReadOnly, KeepCache, Flags: Integer): PFreeImgMultiBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_open_multibitmap_w(Fif: TFreeImgFormat; Filename: PWideChar;
                                     CreateNew, ReadOnly, KeepCache, Flags: Integer): PFreeImgMultiBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_close_multibitmap(Bitmap: PFreeImgMultiBitmap; Flags: Integer): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_get_page_count(Bitmap: PFreeImgMultiBitmap): Integer; cdecl; external FREEIMG_DLL;
procedure freeimg_append_page(Bitmap: PFreeImgMultiBitmap; Data: PFreeImgBitmap); cdecl; external FREEIMG_DLL;
function  freeimg_lock_page(Bitmap: PFreeImgMultiBitmap; Page: Integer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
procedure freeimg_unlock_page(Bitmap: PFreeImgMultiBitmap; Data: PFreeImgBitmap; Changed: Integer); cdecl; external FREEIMG_DLL;

{ ============================================================================
  Metadata, EXIF 2.32 & GPS Geotagging
  ============================================================================ }
function  freeimg_create_tag: PFreeImgTag; cdecl; external FREEIMG_DLL;
procedure freeimg_delete_tag(Tag: PFreeImgTag); cdecl; external FREEIMG_DLL;
function  freeimg_get_tag_key(Tag: PFreeImgTag): PAnsiChar; cdecl; external FREEIMG_DLL;
function  freeimg_get_tag_description(Tag: PFreeImgTag): PAnsiChar; cdecl; external FREEIMG_DLL;
function  freeimg_get_tag_id(Tag: PFreeImgTag): Word; cdecl; external FREEIMG_DLL;
function  freeimg_get_tag_type(Tag: PFreeImgTag): TFreeImgMdType; cdecl; external FREEIMG_DLL;
function  freeimg_get_tag_count(Tag: PFreeImgTag): Cardinal; cdecl; external FREEIMG_DLL;
function  freeimg_get_tag_length(Tag: PFreeImgTag): Cardinal; cdecl; external FREEIMG_DLL;
function  freeimg_get_tag_value(Tag: PFreeImgTag): Pointer; cdecl; external FREEIMG_DLL;
function  freeimg_find_first_metadata(Model: TFreeImgMdModel; Dib: PFreeImgBitmap; out Tag: PFreeImgTag): PFreeImgMdIter; cdecl; external FREEIMG_DLL;
function  freeimg_find_next_metadata(Iter: PFreeImgMdIter; out Tag: PFreeImgTag): Integer; cdecl; external FREEIMG_DLL;
procedure freeimg_find_close_metadata(Iter: PFreeImgMdIter); cdecl; external FREEIMG_DLL;
function  freeimg_get_metadata(Model: TFreeImgMdModel; Dib: PFreeImgBitmap; Key: PAnsiChar; out Tag: PFreeImgTag): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_set_metadata(Model: TFreeImgMdModel; Dib: PFreeImgBitmap; Key: PAnsiChar; Tag: PFreeImgTag): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_set_metadata_key_value(Model: TFreeImgMdModel; Dib: PFreeImgBitmap; Key, Value: PAnsiChar): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_get_metadata_count(Model: TFreeImgMdModel; Dib: PFreeImgBitmap): Cardinal; cdecl; external FREEIMG_DLL;
function  freeimg_clone_metadata(Dst, Src: PFreeImgBitmap): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_tag_to_string_buf(Model: TFreeImgMdModel; Tag: PFreeImgTag; Make: PAnsiChar; Dst: PAnsiChar; DstSize: TSizeT): TSizeT; cdecl; external FREEIMG_DLL;

function  freeimg_gps_dms_to_deg(Deg, Min, Sec: Double; Ref: AnsiChar): Double; cdecl; external FREEIMG_DLL;
procedure freeimg_gps_deg_to_dms(DecimalDeg: Double; IsLatitude: Integer; out Deg, Min, Sec: Double; out Ref: AnsiChar); cdecl; external FREEIMG_DLL;
function  freeimg_gps_get(Dib: PFreeImgBitmap; out Info: TFreeImgGpsInfo): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_gps_set(Dib: PFreeImgBitmap; Info: PFreeImgGpsInfo): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_gps_get_coords(Dib: PFreeImgBitmap; out LatDeg, LonDeg, AltM: Double; out HasAlt: Integer): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_gps_set_coords(Dib: PFreeImgBitmap; LatDeg, LonDeg, AltM: Double; HasAlt: Integer): Integer; cdecl; external FREEIMG_DLL;
procedure freeimg_gps_clear(Dib: PFreeImgBitmap); cdecl; external FREEIMG_DLL;
function  freeimg_gps_format(Info: PFreeImgGpsInfo; Buf: PAnsiChar; BufSize: TSizeT): TSizeT; cdecl; external FREEIMG_DLL;

{ ============================================================================
  Conversions, Quantizers, Dithering, HDR Tone Mapping & Toolkit
  ============================================================================ }
function  freeimg_convert_to_8bits(Dib: PFreeImgBitmap): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_convert_to_greyscale(Dib: PFreeImgBitmap): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_convert_to_24bits(Dib: PFreeImgBitmap): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_convert_to_32bits(Dib: PFreeImgBitmap): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_convert_to_rgbf(Dib: PFreeImgBitmap): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_convert_to_rgbaf(Dib: PFreeImgBitmap): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_convert_to_standard_type(Src: PFreeImgBitmap; ScaleLinear: Integer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_convert_to_type(Src: PFreeImgBitmap; DstType: TFreeImgType; ScaleLinear: Integer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;

function  freeimg_threshold(Dib: PFreeImgBitmap; T: Byte): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_dither(Dib: PFreeImgBitmap; Algo: TFreeImgDitherAlgo): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_color_quantize(Dib: PFreeImgBitmap; Algo: TFreeImgQuantize): PFreeImgBitmap; cdecl; external FREEIMG_DLL;

function  freeimg_tmo_drago03(Src: PFreeImgBitmap; Gamma, Exposure: Double): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_tmo_reinhard05(Src: PFreeImgBitmap; Intensity, Contrast: Double): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_tmo_fattal02(Src: PFreeImgBitmap; ColorSat, Attenuation: Double): PFreeImgBitmap; cdecl; external FREEIMG_DLL;

function  freeimg_rescale(Dib: PFreeImgBitmap; DstW, DstH: Integer; Filter: TFreeImgFilter): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_make_thumbnail(Dib: PFreeImgBitmap; MaxPixelSize, Convert: Integer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_rotate(Dib: PFreeImgBitmap; Angle: Double; BkColor: Pointer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_flip_horizontal(Dib: PFreeImgBitmap): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_flip_vertical(Dib: PFreeImgBitmap): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_adjust_gamma(Dib: PFreeImgBitmap; Gamma: Double): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_adjust_brightness(Dib: PFreeImgBitmap; Pct: Double): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_adjust_contrast(Dib: PFreeImgBitmap; Pct: Double): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_invert(Dib: PFreeImgBitmap): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_copy(Dib: PFreeImgBitmap; Left, Top, Right, Bottom: Integer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_paste(Dst, Src: PFreeImgBitmap; Left, Top, Alpha: Integer): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_jpeg_transform_w(SrcFile, DstFile: PWideChar; Operation: TFreeImgJpegOp; Perfect: Integer): Integer; cdecl; external FREEIMG_DLL;

{ ============================================================================
  Viewer Essentials, Spatial Filters, Color Grading, Transforms & 2D Drawing
  ============================================================================ }
function  freeimg_apply_exif_orientation(Dib: PFreeImgBitmap): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_unpremultiply_alpha(Dib: PFreeImgBitmap): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_auto_crop(Dib: PFreeImgBitmap; BgColor: PFreeImgRgbQuad; Tolerance: Integer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_blend(Dst, Src: PFreeImgBitmap; Left, Top: Integer; Mode: TFreeImgBlendMode; Opacity: Double): Integer; cdecl; external FREEIMG_DLL;

function  freeimg_blur_gaussian(Dib: PFreeImgBitmap; Sigma: Double): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_blur_box(Dib: PFreeImgBitmap; Radius: Integer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_unsharp_mask(Dib: PFreeImgBitmap; Sigma, Amount: Double; Threshold: Integer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_sharpen(Dib: PFreeImgBitmap; Amount: Double): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_median_filter(Dib: PFreeImgBitmap; Radius: Integer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_bilateral_filter(Dib: PFreeImgBitmap; SigmaSpatial, SigmaRange: Double): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_convolve(Dib: PFreeImgBitmap; Kernel: PDouble; Kw, Kh: Integer; Divisor, Bias: Double): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_edge_detect(Dib: PFreeImgBitmap; Method: TFreeImgEdgeMethod): PFreeImgBitmap; cdecl; external FREEIMG_DLL;

function  freeimg_adjust_hsl(Dib: PFreeImgBitmap; HueDeg, SatPct, LightPct: Double): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_adjust_vibrance(Dib: PFreeImgBitmap; Amount: Double): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_adjust_white_balance(Dib: PFreeImgBitmap; Temp, Tint: Double): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_auto_white_balance(Dib: PFreeImgBitmap): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_auto_levels(Dib: PFreeImgBitmap; ClipPct: Double): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_equalize_histogram(Dib: PFreeImgBitmap): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_clahe(Dib: PFreeImgBitmap; ClipLimit: Double; TileSize: Integer): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_color_matrix(Dib: PFreeImgBitmap; Matrix20: PDouble): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_sepia(Dib: PFreeImgBitmap; Strength: Double): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_posterize(Dib: PFreeImgBitmap; Levels: Integer): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_vignette(Dib: PFreeImgBitmap; Strength, Radius: Double): Integer; cdecl; external FREEIMG_DLL;

function  freeimg_affine_transform(Dib: PFreeImgBitmap; Matrix6: PDouble; DstW, DstH: Integer; Filter: TFreeImgFilter; BkColor: Pointer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_perspective_transform(Dib: PFreeImgBitmap; Homography9: PDouble; DstW, DstH: Integer; Filter: TFreeImgFilter; BkColor: Pointer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_morph(Dib: PFreeImgBitmap; Op: TFreeImgMorphOp; Radius: Integer): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_threshold_otsu(Dib: PFreeImgBitmap; OutThreshold: PByte): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_threshold_adaptive(Dib: PFreeImgBitmap; BlockSize: Integer; COffset: Double): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
function  freeimg_compare_psnr(A, B: PFreeImgBitmap): Double; cdecl; external FREEIMG_DLL;
function  freeimg_compare_ssim(A, B: PFreeImgBitmap): Double; cdecl; external FREEIMG_DLL;
function  freeimg_perceptual_hash(Dib: PFreeImgBitmap; Algo: TFreeImgPhashAlgo): UInt64; cdecl; external FREEIMG_DLL;
function  freeimg_phash_distance(HashA, HashB: UInt64): Integer; cdecl; external FREEIMG_DLL;

function  freeimg_draw_line(Dib: PFreeImgBitmap; X0, Y0, X1, Y1: Integer; Color: PFreeImgRgbQuad; Thickness, AntiAliased: Integer): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_draw_rect(Dib: PFreeImgBitmap; Left, Top, Right, Bottom: Integer; Color: PFreeImgRgbQuad; Thickness, Filled: Integer): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_draw_circle(Dib: PFreeImgBitmap; Cx, Cy, Radius: Integer; Color: PFreeImgRgbQuad; Thickness, Filled, AntiAliased: Integer): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_draw_ellipse(Dib: PFreeImgBitmap; Cx, Cy, Rx, Ry: Integer; Color: PFreeImgRgbQuad; Thickness, Filled, AntiAliased: Integer): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_flood_fill(Dib: PFreeImgBitmap; SeedX, SeedY: Integer; FillColor: PFreeImgRgbQuad; Tolerance: Integer): Integer; cdecl; external FREEIMG_DLL;

function  freeimg_half_to_float(H: Word): Single; cdecl; external FREEIMG_DLL;
function  freeimg_float_to_half(F: Single): Word; cdecl; external FREEIMG_DLL;
function  freeimg_zlib_compress(Target: PByte; TargetSize: Cardinal; Src: PByte; SrcSize: Cardinal): Cardinal; cdecl; external FREEIMG_DLL;
function  freeimg_zlib_uncompress(Target: PByte; TargetSize: Cardinal; Src: PByte; SrcSize: Cardinal): Cardinal; cdecl; external FREEIMG_DLL;
function  freeimg_zlib_gzip(Target: PByte; TargetSize: Cardinal; Src: PByte; SrcSize: Cardinal): Cardinal; cdecl; external FREEIMG_DLL;
function  freeimg_zlib_gunzip(Target: PByte; TargetSize: Cardinal; Src: PByte; SrcSize: Cardinal): Cardinal; cdecl; external FREEIMG_DLL;
function  freeimg_zlib_crc32(Crc: Cardinal; Src: PByte; SrcSize: Cardinal): Cardinal; cdecl; external FREEIMG_DLL;

{ ============================================================================
  Thread-Safe LRU Image Cache & Background Slider Prefetcher
  ============================================================================ }
function  freeimg_cache_create(MaxEntries, MaxBytes: TSizeT): PFreeImgCache; cdecl; external FREEIMG_DLL;
procedure freeimg_cache_destroy(Cache: PFreeImgCache); cdecl; external FREEIMG_DLL;
function  freeimg_cache_put_w(Cache: PFreeImgCache; Key: PWideChar; Dib: PFreeImgBitmap; TakeOwn: Integer): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_cache_acquire_w(Cache: PFreeImgCache; Key: PWideChar): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
procedure freeimg_cache_release(Cache: PFreeImgCache; Dib: PFreeImgBitmap); cdecl; external FREEIMG_DLL;
function  freeimg_cache_contains_w(Cache: PFreeImgCache; Key: PWideChar): Integer; cdecl; external FREEIMG_DLL;
procedure freeimg_cache_clear(Cache: PFreeImgCache); cdecl; external FREEIMG_DLL;
procedure freeimg_cache_get_stats(Cache: PFreeImgCache; out Stats: TFreeImgCacheStats); cdecl; external FREEIMG_DLL;

function  freeimg_prefetch_create(Cache: PFreeImgCache; Pool: PFreeImgThreadPool;
                                  MaxThumbDim: Cardinal; LoadFlags: Integer): PFreeImgPrefetch; cdecl; external FREEIMG_DLL;
procedure freeimg_prefetch_destroy(Pf: PFreeImgPrefetch); cdecl; external FREEIMG_DLL;
function  freeimg_prefetch_get_cache(Pf: PFreeImgPrefetch): PFreeImgCache; cdecl; external FREEIMG_DLL;
function  freeimg_prefetch_request_w(Pf: PFreeImgPrefetch; Filename: PWideChar): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_prefetch_set_window_w(Pf: PFreeImgPrefetch; Filenames: PPWideChar;
                                        Count, CurrentIndex, LookBehind, LookAhead: TSizeT): Integer; cdecl; external FREEIMG_DLL;
function  freeimg_prefetch_get_or_load_w(Pf: PFreeImgPrefetch; Filename: PWideChar): PFreeImgBitmap; cdecl; external FREEIMG_DLL;
procedure freeimg_prefetch_cancel_pending(Pf: PFreeImgPrefetch); cdecl; external FREEIMG_DLL;
procedure freeimg_prefetch_wait_idle(Pf: PFreeImgPrefetch); cdecl; external FREEIMG_DLL;
procedure freeimg_prefetch_get_stats(Pf: PFreeImgPrefetch; out Stats: TFreeImgPrefetchStats); cdecl; external FREEIMG_DLL;

{ ============================================================================
  Structured Procedural Helper Namespace (Unicode String-Friendly)
  ============================================================================ }
type
  TFreeImg = class
  public
    class function Version: string; static;
    class function LoadAuto(const FileName: string; Flags: Integer = 0): PFreeImgBitmap; static;
    class function Save(Fif: TFreeImgFormat; Dib: PFreeImgBitmap;
                        const FileName: string; Flags: Integer = 0): Boolean; static;
    class function FormatGps(const Info: TFreeImgGpsInfo): string; static;
  end;

implementation

class function TFreeImg.Version: string;
begin
  Result := string(AnsiString(freeimg_get_version));
end;

class function TFreeImg.LoadAuto(const FileName: string; Flags: Integer): PFreeImgBitmap;
var
  W: UnicodeString;
begin
  W := UnicodeString(FileName);
  Result := freeimg_load_auto_w(PWideChar(W), Flags);
end;

class function TFreeImg.Save(Fif: TFreeImgFormat; Dib: PFreeImgBitmap;
                             const FileName: string; Flags: Integer): Boolean;
var
  W: UnicodeString;
begin
  W := UnicodeString(FileName);
  Result := freeimg_save_w(Fif, Dib, PWideChar(W), Flags) <> 0;
end;

class function TFreeImg.FormatGps(const Info: TFreeImgGpsInfo): string;
var
  Buf: array[0..127] of AnsiChar;
begin
  Buf[0] := #0;
  freeimg_gps_format(@Info, @Buf[0], SizeOf(Buf));
  Result := string(AnsiString(PAnsiChar(@Buf[0])));
end;

end.
