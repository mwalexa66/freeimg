/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_metadata.c
 * @brief Slab-pooled tag storage, O(1) hash-backed per-bitmap metadata,
 *        sorted binary-search EXIF/GPS/IPTC/GeoTIFF tag tables, and
 *        tag-to-string formatting.
 */

#include "freeimg_metadata.h"
#include "freeimg_bitmap.h"
#include "freeimg_alloc.h"
#include "freeimg_log.h"
#include "freeimg_thread.h"
#include "core/fi_mpool.h"
#include "core/fi_htab.h"
#include "core/fi_sbuf.h"
#include <string.h>

struct freeimg_tag {
    char           *key;
    char           *description;
    fi_u16          id;
    freeimg_md_type type;
    fi_u32          count;
    fi_u32          length;
    void           *value;
};

struct freeimg_metadata_iter {
    fi_htab *table;
    long     idx;
};

static fi_mpool      *g_tag_pool = NULL;
static freeimg_mutex *g_tag_mtx  = NULL;

static void fi_tag_ensure_pool(void)
{
    if (g_tag_pool == NULL) {
        g_tag_pool = fi_mpool_init(sizeof(struct freeimg_tag), 128);
    }
    if (g_tag_mtx == NULL) {
        g_tag_mtx = freeimg_mutex_create();
    }
}

void freeimg_metadata_pool_shutdown(void)
{
    if (g_tag_pool != NULL) {
        fi_mpool_kill(g_tag_pool);
        g_tag_pool = NULL;
    }
    if (g_tag_mtx != NULL) {
        freeimg_mutex_destroy(g_tag_mtx);
        g_tag_mtx = NULL;
    }
}

/* =========================================================================
 * Sorted Tag Dictionaries (Strictly Ascending by ID for O(log n) bsearch)
 * ========================================================================= */
static const fi_tag_info g_exif_main_tags[] = {
    { 0x00FEU, "NewSubfileType", "New subfile type" },
    { 0x0100U, "ImageWidth", "Image width" },
    { 0x0101U, "ImageLength", "Image height" },
    { 0x0102U, "BitsPerSample", "Bits per component" },
    { 0x0103U, "Compression", "Compression scheme" },
    { 0x0106U, "PhotometricInterpretation", "Pixel composition" },
    { 0x010EU, "ImageDescription", "Image title" },
    { 0x010FU, "Make", "Image input equipment manufacturer" },
    { 0x0110U, "Model", "Image input equipment model" },
    { 0x0112U, "Orientation", "Orientation of image" },
    { 0x0115U, "SamplesPerPixel", "Number of components" },
    { 0x011AU, "XResolution", "Image resolution in width direction" },
    { 0x011BU, "YResolution", "Image resolution in height direction" },
    { 0x011CU, "PlanarConfiguration", "Image data arrangement" },
    { 0x0128U, "ResolutionUnit", "Unit of X and Y resolution" },
    { 0x0131U, "Software", "Software used" },
    { 0x0132U, "DateTime", "File change date and time" },
    { 0x013BU, "Artist", "Person who created the image" },
    { 0x013CU, "HostComputer", "Host computer used to generate image" },
    { 0x013EU, "WhitePoint", "White point chromaticity" },
    { 0x013FU, "PrimaryChromaticities", "Chromaticities of primaries" },
    { 0x0211U, "YCbCrCoefficients", "Color space transformation matrix" },
    { 0x0213U, "YCbCrPositioning", "Y and C positioning" },
    { 0x0214U, "ReferenceBlackWhite", "Pair of black and white reference values" },
    { 0x8298U, "Copyright", "Copyright holder" },
    { 0x8769U, "ExifOffset", "Exif IFD pointer" },
    { 0x8825U, "GPSInfo", "GPS Info IFD pointer" }
};

