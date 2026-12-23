/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_metadata.h
 * @brief Slab-pooled metadata tag engine, O(1) per-bitmap metadata hash maps,
 *        sorted O(log n) EXIF/GPS/IPTC/GeoTIFF tag dictionary, and thread-safe
 *        tag-to-string conversion.
 */

#ifndef FREEIMG_METADATA_H
#define FREEIMG_METADATA_H

#include "freeimg_types.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Tag Lifecycle & Accessors (Slab-Pooled)
 * ========================================================================= */
freeimg_tag EXPORT *freeimg_create_tag(void);
void        EXPORT  freeimg_delete_tag(freeimg_tag *tag);
freeimg_tag EXPORT *freeimg_clone_tag(const freeimg_tag *tag);

const char      EXPORT *freeimg_get_tag_key(const freeimg_tag *tag);
const char      EXPORT *freeimg_get_tag_description(const freeimg_tag *tag);
fi_u16          EXPORT  freeimg_get_tag_id(const freeimg_tag *tag);
freeimg_md_type EXPORT  freeimg_get_tag_type(const freeimg_tag *tag);
fi_u32          EXPORT  freeimg_get_tag_count(const freeimg_tag *tag);
fi_u32          EXPORT  freeimg_get_tag_length(const freeimg_tag *tag);
const void      EXPORT *freeimg_get_tag_value(const freeimg_tag *tag);

int EXPORT freeimg_set_tag_key(freeimg_tag *tag, const char *key);
int EXPORT freeimg_set_tag_description(freeimg_tag *tag, const char *description);
int EXPORT freeimg_set_tag_id(freeimg_tag *tag, fi_u16 id);
int EXPORT freeimg_set_tag_type(freeimg_tag *tag, freeimg_md_type type);
int EXPORT freeimg_set_tag_count(freeimg_tag *tag, fi_u32 count);
int EXPORT freeimg_set_tag_length(freeimg_tag *tag, fi_u32 length);
int EXPORT freeimg_set_tag_value(freeimg_tag *tag, const void *value);

/* =========================================================================
 * Per-Bitmap Metadata Map Operations
 * ========================================================================= */
freeimg_metadata_iter EXPORT *freeimg_find_first_metadata(freeimg_md_model model,
                                                          freeimg_bitmap *dib,
                                                          freeimg_tag **tag);
int                   EXPORT  freeimg_find_next_metadata(freeimg_metadata_iter *iter,
                                                         freeimg_tag **tag);
void                  EXPORT  freeimg_find_close_metadata(freeimg_metadata_iter *iter);

int          EXPORT freeimg_set_metadata(freeimg_md_model model,
                                         freeimg_bitmap *dib,
                                         const char *key,
                                         freeimg_tag *tag);
int          EXPORT freeimg_get_metadata(freeimg_md_model model,
                                         const freeimg_bitmap *dib,
                                         const char *key,
                                         freeimg_tag **tag);
int          EXPORT freeimg_set_metadata_key_value(freeimg_md_model model,
                                                   freeimg_bitmap *dib,
                                                   const char *key,
                                                   const char *value);
unsigned int EXPORT freeimg_get_metadata_count(freeimg_md_model model,
                                               const freeimg_bitmap *dib);
int          EXPORT freeimg_clone_metadata(freeimg_bitmap *dst, const freeimg_bitmap *src);

const char EXPORT *freeimg_tag_to_string(freeimg_md_model model,
                                         const freeimg_tag *tag,
                                         const char *make);
size_t     EXPORT  freeimg_tag_to_string_buf(freeimg_md_model model,
                                             const freeimg_tag *tag,
                                             const char *make,
                                             char *dst,
                                             size_t dst_size);

/* =========================================================================
 * Tag Dictionary Lookup Helpers (O(log n) Binary Search)
 * ========================================================================= */
typedef struct fi_tag_info {
    fi_u16      id;
    const char *key;
    const char *description;
} fi_tag_info;

const fi_tag_info *fi_tag_lookup_id(freeimg_md_model model, fi_u16 id);
const fi_tag_info *fi_tag_lookup_key(freeimg_md_model model, const char *key);
unsigned int       fi_tag_data_width(freeimg_md_type type);
void               freeimg_metadata_pool_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_METADATA_H */
