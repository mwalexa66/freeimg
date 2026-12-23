{===============================================================================
  MIT License
  Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)

  freeimg_dyn.pas - Runtime Dynamic LoadLibrary Wrapper for freeimg 1.0.0

  Loads freeimg.dll (Windows) or libfreeimg.so (POSIX) on demand via
  LoadFreeImg / UnloadFreeImg so GUI applications can gracefully specify a
  custom DLL path or handle a missing binary without OS loader failure.
===============================================================================}
unit freeimg_dyn;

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
  SysUtils, DynLibs, freeimg;
{$ELSE}
  {$IF CompilerVersion >= 23.0}
  Winapi.Windows, System.SysUtils, freeimg;
  {$ELSE}
  Windows, SysUtils, freeimg;
  {$IFEND}
{$ENDIF}

type
  Tfi_init               = procedure(LoadLocalPluginsOnly: Integer); cdecl;
  Tfi_shutdown           = procedure; cdecl;
  Tfi_get_name           = function: PAnsiChar; cdecl;
  Tfi_get_version        = function: PAnsiChar; cdecl;
  Tfi_get_fif_count      = function: Integer; cdecl;
  Tfi_allocate           = function(W, H, Bpp: Integer; RM, GM, BM: Cardinal): PFreeImgBitmap; cdecl;
  Tfi_unload             = procedure(Dib: PFreeImgBitmap); cdecl;
  Tfi_get_width          = function(Dib: PFreeImgBitmap): Cardinal; cdecl;
  Tfi_get_height         = function(Dib: PFreeImgBitmap): Cardinal; cdecl;
  Tfi_get_bpp            = function(Dib: PFreeImgBitmap): Cardinal; cdecl;
  Tfi_get_scanline       = function(Dib: PFreeImgBitmap; Y: Integer): PByte; cdecl;
  Tfi_load_auto_w        = function(Filename: PWideChar; Flags: Integer): PFreeImgBitmap; cdecl;
  Tfi_save_w             = function(Fif: TFreeImgFormat; Dib: PFreeImgBitmap; Filename: PWideChar; Flags: Integer): Integer; cdecl;
  Tfi_rescale            = function(Dib: PFreeImgBitmap; W, H: Integer; Flt: TFreeImgFilter): PFreeImgBitmap; cdecl;
  Tfi_gps_set_coords     = function(Dib: PFreeImgBitmap; Lat, Lon, Alt: Double; HasAlt: Integer): Integer; cdecl;
  Tfi_gps_get_coords     = function(Dib: PFreeImgBitmap; out Lat, Lon, Alt: Double; out HasAlt: Integer): Integer; cdecl;

var
  fi_init:           Tfi_init = nil;
  fi_shutdown:       Tfi_shutdown = nil;
  fi_get_name:       Tfi_get_name = nil;
  fi_get_version:    Tfi_get_version = nil;
  fi_get_fif_count:  Tfi_get_fif_count = nil;
  fi_allocate:       Tfi_allocate = nil;
  fi_unload:         Tfi_unload = nil;
  fi_get_width:      Tfi_get_width = nil;
  fi_get_height:     Tfi_get_height = nil;
  fi_get_bpp:        Tfi_get_bpp = nil;
  fi_get_scanline:   Tfi_get_scanline = nil;
  fi_load_auto_w:    Tfi_load_auto_w = nil;
  fi_save_w:         Tfi_save_w = nil;
  fi_rescale:        Tfi_rescale = nil;
  fi_gps_set_coords: Tfi_gps_set_coords = nil;
  fi_gps_get_coords: Tfi_gps_get_coords = nil;

function  LoadFreeImg(const DllPath: string = FREEIMG_DLL): Boolean;
procedure UnloadFreeImg;
function  IsFreeImgLoaded: Boolean;

implementation

var
{$IFDEF FPC}
  GFreeImgLib: TLibHandle = NilHandle;
{$ELSE}
  GFreeImgLib: HMODULE = 0;
{$ENDIF}

function GetSym(const Name: AnsiString): Pointer;
begin
{$IFDEF FPC}
  Result := GetProcedureAddress(GFreeImgLib, string(Name));
{$ELSE}
  Result := GetProcAddress(GFreeImgLib, PAnsiChar(Name));
{$ENDIF}
end;

function LoadFreeImg(const DllPath: string): Boolean;
begin
  if GFreeImgLib <> 0 then
  begin
    Result := True;
    Exit;
  end;

{$IFDEF FPC}
  GFreeImgLib := LoadLibrary(DllPath);
{$ELSE}
  GFreeImgLib := LoadLibrary(PChar(DllPath));
{$ENDIF}
  if GFreeImgLib = 0 then
  begin
    Result := False;
    Exit;
  end;

  @fi_init           := GetSym('freeimg_init');
  @fi_shutdown       := GetSym('freeimg_shutdown');
  @fi_get_name       := GetSym('freeimg_get_name');
  @fi_get_version    := GetSym('freeimg_get_version');
  @fi_get_fif_count  := GetSym('freeimg_get_fif_count');
  @fi_allocate       := GetSym('freeimg_allocate');
  @fi_unload         := GetSym('freeimg_unload');
  @fi_get_width      := GetSym('freeimg_get_width');
  @fi_get_height     := GetSym('freeimg_get_height');
  @fi_get_bpp        := GetSym('freeimg_get_bpp');
  @fi_get_scanline   := GetSym('freeimg_get_scanline');
  @fi_load_auto_w    := GetSym('freeimg_load_auto_w');
  @fi_save_w         := GetSym('freeimg_save_w');
  @fi_rescale        := GetSym('freeimg_rescale');
  @fi_gps_set_coords := GetSym('freeimg_gps_set_coords');
  @fi_gps_get_coords := GetSym('freeimg_gps_get_coords');

  Result := Assigned(fi_init) and Assigned(fi_shutdown) and Assigned(fi_allocate);
  if not Result then
    UnloadFreeImg;
end;

procedure UnloadFreeImg;
begin
  if GFreeImgLib <> 0 then
  begin
{$IFDEF FPC}
    FreeLibrary(GFreeImgLib);
{$ELSE}
    FreeLibrary(GFreeImgLib);
{$ENDIF}
    GFreeImgLib := 0;
  end;
  fi_init           := nil;
  fi_shutdown       := nil;
  fi_get_name       := nil;
  fi_get_version    := nil;
  fi_get_fif_count  := nil;
  fi_allocate       := nil;
  fi_unload         := nil;
  fi_get_width      := nil;
  fi_get_height     := nil;
  fi_get_bpp        := nil;
  fi_get_scanline   := nil;
  fi_load_auto_w    := nil;
  fi_save_w         := nil;
  fi_rescale        := nil;
  fi_gps_set_coords := nil;
  fi_gps_get_coords := nil;
end;

function IsFreeImgLoaded: Boolean;
begin
  Result := GFreeImgLib <> 0;
end;

initialization

finalization
  UnloadFreeImg;

end.