static const fi_tag_info g_exif_exif_tags[] = {
    { 0x829AU, "ExposureTime", "Exposure time" },
    { 0x829DU, "FNumber", "F number" },
    { 0x8822U, "ExposureProgram", "Exposure program" },
    { 0x8827U, "ISOSpeedRatings", "ISO speed rating" },
    { 0x8830U, "SensitivityType", "Sensitivity type" },
    { 0x9000U, "ExifVersion", "Exif version" },
    { 0x9003U, "DateTimeOriginal", "Date and time of original data generation" },
    { 0x9004U, "DateTimeDigitized", "Date and time of digital data generation" },
    { 0x9010U, "OffsetTime", "Timezone offset for DateTime" },
    { 0x9011U, "OffsetTimeOriginal", "Timezone offset for DateTimeOriginal" },
    { 0x9012U, "OffsetTimeDigitized", "Timezone offset for DateTimeDigitized" },
    { 0x9101U, "ComponentsConfiguration", "Meaning of each component" },
    { 0x9102U, "CompressedBitsPerPixel", "Image compression mode" },
    { 0x9201U, "ShutterSpeedValue", "Shutter speed" },
    { 0x9202U, "ApertureValue", "Aperture" },
    { 0x9203U, "BrightnessValue", "Brightness" },
    { 0x9204U, "ExposureBiasValue", "Exposure bias" },
    { 0x9205U, "MaxApertureValue", "Maximum lens aperture" },
    { 0x9206U, "SubjectDistance", "Subject distance" },
    { 0x9207U, "MeteringMode", "Metering mode" },
    { 0x9208U, "LightSource", "Light source" },
    { 0x9209U, "Flash", "Flash" },
    { 0x920AU, "FocalLength", "Lens focal length" },
    { 0x927CU, "MakerNote", "Manufacturer notes" },
    { 0x9286U, "UserComment", "User comments" },
    { 0x9290U, "SubSecTime", "DateTime subseconds" },
    { 0x9291U, "SubSecTimeOriginal", "DateTimeOriginal subseconds" },
    { 0x9292U, "SubSecTimeDigitized", "DateTimeDigitized subseconds" },
    { 0xA000U, "FlashPixVersion", "Supported Flashpix version" },
    { 0xA001U, "ColorSpace", "Color space information" },
    { 0xA002U, "PixelXDimension", "Valid image width" },
    { 0xA003U, "PixelYDimension", "Valid image height" },
    { 0xA005U, "InteroperabilityOffset", "Interoperability IFD pointer" },
    { 0xA20EU, "FocalPlaneXResolution", "Focal plane X resolution" },
    { 0xA20FU, "FocalPlaneYResolution", "Focal plane Y resolution" },
    { 0xA210U, "FocalPlaneResolutionUnit", "Focal plane resolution unit" },
    { 0xA217U, "SensingMethod", "Sensing method" },
    { 0xA300U, "FileSource", "File source" },
    { 0xA301U, "SceneType", "Scene type" },
    { 0xA401U, "CustomRendered", "Custom image processing" },
    { 0xA402U, "ExposureMode", "Exposure mode" },
    { 0xA403U, "WhiteBalance", "White balance" },
    { 0xA404U, "DigitalZoomRatio", "Digital zoom ratio" },
    { 0xA405U, "FocalLengthIn35mmFilm", "Focal length in 35 mm film" },
    { 0xA406U, "SceneCaptureType", "Scene capture type" },
    { 0xA407U, "GainControl", "Gain control" },
    { 0xA408U, "Contrast", "Contrast" },
    { 0xA409U, "Saturation", "Saturation" },
    { 0xA40AU, "Sharpness", "Sharpness" },
    { 0xA420U, "ImageUniqueID", "Unique image ID" },
    { 0xA430U, "CameraOwnerName", "Camera owner name" },
    { 0xA431U, "BodySerialNumber", "Body serial number" },
    { 0xA432U, "LensSpecification", "Lens specification" },
    { 0xA433U, "LensMake", "Lens manufacturer" },
    { 0xA434U, "LensModel", "Lens model" },
    { 0xA435U, "LensSerialNumber", "Lens serial number" }
};

