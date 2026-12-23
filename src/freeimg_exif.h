/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_exif.h
 * @brief Complete EXIF 2.32 TIFF-IFD reader/writer (IFD0, Exif, Interop, and
 *        full GPS Sub-IFD), IPTC APP13 reader/writer, and high-level GPS
 *        geotagging API (@c freeimg_gps_*).
 */

#ifndef FREEIMG_EXIF_H
#define FREEIMG_EXIF_H

#include "freeimg_types.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @struct freeimg_gps_info
 * @brief High-level EXIF 2.32 GPS geotagging descriptor using signed decimal
 *        degrees and metric SI units.
 */
typedef struct freeimg_gps_info {
    int    has_lat_lon;          /**< Non-zero if latitude & longitude are present. */
    double latitude;             /**< Signed decimal degrees (+North, -South; [-90, +90]). */
    double longitude;            /**< Signed decimal degrees (+East, -West; [-180, +180]). */

    int    has_altitude;         /**< Non-zero if altitude is present. */
    double altitude;             /**< Signed altitude in metres (+above / -below sea level). */

    int    has_timestamp;        /**< Non-zero if UTC date/time fields are populated. */
    int    year;                 /**< UTC year (e.g. 2026). */
    int    month;                /**< UTC month (1..12). */
    int    day;                  /**< UTC day of month (1..31). */
    int    hour;                 /**< UTC hour (0..23). */
    int    minute;               /**< UTC minute (0..59). */
    double second;               /**< UTC second (0.0 .. <60.0). */

    int    has_img_direction;    /**< Non-zero if camera azimuth is present. */
    double img_direction;        /**< Camera compass heading in degrees [0, 360). */
    char   img_direction_ref;    /**< 'T' = true north, 'M' = magnetic north. */

    int    has_speed;            /**< Non-zero if ground speed is present. */
    double speed_kmh;            /**< Ground speed in km/h. */

    int    has_track;            /**< Non-zero if direction of movement is present. */
    double track;                /**< Movement heading in degrees [0, 360). */
    char   track_ref;            /**< 'T' = true north, 'M' = magnetic north. */

    int    has_dop;              /**< Non-zero if GPS DOP precision is present. */
    double dop;                  /**< Dilution of precision. */

    int    has_h_error;          /**< Non-zero if EXIF 2.32 GPSHPositioningError is present. */
    double h_positioning_error;  /**< Horizontal positioning error in metres. */

    char   satellites[64];       /**< Optional satellite string. */
    char   map_datum[64];        /**< Geodetic datum (e.g. "WGS-84"). */
    char   processing_method[64];/**< GPS processing method (e.g. "GPS", "CELLID", "WLAN"). */
} freeimg_gps_info;

/* =========================================================================
 * EXIF 2.32 & IPTC Profile Serialization (JPEG APP1 / PNG eXIf / TIFF / WebP)
 * ========================================================================= */

/**
 * @brief Parse an EXIF profile (with or without leading "Exif\\0\\0") into
 *        bitmap metadata models (MAIN, EXIF, GPS, INTEROP).
 * @return 1 on success, 0 on failure.
 */
int EXPORT freeimg_exif_read_profile(freeimg_bitmap *dib, const fi_u8 *data, size_t length);

/**
 * @brief Serialize all populated EXIF models (MAIN, EXIF, GPS, INTEROP) from
 *        @p dib into a freshly allocated EXIF TIFF payload (freed via
 *        freeimg_mem_free()).
 *
 * @param dib                  Source bitmap.
 * @param include_exif_header  Non-zero to prepend 6-byte @c "Exif\\0\\0" (JPEG APP1),
 *                             zero for raw TIFF header (PNG @c eXIf / WebP @c EXIF).
 * @param out_buf              Receives allocated buffer pointer.
 * @param out_size             Receives byte size of serialized buffer.
 * @return 1 on success, 0 if bitmap has no EXIF/GPS tags or on error.
 */
int EXPORT freeimg_exif_build_profile(const freeimg_bitmap *dib,
                                      int include_exif_header,
                                      fi_u8 **out_buf,
                                      size_t *out_size);

/** @brief Parse an IPTC IIM profile (e.g. JPEG APP13 / PSD) into FREEIMG_MD_IPTC. */
int EXPORT freeimg_iptc_read_profile(freeimg_bitmap *dib, const fi_u8 *data, size_t length);

/** @brief Serialize FREEIMG_MD_IPTC tags into an IPTC IIM buffer (freed via freeimg_mem_free()). */
int EXPORT freeimg_iptc_build_profile(const freeimg_bitmap *dib, fi_u8 **out_buf, size_t *out_size);

/* =========================================================================
 * High-Level GPS Geotagging API (Decimal Degrees <-> EXIF 2.32 DMS Rationals)
 * ========================================================================= */

/** @brief Convert EXIF DMS + cardinal ref ('N'/'S'/'E'/'W') to signed decimal degrees. */
double EXPORT freeimg_gps_dms_to_deg(double deg, double min, double sec, char ref);

/** @brief Convert signed decimal degrees to EXIF unsigned DMS + cardinal ref. */
void EXPORT freeimg_gps_deg_to_dms(double decimal_deg, int is_latitude,
                                   double *deg, double *min, double *sec, char *ref);

/** @brief Extract complete GPS geotagging metadata from @p dib into @p out. */
int EXPORT freeimg_gps_get(const freeimg_bitmap *dib, freeimg_gps_info *out);

/** @brief Encode @p info into EXIF 2.32 GPS tags attached to @p dib. */
int EXPORT freeimg_gps_set(freeimg_bitmap *dib, const freeimg_gps_info *info);

/** @brief Convenience getter for signed decimal latitude, longitude, and optional altitude (m). */
int EXPORT freeimg_gps_get_coords(const freeimg_bitmap *dib,
                                  double *lat_deg,
                                  double *lon_deg,
                                  double *alt_m,
                                  int *has_alt);

/** @brief Convenience setter for signed decimal latitude, longitude, and optional altitude (m). */
int EXPORT freeimg_gps_set_coords(freeimg_bitmap *dib,
                                  double lat_deg,
                                  double lon_deg,
                                  double alt_m,
                                  int has_alt);

/** @brief Remove all GPS tags from @p dib. */
void EXPORT freeimg_gps_clear(freeimg_bitmap *dib);

/** @brief Format GPS info as human-readable coordinate string (ISO/DMS). */
size_t EXPORT freeimg_gps_format(const freeimg_gps_info *info, char *buf, size_t buf_size);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_EXIF_H */