/* Complete EXIF 2.32 GPS Info IFD (0x0000 .. 0x001F) */
static const fi_tag_info g_exif_gps_tags[] = {
    { 0x0000U, "GPSVersionID", "GPS tag version" },
    { 0x0001U, "GPSLatitudeRef", "North or South Latitude" },
    { 0x0002U, "GPSLatitude", "Latitude" },
    { 0x0003U, "GPSLongitudeRef", "East or West Longitude" },
    { 0x0004U, "GPSLongitude", "Longitude" },
    { 0x0005U, "GPSAltitudeRef", "Altitude reference" },
    { 0x0006U, "GPSAltitude", "Altitude" },
    { 0x0007U, "GPSTimeStamp", "GPS time (atomic clock)" },
    { 0x0008U, "GPSSatellites", "GPS satellites used for measurement" },
    { 0x0009U, "GPSStatus", "GPS receiver status" },
    { 0x000AU, "GPSMeasureMode", "GPS measurement mode" },
    { 0x000BU, "GPSDOP", "Measurement precision" },
    { 0x000CU, "GPSSpeedRef", "Speed unit" },
    { 0x000DU, "GPSSpeed", "Speed of GPS receiver" },
    { 0x000EU, "GPSTrackRef", "Reference for direction of movement" },
    { 0x000FU, "GPSTrack", "Direction of movement" },
    { 0x0010U, "GPSImgDirectionRef", "Reference for direction of image" },
    { 0x0011U, "GPSImgDirection", "Direction of image" },
    { 0x0012U, "GPSMapDatum", "Geodetic survey data used" },
    { 0x0013U, "GPSDestLatitudeRef", "Reference for latitude of destination" },
    { 0x0014U, "GPSDestLatitude", "Latitude of destination" },
    { 0x0015U, "GPSDestLongitudeRef", "Reference for longitude of destination" },
    { 0x0016U, "GPSDestLongitude", "Longitude of destination" },
    { 0x0017U, "GPSDestBearingRef", "Reference for bearing of destination" },
    { 0x0018U, "GPSDestBearing", "Bearing of destination" },
    { 0x0019U, "GPSDestDistanceRef", "Reference for distance to destination" },
    { 0x001AU, "GPSDestDistance", "Distance to destination" },
    { 0x001BU, "GPSProcessingMethod", "Name of GPS processing method" },
    { 0x001CU, "GPSAreaInformation", "Name of GPS area" },
    { 0x001DU, "GPSDateStamp", "GPS date" },
    { 0x001EU, "GPSDifferential", "GPS differential correction" },
    { 0x001FU, "GPSHPositioningError", "Horizontal positioning error (metres)" }
};

static const fi_tag_info g_exif_interop_tags[] = {
    { 0x0001U, "InteroperabilityIndex", "Interoperability identification" },
    { 0x0002U, "InteroperabilityVersion", "Interoperability version" },
    { 0x1000U, "RelatedImageFileFormat", "File format of image file" },
    { 0x1001U, "RelatedImageWidth", "Image width" },
    { 0x1002U, "RelatedImageLength", "Image height" }
};

static const fi_tag_info g_iptc_tags[] = {
    { 0x0205U, "ObjectName", "Object name" },
    { 0x020FU, "Category", "Category" },
    { 0x0219U, "Keywords", "Keywords" },
    { 0x0228U, "SpecialInstructions", "Special instructions" },
    { 0x0237U, "DateCreated", "Date created" },
    { 0x023CU, "TimeCreated", "Time created" },
    { 0x0250U, "By-line", "Author / photographer" },
    { 0x0255U, "By-lineTitle", "Author title" },
    { 0x025AU, "City", "City" },
    { 0x025FU, "Province-State", "Province or state" },
    { 0x0265U, "Country-PrimaryLocationName", "Country name" },
    { 0x0269U, "Headline", "Headline" },
    { 0x026EU, "Credit", "Credit" },
    { 0x0273U, "Source", "Source" },
    { 0x0274U, "CopyrightNotice", "Copyright notice" },
    { 0x0278U, "Caption-Abstract", "Caption / description" },
    { 0x027AU, "Writer-Editor", "Caption writer" }
};

static const fi_tag_info g_geotiff_tags[] = {
    { 0x830EU, "GeoPixelScale", "ModelPixelScaleTag" },
    { 0x8482U, "GeoTiePoints", "ModelTiepointTag" },
    { 0x85D8U, "GeoTransformationMatrix", "ModelTransformationTag" },
    { 0x87AFU, "GeoKeyDirectory", "GeoKeyDirectoryTag" },
    { 0x87B0U, "GeoDoubleParams", "GeoDoubleParamsTag" },
    { 0x87B1U, "GeoASCIIParams", "GeoAsciiParamsTag" }
};

static void fi_get_model_table(freeimg_md_model model, const fi_tag_info **tbl, size_t *cnt)
{
    switch (model) {
        case FREEIMG_MD_EXIF_MAIN:
            *tbl = g_exif_main_tags;
            *cnt = sizeof(g_exif_main_tags) / sizeof(g_exif_main_tags[0]);
            break;
        case FREEIMG_MD_EXIF_EXIF:
            *tbl = g_exif_exif_tags;
            *cnt = sizeof(g_exif_exif_tags) / sizeof(g_exif_exif_tags[0]);
            break;
        case FREEIMG_MD_EXIF_GPS:
            *tbl = g_exif_gps_tags;
            *cnt = sizeof(g_exif_gps_tags) / sizeof(g_exif_gps_tags[0]);
            break;
        case FREEIMG_MD_EXIF_INTEROP:
            *tbl = g_exif_interop_tags;
            *cnt = sizeof(g_exif_interop_tags) / sizeof(g_exif_interop_tags[0]);
            break;
        case FREEIMG_MD_IPTC:
            *tbl = g_iptc_tags;
            *cnt = sizeof(g_iptc_tags) / sizeof(g_iptc_tags[0]);
            break;
        case FREEIMG_MD_GEOTIFF:
            *tbl = g_geotiff_tags;
            *cnt = sizeof(g_geotiff_tags) / sizeof(g_geotiff_tags[0]);
            break;
        default:
            *tbl = NULL;
            *cnt = 0;
            break;
    }
}

/* O(log n) binary search by tag ID */
const fi_tag_info *fi_tag_lookup_id(freeimg_md_model model, fi_u16 id)
{
    const fi_tag_info *tbl = NULL;
    size_t cnt = 0;
    size_t lo = 0;
    size_t hi;

    fi_get_model_table(model, &tbl, &cnt);
    if (tbl == NULL || cnt == 0) {
        return NULL;
    }
    hi = cnt;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (tbl[mid].id == id) {
            return &tbl[mid];
        }
        if (tbl[mid].id < id) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return NULL;
}

const fi_tag_info *fi_tag_lookup_key(freeimg_md_model model, const char *key)
{
    const fi_tag_info *tbl = NULL;
    size_t cnt = 0;
    size_t i;

    if (key == NULL) {
        return NULL;
    }
    fi_get_model_table(model, &tbl, &cnt);
    for (i = 0; i < cnt; i++) {
        if (fi_stricmp(tbl[i].key, key) == 0) {
            return &tbl[i];
        }
    }
    return NULL;
}

unsigned int fi_tag_data_width(freeimg_md_type type)
{
    switch (type) {
        case FREEIMG_MDT_BYTE:
        case FREEIMG_MDT_ASCII:
        case FREEIMG_MDT_SBYTE:
        case FREEIMG_MDT_UNDEFINED:
            return 1U;
        case FREEIMG_MDT_SHORT:
        case FREEIMG_MDT_SSHORT:
            return 2U;
        case FREEIMG_MDT_LONG:
        case FREEIMG_MDT_SLONG:
        case FREEIMG_MDT_FLOAT:
        case FREEIMG_MDT_IFD:
        case FREEIMG_MDT_PALETTE:
            return 4U;
        case FREEIMG_MDT_RATIONAL:
        case FREEIMG_MDT_SRATIONAL:
        case FREEIMG_MDT_DOUBLE:
        case FREEIMG_MDT_LONG8:
        case FREEIMG_MDT_SLONG8:
        case FREEIMG_MDT_IFD8:
            return 8U;
        default:
            return 0U;
    }
}

/* =========================================================================
 * Tag Lifecycle & Setters/Getters
 * ========================================================================= */
freeimg_tag EXPORT *freeimg_create_tag(void)
{
    freeimg_tag *tag;

    if (g_freeimg_alloc.malloc_fn == NULL) {
        freeimg_alloc_init();
    }
    fi_tag_ensure_pool();

    if (g_tag_mtx != NULL && g_tag_pool != NULL) {
        freeimg_mutex_lock(g_tag_mtx);
        tag = (freeimg_tag *)fi_mpool_calloc(g_tag_pool, 1, sizeof(struct freeimg_tag));
        freeimg_mutex_unlock(g_tag_mtx);
    } else {
        tag = (freeimg_tag *)g_freeimg_alloc.calloc_fn(1, sizeof(struct freeimg_tag));
    }
    if (tag != NULL) {
        tag->type = FREEIMG_MDT_NOTYPE;
    }
    return tag;
}

void EXPORT freeimg_delete_tag(freeimg_tag *tag)
{
    if (tag == NULL) {
        return;
    }
    g_freeimg_alloc.free_fn(tag->key);
    g_freeimg_alloc.free_fn(tag->description);
    g_freeimg_alloc.free_fn(tag->value);
    tag->key         = NULL;
    tag->description = NULL;
    tag->value       = NULL;

    if (g_tag_mtx != NULL && g_tag_pool != NULL) {
        int owned;
        freeimg_mutex_lock(g_tag_mtx);
        owned = fi_mpool_owns(g_tag_pool, tag);
        if (owned) {
            fi_mpool_free(g_tag_pool, tag);
        }
        freeimg_mutex_unlock(g_tag_mtx);
        if (!owned) {
            g_freeimg_alloc.free_fn(tag);
        }
    } else {
        g_freeimg_alloc.free_fn(tag);
    }
}

freeimg_tag EXPORT *freeimg_clone_tag(const freeimg_tag *tag)
{
    freeimg_tag *copy;
    if (tag == NULL) {
        return NULL;
    }
    copy = freeimg_create_tag();
    if (copy == NULL) {
        return NULL;
    }
    copy->id     = tag->id;
    copy->type   = tag->type;
    copy->count  = tag->count;
    copy->length = tag->length;
    if (tag->key != NULL) {
        copy->key = fi_strdup(tag->key);
    }
    if (tag->description != NULL) {
        copy->description = fi_strdup(tag->description);
    }
    if (tag->value != NULL && tag->length > 0U) {
        copy->value = g_freeimg_alloc.malloc_fn((size_t)tag->length + 1);
        if (copy->value == NULL) {
            freeimg_delete_tag(copy);
            return NULL;
        }
        memcpy(copy->value, tag->value, (size_t)tag->length);
        ((char *)copy->value)[tag->length] = '\0';
    }
    return copy;
}

const char EXPORT *freeimg_get_tag_key(const freeimg_tag *tag)
{
    return (tag != NULL) ? tag->key : NULL;
}

const char EXPORT *freeimg_get_tag_description(const freeimg_tag *tag)
{
    return (tag != NULL) ? tag->description : NULL;
}

fi_u16 EXPORT freeimg_get_tag_id(const freeimg_tag *tag)
{
    return (tag != NULL) ? tag->id : 0U;
}

freeimg_md_type EXPORT freeimg_get_tag_type(const freeimg_tag *tag)
{
    return (tag != NULL) ? tag->type : FREEIMG_MDT_NOTYPE;
}

fi_u32 EXPORT freeimg_get_tag_count(const freeimg_tag *tag)
{
    return (tag != NULL) ? tag->count : 0U;
}

fi_u32 EXPORT freeimg_get_tag_length(const freeimg_tag *tag)
{
    return (tag != NULL) ? tag->length : 0U;
}

const void EXPORT *freeimg_get_tag_value(const freeimg_tag *tag)
{
    return (tag != NULL) ? tag->value : NULL;
}

int EXPORT freeimg_set_tag_key(freeimg_tag *tag, const char *key)
{
    char *copy = NULL;
    if (tag == NULL) {
        return 0;
    }
    if (key != NULL) {
        copy = fi_strdup(key);
        if (copy == NULL) {
            return 0;
        }
    }
    g_freeimg_alloc.free_fn(tag->key);
    tag->key = copy;
    return 1;
}

int EXPORT freeimg_set_tag_description(freeimg_tag *tag, const char *description)
{
    char *copy = NULL;
    if (tag == NULL) {
        return 0;
    }
    if (description != NULL) {
        copy = fi_strdup(description);
        if (copy == NULL) {
            return 0;
        }
    }
    g_freeimg_alloc.free_fn(tag->description);
    tag->description = copy;
    return 1;
}

int EXPORT freeimg_set_tag_id(freeimg_tag *tag, fi_u16 id)
{
    if (tag == NULL) {
        return 0;
    }
    tag->id = id;
    return 1;
}

int EXPORT freeimg_set_tag_type(freeimg_tag *tag, freeimg_md_type type)
{
    if (tag == NULL) {
        return 0;
    }
    tag->type = type;
    return 1;
}

int EXPORT freeimg_set_tag_count(freeimg_tag *tag, fi_u32 count)
{
    if (tag == NULL) {
        return 0;
    }
    tag->count = count;
    return 1;
}

int EXPORT freeimg_set_tag_length(freeimg_tag *tag, fi_u32 length)
{
    if (tag == NULL) {
        return 0;
    }
    tag->length = length;
    return 1;
}

int EXPORT freeimg_set_tag_value(freeimg_tag *tag, const void *value)
{
    void *buf = NULL;
    if (tag == NULL) {
        return 0;
    }
    if (value != NULL && tag->length > 0U) {
        buf = g_freeimg_alloc.malloc_fn((size_t)tag->length + 1);
        if (buf == NULL) {
            return 0;
        }
        memcpy(buf, value, (size_t)tag->length);
        ((char *)buf)[tag->length] = '\0';
    }
    g_freeimg_alloc.free_fn(tag->value);
    tag->value = buf;
    return 1;
}

/* =========================================================================
 * Per-Bitmap Metadata Map Operations
 * ========================================================================= */
int EXPORT freeimg_set_metadata(freeimg_md_model model,
                                freeimg_bitmap *dib,
                                const char *key,
                                freeimg_tag *tag)
{
    fi_htab *tbl;
    void *old_val = NULL;
    char *key_copy;
    freeimg_tag *tag_copy;

    if (dib == NULL || key == NULL) {
        return 0;
    }

    if (tag == NULL) {
        /* Remove tag from model */
        tbl = fi_bitmap_get_md_table(dib, model, 0);
        if (tbl != NULL) {
            void *old_key = NULL;
            void *removed = fi_htab_delete(tbl, key, &old_key);
            if (removed != NULL) {
                freeimg_delete_tag((freeimg_tag *)removed);
            }
            if (old_key != NULL) {
                g_freeimg_alloc.free_fn(old_key);
            }
        }
        return 1;
    }

    tbl = fi_bitmap_get_md_table(dib, model, 1);
    if (tbl == NULL) {
        return 0;
    }

    tag_copy = freeimg_clone_tag(tag);
    if (tag_copy == NULL) {
        return 0;
    }
    if (tag_copy->key == NULL) {
        freeimg_set_tag_key(tag_copy, key);
    }

    if (fi_htab_contains(tbl, key)) {
        if (fi_htab_insert(tbl, (void *)key, tag_copy, &old_val) < 0) {
            freeimg_delete_tag(tag_copy);
            return 0;
        }
        if (old_val != NULL) {
            freeimg_delete_tag((freeimg_tag *)old_val);
        }
        return 1;
    }

    key_copy = fi_strdup(key);
    if (key_copy == NULL) {
        freeimg_delete_tag(tag_copy);
        return 0;
    }
    if (fi_htab_insert(tbl, key_copy, tag_copy, NULL) < 0) {
        g_freeimg_alloc.free_fn(key_copy);
        freeimg_delete_tag(tag_copy);
        return 0;
    }
    return 1;
}

int EXPORT freeimg_get_metadata(freeimg_md_model model,
                                const freeimg_bitmap *dib,
                                const char *key,
                                freeimg_tag **tag)
{
    fi_htab *tbl;
    void *found;

    if (tag != NULL) {
        *tag = NULL;
    }
    if (dib == NULL || key == NULL) {
        return 0;
    }
    tbl = fi_bitmap_get_md_table((freeimg_bitmap *)dib, model, 0);
    if (tbl == NULL) {
        return 0;
    }
    found = fi_htab_search(tbl, key);
    if (found == NULL) {
        return 0;
    }
    if (tag != NULL) {
        *tag = (freeimg_tag *)found;
    }
    return 1;
}

int EXPORT freeimg_set_metadata_key_value(freeimg_md_model model,
                                          freeimg_bitmap *dib,
                                          const char *key,
                                          const char *value)
{
    freeimg_tag *tag;
    int ok;
    fi_u32 len;

    if (dib == NULL || key == NULL) {
        return 0;
    }
    if (value == NULL) {
        return freeimg_set_metadata(model, dib, key, NULL);
    }
    tag = freeimg_create_tag();
    if (tag == NULL) {
        return 0;
    }
    len = (fi_u32)(strlen(value) + 1);
    freeimg_set_tag_key(tag, key);
    freeimg_set_tag_type(tag, FREEIMG_MDT_ASCII);
    freeimg_set_tag_count(tag, len);
    freeimg_set_tag_length(tag, len);
    freeimg_set_tag_value(tag, value);

    {
        const fi_tag_info *info = fi_tag_lookup_key(model, key);
        if (info != NULL) {
            freeimg_set_tag_id(tag, info->id);
            freeimg_set_tag_description(tag, info->description);
        }
    }

    ok = freeimg_set_metadata(model, dib, key, tag);
    freeimg_delete_tag(tag);
    return ok;
}

unsigned int EXPORT freeimg_get_metadata_count(freeimg_md_model model, const freeimg_bitmap *dib)
{
    fi_htab *tbl;
    if (dib == NULL) {
        return 0U;
    }
    tbl = fi_bitmap_get_md_table((freeimg_bitmap *)dib, model, 0);
    return (tbl != NULL) ? (unsigned int)tbl->size : 0U;
}

int EXPORT freeimg_clone_metadata(freeimg_bitmap *dst, const freeimg_bitmap *src)
{
    int m;
    if (dst == NULL || src == NULL) {
        return 0;
    }
    fi_bitmap_clear_all_metadata(dst);
    for (m = 0; m < FREEIMG_MD_MODEL_COUNT; m++) {
        fi_htab *tbl = fi_bitmap_get_md_table((freeimg_bitmap *)src, (freeimg_md_model)m, 0);
        long idx;
        if (tbl == NULL || tbl->size == 0) {
            continue;
        }
        for (idx = fi_htab_first(tbl); idx >= 0L; idx = fi_htab_next(tbl, idx)) {
            const char *k = (const char *)fi_htab_bucket_key(tbl, idx);
            freeimg_tag *t = (freeimg_tag *)fi_htab_bucket_val(tbl, idx);
            if (k != NULL && t != NULL) {
                freeimg_set_metadata((freeimg_md_model)m, dst, k, t);
            }
        }
    }
    return 1;
}

freeimg_metadata_iter EXPORT *freeimg_find_first_metadata(freeimg_md_model model,
                                                          freeimg_bitmap *dib,
                                                          freeimg_tag **tag)
{
    fi_htab *tbl;
    long idx;
    freeimg_metadata_iter *it;

    if (tag != NULL) {
        *tag = NULL;
    }
    if (dib == NULL) {
        return NULL;
    }
    tbl = fi_bitmap_get_md_table(dib, model, 0);
    if (tbl == NULL || tbl->size == 0) {
        return NULL;
    }
    idx = fi_htab_first(tbl);
    if (idx < 0L) {
        return NULL;
    }
    it = (freeimg_metadata_iter *)g_freeimg_alloc.malloc_fn(sizeof(freeimg_metadata_iter));
    if (it == NULL) {
        return NULL;
    }
    it->table = tbl;
    it->idx   = idx;
    if (tag != NULL) {
        *tag = (freeimg_tag *)fi_htab_bucket_val(tbl, idx);
    }
    return it;
}

int EXPORT freeimg_find_next_metadata(freeimg_metadata_iter *iter, freeimg_tag **tag)
{
    long next;
    if (tag != NULL) {
        *tag = NULL;
    }
    if (iter == NULL || iter->table == NULL) {
        return 0;
    }
    next = fi_htab_next(iter->table, iter->idx);
    if (next < 0L) {
        return 0;
    }
    iter->idx = next;
    if (tag != NULL) {
        *tag = (freeimg_tag *)fi_htab_bucket_val(iter->table, next);
    }
    return 1;
}

void EXPORT freeimg_find_close_metadata(freeimg_metadata_iter *iter)
{
    if (iter != NULL) {
        g_freeimg_alloc.free_fn(iter);
    }
}

/* =========================================================================
 * Tag-to-String Formatting (Thread-Safe Buffer + Compat Static Buffer)
 * ========================================================================= */
size_t EXPORT freeimg_tag_to_string_buf(freeimg_md_model model,
                                        const freeimg_tag *tag,
                                        const char *make,
                                        char *dst,
                                        size_t dst_size)
{
    fi_sbuf sb;
    fi_u32 i;
    (void)make;

    if (dst == NULL || dst_size == 0) {
        return 0;
    }
    dst[0] = '\0';
    if (tag == NULL || tag->value == NULL || tag->count == 0U) {
        return 0;
    }

    /* Special friendly formatting for GPS DMS coordinates & version */
    if (model == FREEIMG_MD_EXIF_GPS) {
        if ((tag->id == 0x0002U || tag->id == 0x0004U || tag->id == 0x0007U) &&
            tag->type == FREEIMG_MDT_RATIONAL && tag->count == 3U) {
            const fi_u32 *r = (const fi_u32 *)tag->value;
            double d0 = (r[1] != 0U) ? ((double)r[0] / (double)r[1]) : 0.0;
            double d1 = (r[3] != 0U) ? ((double)r[2] / (double)r[3]) : 0.0;
            double d2 = (r[5] != 0U) ? ((double)r[4] / (double)r[5]) : 0.0;
            if (tag->id == 0x0007U) {
                return freeimg_snprintf(dst, dst_size, "%02d:%02d:%05.2f",
                                        (int)d0, (int)d1, d2);
            }
            return freeimg_snprintf(dst, dst_size, "%.0f deg %.0f' %.4f\"", d0, d1, d2);
        }
        if (tag->id == 0x0000U && tag->type == FREEIMG_MDT_BYTE && tag->count >= 4U) {
            const fi_u8 *b = (const fi_u8 *)tag->value;
            return freeimg_snprintf(dst, dst_size, "%u.%u.%u.%u",
                                    (unsigned)b[0], (unsigned)b[1],
                                    (unsigned)b[2], (unsigned)b[3]);
        }
    }

    fi_sbuf_init(&sb);

    switch (tag->type) {
        case FREEIMG_MDT_ASCII:
            fi_sbuf_append(&sb, (const char *)tag->value,
                           (tag->length > 0U && ((const char *)tag->value)[tag->length - 1] == '\0')
                           ? (size_t)(tag->length - 1U) : (size_t)tag->length);
            break;
        case FREEIMG_MDT_BYTE: {
            const fi_u8 *p = (const fi_u8 *)tag->value;
            for (i = 0; i < tag->count && i < 32U; i++) {
                fi_sbuf_append_fmt(&sb, (i > 0U) ? " %u" : "%u", (unsigned)p[i]);
            }
            break;
        }
        case FREEIMG_MDT_SBYTE: {
            const fi_i8 *p = (const fi_i8 *)tag->value;
            for (i = 0; i < tag->count && i < 32U; i++) {
                fi_sbuf_append_fmt(&sb, (i > 0U) ? " %d" : "%d", (int)p[i]);
            }
            break;
        }
        case FREEIMG_MDT_SHORT: {
            const fi_u16 *p = (const fi_u16 *)tag->value;
            for (i = 0; i < tag->count && i < 32U; i++) {
                fi_sbuf_append_fmt(&sb, (i > 0U) ? " %u" : "%u", (unsigned)p[i]);
            }
            break;
        }
        case FREEIMG_MDT_SSHORT: {
            const fi_i16 *p = (const fi_i16 *)tag->value;
            for (i = 0; i < tag->count && i < 32U; i++) {
                fi_sbuf_append_fmt(&sb, (i > 0U) ? " %d" : "%d", (int)p[i]);
            }
            break;
        }
        case FREEIMG_MDT_LONG:
        case FREEIMG_MDT_IFD: {
            const fi_u32 *p = (const fi_u32 *)tag->value;
            for (i = 0; i < tag->count && i < 32U; i++) {
                fi_sbuf_append_fmt(&sb, (i > 0U) ? " %lu" : "%lu", (unsigned long)p[i]);
            }
            break;
        }
        case FREEIMG_MDT_SLONG: {
            const fi_i32 *p = (const fi_i32 *)tag->value;
            for (i = 0; i < tag->count && i < 32U; i++) {
                fi_sbuf_append_fmt(&sb, (i > 0U) ? " %ld" : "%ld", (long)p[i]);
            }
            break;
        }
        case FREEIMG_MDT_RATIONAL: {
            const fi_u32 *p = (const fi_u32 *)tag->value;
            for (i = 0; i < tag->count && i < 16U; i++) {
                fi_sbuf_append_fmt(&sb, (i > 0U) ? " %lu/%lu" : "%lu/%lu",
                                   (unsigned long)p[i * 2U], (unsigned long)p[i * 2U + 1U]);
            }
            break;
        }
        case FREEIMG_MDT_SRATIONAL: {
            const fi_i32 *p = (const fi_i32 *)tag->value;
            for (i = 0; i < tag->count && i < 16U; i++) {
                fi_sbuf_append_fmt(&sb, (i > 0U) ? " %ld/%ld" : "%ld/%ld",
                                   (long)p[i * 2U], (long)p[i * 2U + 1U]);
            }
            break;
        }
        case FREEIMG_MDT_FLOAT: {
            const float *p = (const float *)tag->value;
            for (i = 0; i < tag->count && i < 16U; i++) {
                fi_sbuf_append_fmt(&sb, (i > 0U) ? " %.6g" : "%.6g", (double)p[i]);
            }
            break;
        }
        case FREEIMG_MDT_DOUBLE: {
            const double *p = (const double *)tag->value;
            for (i = 0; i < tag->count && i < 16U; i++) {
                fi_sbuf_append_fmt(&sb, (i > 0U) ? " %.8g" : "%.8g", p[i]);
            }
            break;
        }
        case FREEIMG_MDT_UNDEFINED:
        default: {
            const fi_u8 *p = (const fi_u8 *)tag->value;
            for (i = 0; i < tag->length && i < 64U; i++) {
                if (p[i] >= 32U && p[i] < 127U) {
                    fi_sbuf_append_ch(&sb, (char)p[i]);
                } else {
                    fi_sbuf_append_fmt(&sb, "\\x%02X", (unsigned)p[i]);
                }
            }
            break;
        }
    }

    if (sb.data != NULL) {
        size_t n = fi_strlcpy(dst, sb.data, dst_size);
        fi_sbuf_free(&sb);
        return (n >= dst_size) ? (dst_size - 1) : n;
    }
    return 0;
}

const char EXPORT *freeimg_tag_to_string(freeimg_md_model model,
                                         const freeimg_tag *tag,
                                         const char *make)
{
    static char g_tag_str_buf[1024];
    freeimg_tag_to_string_buf(model, tag, make, g_tag_str_buf, sizeof(g_tag_str_buf));
    return g_tag_str_buf;
}
