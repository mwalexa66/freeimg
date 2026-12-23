/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_exif.c
 * @brief Complete EXIF 2.32 IFD parser & serializer (IFD0, Exif, Interop, and
 *        full GPS Sub-IFD), IPTC parser/writer, and high-level GPS geotagging.
 */

#include "freeimg_exif.h"
#include "freeimg_metadata.h"
#include "freeimg_bitmap.h"
#include "freeimg_alloc.h"
#include "freeimg_log.h"
#include "core/fi_bitset.h"
#include "core/fi_htab.h"
#include "core/fi_sbuf.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define FI_TAG_EXIF_OFFSET    0x8769U
#define FI_TAG_GPS_OFFSET     0x8825U
#define FI_TAG_INTEROP_OFFSET 0xA005U

/* =========================================================================
 * Endian-Aware Readers for EXIF TIFF Buffers
 * ========================================================================= */
static fi_u16 fi_exif_u16(const fi_u8 *p, int big_endian)
{
    return big_endian ? fi_read_be16(p) : fi_read_le16(p);
}

static fi_u32 fi_exif_u32(const fi_u8 *p, int big_endian)
{
    return big_endian ? fi_read_be32(p) : fi_read_le32(p);
}

/* =========================================================================
 * EXIF TIFF-IFD Reader (Cycle-Safe via Bitset)
 * ========================================================================= */
static void fi_exif_parse_ifd(freeimg_bitmap *dib,
                              const fi_u8 *base,
                              size_t base_len,
                              size_t ifd_off,
                              int big_endian,
                              freeimg_md_model model,
                              fi_bitset *visited,
                              int depth)
{
    fi_u16 num_entries;
    fi_u16 i;
    size_t pos;

    if (depth > 8 || ifd_off + 2 > base_len) {
        return;
    }
    /* Prevent cycles using bitset indexed by word-aligned offset */
    if (fi_bitset_test(visited, ifd_off >> 1)) {
        return;
    }
    if (fi_bitset_set_grow(visited, ifd_off >> 1) != 0) {
        return;
    }

    num_entries = fi_exif_u16(base + ifd_off, big_endian);
    pos = ifd_off + 2;

    for (i = 0; i < num_entries; i++, pos += 12) {
        fi_u16 tag_id;
        fi_u16 raw_type;
        fi_u32 count;
        unsigned int width;
        size_t byte_len;
        const fi_u8 *val_ptr;
        fi_u32 val_off;

        if (pos + 12 > base_len) {
            break;
        }
        tag_id   = fi_exif_u16(base + pos, big_endian);
        raw_type = fi_exif_u16(base + pos + 2, big_endian);
        count    = fi_exif_u32(base + pos + 4, big_endian);
        val_off  = fi_exif_u32(base + pos + 8, big_endian);

        /* Follow standard sub-IFD pointers */
        if (model == FREEIMG_MD_EXIF_MAIN && tag_id == FI_TAG_EXIF_OFFSET) {
            if (val_off < base_len) {
                fi_exif_parse_ifd(dib, base, base_len, (size_t)val_off,
                                  big_endian, FREEIMG_MD_EXIF_EXIF, visited, depth + 1);
            }
            continue;
        }
        if (model == FREEIMG_MD_EXIF_MAIN && tag_id == FI_TAG_GPS_OFFSET) {
            if (val_off < base_len) {
                fi_exif_parse_ifd(dib, base, base_len, (size_t)val_off,
                                  big_endian, FREEIMG_MD_EXIF_GPS, visited, depth + 1);
            }
            continue;
        }
        if (model == FREEIMG_MD_EXIF_EXIF && tag_id == FI_TAG_INTEROP_OFFSET) {
            if (val_off < base_len) {
                fi_exif_parse_ifd(dib, base, base_len, (size_t)val_off,
                                  big_endian, FREEIMG_MD_EXIF_INTEROP, visited, depth + 1);
            }
            continue;
        }

        width = fi_tag_data_width((freeimg_md_type)raw_type);
        if (width == 0U || count == 0U || count > (base_len / width)) {
            continue;
        }
        byte_len = (size_t)count * (size_t)width;
        if (byte_len <= 4) {
            val_ptr = base + pos + 8;
        } else {
            if ((size_t)val_off > base_len || byte_len > base_len - (size_t)val_off) {
                continue;
            }
            val_ptr = base + val_off;
        }

        /* Decode into host-endian buffer */
        {
            fi_u8 *buf = (fi_u8 *)g_freeimg_alloc.malloc_fn(byte_len + 1);
            freeimg_tag *tag;
            const fi_tag_info *info;
            char fallback_key[32];
            const char *key_name;
            fi_u32 k;

            if (buf == NULL) {
                continue;
            }

            switch ((freeimg_md_type)raw_type) {
                case FREEIMG_MDT_SHORT:
                case FREEIMG_MDT_SSHORT: {
                    fi_u16 *out16 = (fi_u16 *)buf;
                    for (k = 0; k < count; k++) {
                        out16[k] = fi_exif_u16(val_ptr + (size_t)k * 2, big_endian);
                    }
                    break;
                }
                case FREEIMG_MDT_LONG:
                case FREEIMG_MDT_SLONG:
                case FREEIMG_MDT_FLOAT:
                case FREEIMG_MDT_IFD: {
                    fi_u32 *out32 = (fi_u32 *)buf;
                    for (k = 0; k < count; k++) {
                        out32[k] = fi_exif_u32(val_ptr + (size_t)k * 4, big_endian);
                    }
                    break;
                }
                case FREEIMG_MDT_RATIONAL:
                case FREEIMG_MDT_SRATIONAL: {
                    fi_u32 *out32 = (fi_u32 *)buf;
                    for (k = 0; k < count * 2U; k++) {
                        out32[k] = fi_exif_u32(val_ptr + (size_t)k * 4, big_endian);
                    }
                    break;
                }
                default:
                    memcpy(buf, val_ptr, byte_len);
                    break;
            }
            buf[byte_len] = 0;

            info = fi_tag_lookup_id(model, tag_id);
            if (info != NULL) {
                key_name = info->key;
            } else {
                freeimg_snprintf(fallback_key, sizeof(fallback_key), "Tag 0x%04X", (unsigned)tag_id);
                key_name = fallback_key;
            }

            tag = freeimg_create_tag();
            if (tag != NULL) {
                freeimg_set_tag_id(tag, tag_id);
                freeimg_set_tag_key(tag, key_name);
                if (info != NULL && info->description != NULL) {
                    freeimg_set_tag_description(tag, info->description);
                }
                freeimg_set_tag_type(tag, (freeimg_md_type)raw_type);
                freeimg_set_tag_count(tag, count);
                freeimg_set_tag_length(tag, (fi_u32)byte_len);
                freeimg_set_tag_value(tag, buf);
                freeimg_set_metadata(model, dib, key_name, tag);
                freeimg_delete_tag(tag);
            }
            g_freeimg_alloc.free_fn(buf);
        }
    }
}

int EXPORT freeimg_exif_read_profile(freeimg_bitmap *dib, const fi_u8 *data, size_t length)
{
    const fi_u8 *tiff;
    size_t tiff_len;
    int big_endian;
    fi_u16 magic;
    fi_u32 ifd0_off;
    fi_bitset visited;

    if (dib == NULL || data == NULL || length < 8) {
        return 0;
    }

    tiff     = data;
    tiff_len = length;
    if (length >= 14 && memcmp(data, "Exif\0\0", 6) == 0) {
        tiff     = data + 6;
        tiff_len = length - 6;
    }

    if (tiff_len < 8) {
        return 0;
    }
    if (tiff[0] == 'I' && tiff[1] == 'I') {
        big_endian = 0;
    } else if (tiff[0] == 'M' && tiff[1] == 'M') {
        big_endian = 1;
    } else {
        return 0;
    }

    magic = fi_exif_u16(tiff + 2, big_endian);
    if (magic != 0x002AU) {
        return 0;
    }
    ifd0_off = fi_exif_u32(tiff + 4, big_endian);
    if ((size_t)ifd0_off >= tiff_len) {
        return 0;
    }

    fi_bitset_init_stack(&visited, 256);
    fi_exif_parse_ifd(dib, tiff, tiff_len, (size_t)ifd0_off, big_endian,
                      FREEIMG_MD_EXIF_MAIN, &visited, 0);
    fi_bitset_destroy_stack(&visited);
    return 1;
}

/* =========================================================================
 * EXIF 2.32 Complete TIFF-IFD Serializer (IFD0 + EXIF + GPS + INTEROP)
 * ========================================================================= */
typedef struct fi_ifd_entry {
    fi_u16          id;
    freeimg_md_type type;
    fi_u32          count;
    fi_u32          byte_len;
    const void     *value;
    fi_u32          inline_u32; /* Used for sub-IFD pointers */
    int             is_pointer;
} fi_ifd_entry;

static int fi_cmp_ifd_entry(const void *a, const void *b)
{
    const fi_ifd_entry *ea = (const fi_ifd_entry *)a;
    const fi_ifd_entry *eb = (const fi_ifd_entry *)b;
    if (ea->id < eb->id) return -1;
    if (ea->id > eb->id) return 1;
    return 0;
}

static int fi_collect_model_entries(const freeimg_bitmap *dib,
                                    freeimg_md_model model,
                                    fi_ifd_entry **out_entries,
                                    size_t *out_count)
{
    fi_htab *tbl = fi_bitmap_get_md_table((freeimg_bitmap *)dib, model, 0);
    fi_ifd_entry *arr;
    size_t cap;
    size_t n = 0;
    long idx;

    *out_entries = NULL;
    *out_count   = 0;

    if (tbl == NULL || tbl->size == 0) {
        return 1;
    }
    cap = tbl->size + 4;
    arr = (fi_ifd_entry *)g_freeimg_alloc.calloc_fn(cap, sizeof(fi_ifd_entry));
    if (arr == NULL) {
        return 0;
    }

    for (idx = fi_htab_first(tbl); idx >= 0L; idx = fi_htab_next(tbl, idx)) {
        const freeimg_tag *tag = (const freeimg_tag *)fi_htab_bucket_val(tbl, idx);
        fi_u16 tid;
        unsigned int w;
        if (tag == NULL) {
            continue;
        }
        tid = freeimg_get_tag_id(tag);
        if (tid == 0U && model != FREEIMG_MD_EXIF_GPS) {
            const fi_tag_info *info = fi_tag_lookup_key(model, freeimg_get_tag_key(tag));
            if (info != NULL) {
                tid = info->id;
            }
        }
        /* Skip pointer tags; they will be regenerated with exact offsets */
        if (model == FREEIMG_MD_EXIF_MAIN &&
            (tid == FI_TAG_EXIF_OFFSET || tid == FI_TAG_GPS_OFFSET)) {
            continue;
        }
        if (model == FREEIMG_MD_EXIF_EXIF && tid == FI_TAG_INTEROP_OFFSET) {
            continue;
        }
        w = fi_tag_data_width(freeimg_get_tag_type(tag));
        if (w == 0U || freeimg_get_tag_value(tag) == NULL || freeimg_get_tag_count(tag) == 0U) {
            continue;
        }
        arr[n].id         = tid;
        arr[n].type       = freeimg_get_tag_type(tag);
        arr[n].count      = freeimg_get_tag_count(tag);
        arr[n].byte_len   = freeimg_get_tag_length(tag);
        arr[n].value      = freeimg_get_tag_value(tag);
        arr[n].is_pointer = 0;
        n++;
    }

    *out_entries = arr;
    *out_count   = n;
    return 1;
}

static size_t fi_ifd_total_bytes(const fi_ifd_entry *entries, size_t count)
{
    size_t sz;
    size_t i;
    if (count == 0) {
        return 0;
    }
    /* 2-byte entry count + 12*count + 4-byte next-IFD offset */
    sz = 2 + count * 12 + 4;
    for (i = 0; i < count; i++) {
        if (!entries[i].is_pointer && entries[i].byte_len > 4U) {
            sz += (size_t)entries[i].byte_len;
            if (sz & 1U) {
                sz++; /* TIFF word alignment */
            }
        }
    }
    return sz;
}

static void fi_write_ifd_value_le(fi_u8 *dst, const fi_ifd_entry *e)
{
    fi_u32 k;
    switch (e->type) {
        case FREEIMG_MDT_SHORT:
        case FREEIMG_MDT_SSHORT: {
            const fi_u16 *src = (const fi_u16 *)e->value;
            for (k = 0; k < e->count; k++) {
                fi_write_le16(dst + (size_t)k * 2, src[k]);
            }
            break;
        }
        case FREEIMG_MDT_LONG:
        case FREEIMG_MDT_SLONG:
        case FREEIMG_MDT_FLOAT:
        case FREEIMG_MDT_IFD: {
            const fi_u32 *src = (const fi_u32 *)e->value;
            for (k = 0; k < e->count; k++) {
                fi_write_le32(dst + (size_t)k * 4, src[k]);
            }
            break;
        }
        case FREEIMG_MDT_RATIONAL:
        case FREEIMG_MDT_SRATIONAL: {
            const fi_u32 *src = (const fi_u32 *)e->value;
            for (k = 0; k < e->count * 2U; k++) {
                fi_write_le32(dst + (size_t)k * 4, src[k]);
            }
            break;
        }
        default:
            memcpy(dst, e->value, (size_t)e->byte_len);
            break;
    }
}

static size_t fi_emit_ifd_le(fi_u8 *tiff_base, size_t ifd_off,
                             fi_ifd_entry *entries, size_t count)
{
    size_t i;
    size_t entry_pos = ifd_off + 2;
    size_t data_pos  = ifd_off + 2 + count * 12 + 4;

    if (count == 0) {
        return ifd_off;
    }
    qsort(entries, count, sizeof(fi_ifd_entry), fi_cmp_ifd_entry);

    fi_write_le16(tiff_base + ifd_off, (fi_u16)count);
    for (i = 0; i < count; i++, entry_pos += 12) {
        fi_write_le16(tiff_base + entry_pos, entries[i].id);
        fi_write_le16(tiff_base + entry_pos + 2, (fi_u16)entries[i].type);
        fi_write_le32(tiff_base + entry_pos + 4, entries[i].count);
        if (entries[i].is_pointer) {
            fi_write_le32(tiff_base + entry_pos + 8, entries[i].inline_u32);
        } else if (entries[i].byte_len <= 4U) {
            memset(tiff_base + entry_pos + 8, 0, 4);
            fi_write_ifd_value_le(tiff_base + entry_pos + 8, &entries[i]);
        } else {
            fi_write_le32(tiff_base + entry_pos + 8, (fi_u32)data_pos);
            fi_write_ifd_value_le(tiff_base + data_pos, &entries[i]);
            data_pos += (size_t)entries[i].byte_len;
            if (data_pos & 1U) {
                tiff_base[data_pos++] = 0U;
            }
        }
    }
    /* Next IFD offset = 0 */
    fi_write_le32(tiff_base + ifd_off + 2 + count * 12, 0UL);
    return data_pos;
}

int EXPORT freeimg_exif_build_profile(const freeimg_bitmap *dib,
                                      int include_exif_header,
                                      fi_u8 **out_buf,
                                      size_t *out_size)
{
    fi_ifd_entry *main_e = NULL, *exif_e = NULL, *gps_e = NULL, *interop_e = NULL;
    size_t main_n = 0, exif_n = 0, gps_n = 0, interop_n = 0;
    size_t hdr_prefix = include_exif_header ? 6 : 0;
    size_t ifd0_off = 8;
    size_t exif_off = 0, interop_off = 0, gps_off = 0;
    size_t total_tiff;
    fi_u8 *buf;
    fi_u8 *tiff;

    if (dib == NULL || out_buf == NULL || out_size == NULL) {
        return 0;
    }
    *out_buf  = NULL;
    *out_size = 0;

    if (!fi_collect_model_entries(dib, FREEIMG_MD_EXIF_MAIN,    &main_e,    &main_n) ||
        !fi_collect_model_entries(dib, FREEIMG_MD_EXIF_EXIF,    &exif_e,    &exif_n) ||
        !fi_collect_model_entries(dib, FREEIMG_MD_EXIF_GPS,     &gps_e,     &gps_n)  ||
        !fi_collect_model_entries(dib, FREEIMG_MD_EXIF_INTEROP, &interop_e, &interop_n)) {
        g_freeimg_alloc.free_fn(main_e);
        g_freeimg_alloc.free_fn(exif_e);
        g_freeimg_alloc.free_fn(gps_e);
        g_freeimg_alloc.free_fn(interop_e);
        return 0;
    }

    if (main_n == 0 && exif_n == 0 && gps_n == 0 && interop_n == 0) {
        g_freeimg_alloc.free_fn(main_e);
        g_freeimg_alloc.free_fn(exif_e);
        g_freeimg_alloc.free_fn(gps_e);
        g_freeimg_alloc.free_fn(interop_e);
        return 0;
    }

    /* Ensure arrays have space for pointer entries if main/exif were empty */
    if ((exif_n > 0 || interop_n > 0 || gps_n > 0) && main_e == NULL) {
        main_e = (fi_ifd_entry *)g_freeimg_alloc.calloc_fn(4, sizeof(fi_ifd_entry));
        if (main_e == NULL) {
            g_freeimg_alloc.free_fn(exif_e);
            g_freeimg_alloc.free_fn(gps_e);
            g_freeimg_alloc.free_fn(interop_e);
            return 0;
        }
    }
    if (interop_n > 0 && exif_e == NULL) {
        exif_e = (fi_ifd_entry *)g_freeimg_alloc.calloc_fn(2, sizeof(fi_ifd_entry));
        if (exif_e == NULL) {
            g_freeimg_alloc.free_fn(main_e);
            g_freeimg_alloc.free_fn(gps_e);
            g_freeimg_alloc.free_fn(interop_e);
            return 0;
        }
    }

    /* Reserve pointer entries to compute exact layout sizes */
    if (interop_n > 0) {
        exif_e[exif_n].id         = FI_TAG_INTEROP_OFFSET;
        exif_e[exif_n].type       = FREEIMG_MDT_LONG;
        exif_e[exif_n].count      = 1U;
        exif_e[exif_n].byte_len   = 4U;
        exif_e[exif_n].is_pointer = 1;
        exif_n++;
    }
    if (exif_n > 0) {
        main_e[main_n].id         = FI_TAG_EXIF_OFFSET;
        main_e[main_n].type       = FREEIMG_MDT_LONG;
        main_e[main_n].count      = 1U;
        main_e[main_n].byte_len   = 4U;
        main_e[main_n].is_pointer = 1;
        main_n++;
    }
    if (gps_n > 0) {
        main_e[main_n].id         = FI_TAG_GPS_OFFSET;
        main_e[main_n].type       = FREEIMG_MDT_LONG;
        main_e[main_n].count      = 1U;
        main_e[main_n].byte_len   = 4U;
        main_e[main_n].is_pointer = 1;
        main_n++;
    }

    total_tiff = ifd0_off + fi_ifd_total_bytes(main_e, main_n);
    if (exif_n > 0) {
        exif_off = total_tiff;
        total_tiff += fi_ifd_total_bytes(exif_e, exif_n);
    }
    if (interop_n > 0) {
        interop_off = total_tiff;
        total_tiff += fi_ifd_total_bytes(interop_e, interop_n);
    }
    if (gps_n > 0) {
        gps_off = total_tiff;
        total_tiff += fi_ifd_total_bytes(gps_e, gps_n);
    }

    /* Patch exact sub-IFD pointer offsets */
    {
        size_t i;
        for (i = 0; i < main_n; i++) {
            if (main_e[i].is_pointer && main_e[i].id == FI_TAG_EXIF_OFFSET) {
                main_e[i].inline_u32 = (fi_u32)exif_off;
            } else if (main_e[i].is_pointer && main_e[i].id == FI_TAG_GPS_OFFSET) {
                main_e[i].inline_u32 = (fi_u32)gps_off;
            }
        }
        for (i = 0; i < exif_n; i++) {
            if (exif_e[i].is_pointer && exif_e[i].id == FI_TAG_INTEROP_OFFSET) {
                exif_e[i].inline_u32 = (fi_u32)interop_off;
            }
        }
    }

    buf = (fi_u8 *)g_freeimg_alloc.calloc_fn(1, hdr_prefix + total_tiff);
    if (buf == NULL) {
        g_freeimg_alloc.free_fn(main_e);
        g_freeimg_alloc.free_fn(exif_e);
        g_freeimg_alloc.free_fn(gps_e);
        g_freeimg_alloc.free_fn(interop_e);
        return 0;
    }

    if (include_exif_header) {
        memcpy(buf, "Exif\0\0", 6);
    }
    tiff = buf + hdr_prefix;

    /* Little-Endian TIFF header: "II", 0x002A, offset=8 */
    tiff[0] = 'I';
    tiff[1] = 'I';
    fi_write_le16(tiff + 2, 0x002AU);
    fi_write_le32(tiff + 4, (fi_u32)ifd0_off);

    fi_emit_ifd_le(tiff, ifd0_off, main_e, main_n);
    if (exif_n > 0) {
        fi_emit_ifd_le(tiff, exif_off, exif_e, exif_n);
    }
    if (interop_n > 0) {
        fi_emit_ifd_le(tiff, interop_off, interop_e, interop_n);
    }
    if (gps_n > 0) {
        fi_emit_ifd_le(tiff, gps_off, gps_e, gps_n);
    }

    g_freeimg_alloc.free_fn(main_e);
    g_freeimg_alloc.free_fn(exif_e);
    g_freeimg_alloc.free_fn(gps_e);
    g_freeimg_alloc.free_fn(interop_e);

    *out_buf  = buf;
    *out_size = hdr_prefix + total_tiff;
    return 1;
}

/* =========================================================================
 * IPTC IIM Reader & Serializer (Record 2)
 * ========================================================================= */
int EXPORT freeimg_iptc_read_profile(freeimg_bitmap *dib, const fi_u8 *data, size_t length)
{
    size_t pos = 0;
    if (dib == NULL || data == NULL || length < 5) {
        return 0;
    }
    while (pos + 5 <= length) {
        fi_u8 marker = data[pos];
        fi_u8 record;
        fi_u8 dataset;
        fi_u16 dlen;
        fi_u16 tag_id;
        const fi_tag_info *info;
        char fallback[32];
        const char *key;
        freeimg_tag *tag;
        char *str;

        if (marker != 0x1CU) {
            pos++;
            continue;
        }
        record  = data[pos + 1];
        dataset = data[pos + 2];
        dlen    = fi_read_be16(data + pos + 3);
        pos += 5;
        if (pos + (size_t)dlen > length) {
            break;
        }
        if (record == 2U && dlen > 0U) {
            tag_id = (fi_u16)(((fi_u16)record << 8) | (fi_u16)dataset);
            info   = fi_tag_lookup_id(FREEIMG_MD_IPTC, tag_id);
            if (info != NULL) {
                key = info->key;
            } else {
                freeimg_snprintf(fallback, sizeof(fallback), "IPTC_%u_%u", (unsigned)record, (unsigned)dataset);
                key = fallback;
            }
            str = (char *)g_freeimg_alloc.malloc_fn((size_t)dlen + 1);
            if (str != NULL) {
                memcpy(str, data + pos, (size_t)dlen);
                str[dlen] = '\0';
                tag = freeimg_create_tag();
                if (tag != NULL) {
                    freeimg_set_tag_id(tag, tag_id);
                    freeimg_set_tag_key(tag, key);
                    if (info != NULL) {
                        freeimg_set_tag_description(tag, info->description);
                    }
                    freeimg_set_tag_type(tag, FREEIMG_MDT_ASCII);
                    freeimg_set_tag_count(tag, (fi_u32)(dlen + 1U));
                    freeimg_set_tag_length(tag, (fi_u32)(dlen + 1U));
                    freeimg_set_tag_value(tag, str);
                    freeimg_set_metadata(FREEIMG_MD_IPTC, dib, key, tag);
                    freeimg_delete_tag(tag);
                }
                g_freeimg_alloc.free_fn(str);
            }
        }
        pos += (size_t)dlen;
    }
    return 1;
}

int EXPORT freeimg_iptc_build_profile(const freeimg_bitmap *dib, fi_u8 **out_buf, size_t *out_size)
{
    fi_htab *tbl;
    fi_sbuf sb;
    long idx;

    if (dib == NULL || out_buf == NULL || out_size == NULL) {
        return 0;
    }
    *out_buf  = NULL;
    *out_size = 0;

    tbl = fi_bitmap_get_md_table((freeimg_bitmap *)dib, FREEIMG_MD_IPTC, 0);
    if (tbl == NULL || tbl->size == 0) {
        return 0;
    }

    fi_sbuf_init(&sb);
    for (idx = fi_htab_first(tbl); idx >= 0L; idx = fi_htab_next(tbl, idx)) {
        const freeimg_tag *tag = (const freeimg_tag *)fi_htab_bucket_val(tbl, idx);
        fi_u16 tid;
        fi_u32 len;
        fi_u8 hdr[5];
        if (tag == NULL || freeimg_get_tag_value(tag) == NULL) {
            continue;
        }
        tid = freeimg_get_tag_id(tag);
        if (tid == 0U) {
            const fi_tag_info *info = fi_tag_lookup_key(FREEIMG_MD_IPTC, freeimg_get_tag_key(tag));
            if (info != NULL) {
                tid = info->id;
            }
        }
        if ((tid >> 8) != 2U) {
            continue;
        }
        len = freeimg_get_tag_length(tag);
        if (freeimg_get_tag_type(tag) == FREEIMG_MDT_ASCII && len > 0U &&
            ((const char *)freeimg_get_tag_value(tag))[len - 1U] == '\0') {
            len--;
        }
        if (len == 0U || len > 32767U) {
            continue;
        }
        hdr[0] = 0x1CU;
        hdr[1] = (fi_u8)(tid >> 8);
        hdr[2] = (fi_u8)(tid & 0xFFU);
        fi_write_be16(hdr + 3, (fi_u16)len);
        if (fi_sbuf_append(&sb, (const char *)hdr, 5) != 0 ||
            fi_sbuf_append(&sb, (const char *)freeimg_get_tag_value(tag), (size_t)len) != 0) {
            fi_sbuf_free(&sb);
            return 0;
        }
    }

    if (sb.len == 0) {
        fi_sbuf_free(&sb);
        return 0;
    }
    *out_buf  = (fi_u8 *)sb.data;
    *out_size = sb.len;
    return 1;
}

/* =========================================================================
 * High-Level GPS Geotagging API (Decimal Degrees <-> EXIF 2.32 DMS)
 * ========================================================================= */
double EXPORT freeimg_gps_dms_to_deg(double deg, double min, double sec, char ref)
{
    double val = fabs(deg) + (fabs(min) / 60.0) + (fabs(sec) / 3600.0);
    if (ref == 'S' || ref == 's' || ref == 'W' || ref == 'w') {
        val = -val;
    }
    return val;
}

void EXPORT freeimg_gps_deg_to_dms(double decimal_deg, int is_latitude,
                                   double *deg, double *min, double *sec, char *ref)
{
    double a = fabs(decimal_deg);
    double d = floor(a);
    double m_full = (a - d) * 60.0;
    double m = floor(m_full);
    double s = (m_full - m) * 60.0;

    if (s >= 59.99995) {
        s = 0.0;
        m += 1.0;
        if (m >= 60.0) {
            m = 0.0;
            d += 1.0;
        }
    }
    if (deg != NULL) *deg = d;
    if (min != NULL) *min = m;
    if (sec != NULL) *sec = s;
    if (ref != NULL) {
        if (is_latitude) {
            *ref = (decimal_deg < 0.0) ? 'S' : 'N';
        } else {
            *ref = (decimal_deg < 0.0) ? 'W' : 'E';
        }
    }
}

static int fi_gps_read_rational(const freeimg_tag *tag, unsigned int idx, double *out)
{
    const fi_u32 *r;
    if (tag == NULL || freeimg_get_tag_value(tag) == NULL ||
        freeimg_get_tag_type(tag) != FREEIMG_MDT_RATIONAL ||
        idx >= freeimg_get_tag_count(tag)) {
        return 0;
    }
    r = (const fi_u32 *)freeimg_get_tag_value(tag);
    if (r[idx * 2U + 1U] == 0U) {
        *out = 0.0;
        return 1;
    }
    *out = (double)r[idx * 2U] / (double)r[idx * 2U + 1U];
    return 1;
}

static int fi_gps_set_tag_raw(freeimg_bitmap *dib, fi_u16 id, const char *key,
                              freeimg_md_type type, fi_u32 count, fi_u32 length,
                              const void *value)
{
    freeimg_tag *tag = freeimg_create_tag();
    const fi_tag_info *info;
    int ok;

    if (tag == NULL) {
        return 0;
    }
    info = fi_tag_lookup_id(FREEIMG_MD_EXIF_GPS, id);
    freeimg_set_tag_id(tag, id);
    freeimg_set_tag_key(tag, (info != NULL) ? info->key : key);
    if (info != NULL && info->description != NULL) {
        freeimg_set_tag_description(tag, info->description);
    }
    freeimg_set_tag_type(tag, type);
    freeimg_set_tag_count(tag, count);
    freeimg_set_tag_length(tag, length);
    freeimg_set_tag_value(tag, value);

    ok = freeimg_set_metadata(FREEIMG_MD_EXIF_GPS, dib,
                              (info != NULL) ? info->key : key, tag);
    freeimg_delete_tag(tag);
    return ok;
}

int EXPORT freeimg_gps_get(const freeimg_bitmap *dib, freeimg_gps_info *out)
{
    freeimg_tag *t_lat = NULL, *t_lat_ref = NULL;
    freeimg_tag *t_lon = NULL, *t_lon_ref = NULL;
    freeimg_tag *t = NULL, *t2 = NULL;

    if (dib == NULL || out == NULL) {
        return 0;
    }
    memset(out, 0, sizeof(*out));
    out->img_direction_ref = 'T';
    out->track_ref         = 'T';

    if (freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSLatitude", &t_lat) &&
        freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSLongitude", &t_lon)) {
        double d = 0.0, m = 0.0, s = 0.0;
        char lat_ref = 'N', lon_ref = 'E';

        if (freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSLatitudeRef", &t_lat_ref) &&
            freeimg_get_tag_value(t_lat_ref) != NULL) {
            lat_ref = ((const char *)freeimg_get_tag_value(t_lat_ref))[0];
        }
        if (freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSLongitudeRef", &t_lon_ref) &&
            freeimg_get_tag_value(t_lon_ref) != NULL) {
            lon_ref = ((const char *)freeimg_get_tag_value(t_lon_ref))[0];
        }

        if (fi_gps_read_rational(t_lat, 0, &d) &&
            fi_gps_read_rational(t_lat, 1, &m) &&
            fi_gps_read_rational(t_lat, 2, &s)) {
            out->latitude = freeimg_gps_dms_to_deg(d, m, s, lat_ref);
            if (fi_gps_read_rational(t_lon, 0, &d) &&
                fi_gps_read_rational(t_lon, 1, &m) &&
                fi_gps_read_rational(t_lon, 2, &s)) {
                out->longitude   = freeimg_gps_dms_to_deg(d, m, s, lon_ref);
                out->has_lat_lon = 1;
            }
        }
    }

    if (freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSAltitude", &t)) {
        double alt = 0.0;
        if (fi_gps_read_rational(t, 0, &alt)) {
            if (freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSAltitudeRef", &t2) &&
                freeimg_get_tag_value(t2) != NULL) {
                fi_u8 aref = ((const fi_u8 *)freeimg_get_tag_value(t2))[0];
                if (aref == 1U) {
                    alt = -alt;
                }
            }
            out->altitude     = alt;
            out->has_altitude = 1;
        }
    }

    if (freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSTimeStamp", &t)) {
        double hh = 0.0, mm = 0.0, ss = 0.0;
        if (fi_gps_read_rational(t, 0, &hh) &&
            fi_gps_read_rational(t, 1, &mm) &&
            fi_gps_read_rational(t, 2, &ss)) {
            out->hour          = (int)hh;
            out->minute        = (int)mm;
            out->second        = ss;
            out->has_timestamp = 1;
        }
    }
    if (freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSDateStamp", &t) &&
        freeimg_get_tag_value(t) != NULL) {
        const char *ds = (const char *)freeimg_get_tag_value(t);
        if (strlen(ds) >= 10) {
            out->year  = atoi(ds);
            out->month = atoi(ds + 5);
            out->day   = atoi(ds + 8);
            out->has_timestamp = 1;
        }
    }

    if (freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSImgDirection", &t)) {
        if (fi_gps_read_rational(t, 0, &out->img_direction)) {
            out->has_img_direction = 1;
            if (freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSImgDirectionRef", &t2) &&
                freeimg_get_tag_value(t2) != NULL) {
                out->img_direction_ref = ((const char *)freeimg_get_tag_value(t2))[0];
            }
        }
    }

    if (freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSSpeed", &t)) {
        double spd = 0.0;
        if (fi_gps_read_rational(t, 0, &spd)) {
            char sref = 'K';
            if (freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSSpeedRef", &t2) &&
                freeimg_get_tag_value(t2) != NULL) {
                sref = ((const char *)freeimg_get_tag_value(t2))[0];
            }
            if (sref == 'M' || sref == 'm') {
                spd *= 1.609344;
            } else if (sref == 'N' || sref == 'n') {
                spd *= 1.852;
            }
            out->speed_kmh = spd;
            out->has_speed = 1;
        }
    }

    if (freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSTrack", &t)) {
        if (fi_gps_read_rational(t, 0, &out->track)) {
            out->has_track = 1;
            if (freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSTrackRef", &t2) &&
                freeimg_get_tag_value(t2) != NULL) {
                out->track_ref = ((const char *)freeimg_get_tag_value(t2))[0];
            }
        }
    }

    if (freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSDOP", &t)) {
        if (fi_gps_read_rational(t, 0, &out->dop)) {
            out->has_dop = 1;
        }
    }

    if (freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSHPositioningError", &t)) {
        if (fi_gps_read_rational(t, 0, &out->h_positioning_error)) {
            out->has_h_error = 1;
        }
    }

    if (freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSSatellites", &t) &&
        freeimg_get_tag_value(t) != NULL) {
        fi_strlcpy(out->satellites, (const char *)freeimg_get_tag_value(t), sizeof(out->satellites));
    }
    if (freeimg_get_metadata(FREEIMG_MD_EXIF_GPS, dib, "GPSMapDatum", &t) &&
        freeimg_get_tag_value(t) != NULL) {
        fi_strlcpy(out->map_datum, (const char *)freeimg_get_tag_value(t), sizeof(out->map_datum));
    }

    return (out->has_lat_lon || out->has_altitude || out->has_timestamp ||
            out->has_img_direction || out->has_speed || out->has_track ||
            out->has_dop || out->has_h_error) ? 1 : 0;
}

int EXPORT freeimg_gps_set(freeimg_bitmap *dib, const freeimg_gps_info *info)
{
    static const fi_u8 gps_ver[4] = { 2, 3, 0, 0 };

    if (dib == NULL || info == NULL) {
        return 0;
    }

    /* Always write GPSVersionID 2.3.0.0 */
    fi_gps_set_tag_raw(dib, 0x0000U, "GPSVersionID", FREEIMG_MDT_BYTE, 4U, 4U, gps_ver);

    if (info->has_lat_lon) {
        double d, m, s;
        char ref_str[2];
        fi_u32 rat[6];

        freeimg_gps_deg_to_dms(info->latitude, 1, &d, &m, &s, &ref_str[0]);
        ref_str[1] = '\0';
        rat[0] = (fi_u32)d;              rat[1] = 1U;
        rat[2] = (fi_u32)m;              rat[3] = 1U;
        rat[4] = (fi_u32)(s * 10000.0 + 0.5); rat[5] = 10000U;
        fi_gps_set_tag_raw(dib, 0x0001U, "GPSLatitudeRef", FREEIMG_MDT_ASCII, 2U, 2U, ref_str);
        fi_gps_set_tag_raw(dib, 0x0002U, "GPSLatitude",    FREEIMG_MDT_RATIONAL, 3U, 24U, rat);

        freeimg_gps_deg_to_dms(info->longitude, 0, &d, &m, &s, &ref_str[0]);
        ref_str[1] = '\0';
        rat[0] = (fi_u32)d;              rat[1] = 1U;
        rat[2] = (fi_u32)m;              rat[3] = 1U;
        rat[4] = (fi_u32)(s * 10000.0 + 0.5); rat[5] = 10000U;
        fi_gps_set_tag_raw(dib, 0x0003U, "GPSLongitudeRef", FREEIMG_MDT_ASCII, 2U, 2U, ref_str);
        fi_gps_set_tag_raw(dib, 0x0004U, "GPSLongitude",    FREEIMG_MDT_RATIONAL, 3U, 24U, rat);
    }

    if (info->has_altitude) {
        fi_u8 alt_ref = (info->altitude < 0.0) ? 1U : 0U;
        fi_u32 rat[2];
        rat[0] = (fi_u32)(fabs(info->altitude) * 1000.0 + 0.5);
        rat[1] = 1000U;
        fi_gps_set_tag_raw(dib, 0x0005U, "GPSAltitudeRef", FREEIMG_MDT_BYTE, 1U, 1U, &alt_ref);
        fi_gps_set_tag_raw(dib, 0x0006U, "GPSAltitude",    FREEIMG_MDT_RATIONAL, 1U, 8U, rat);
    }

    if (info->has_timestamp) {
        fi_u32 ts[6];
        char ds[16];
        ts[0] = (fi_u32)(info->hour >= 0 ? info->hour : 0);     ts[1] = 1U;
        ts[2] = (fi_u32)(info->minute >= 0 ? info->minute : 0); ts[3] = 1U;
        ts[4] = (fi_u32)(fabs(info->second) * 1000.0 + 0.5);    ts[5] = 1000U;
        fi_gps_set_tag_raw(dib, 0x0007U, "GPSTimeStamp", FREEIMG_MDT_RATIONAL, 3U, 24U, ts);
        if (info->year > 0) {
            freeimg_snprintf(ds, sizeof(ds), "%04d:%02d:%02d",
                             info->year, info->month, info->day);
            fi_gps_set_tag_raw(dib, 0x001DU, "GPSDateStamp", FREEIMG_MDT_ASCII, 11U, 11U, ds);
        }
    }

    if (info->has_img_direction) {
        char ref_str[2];
        fi_u32 rat[2];
        ref_str[0] = (info->img_direction_ref == 'M') ? 'M' : 'T';
        ref_str[1] = '\0';
        rat[0] = (fi_u32)(fabs(info->img_direction) * 100.0 + 0.5);
        rat[1] = 100U;
        fi_gps_set_tag_raw(dib, 0x0010U, "GPSImgDirectionRef", FREEIMG_MDT_ASCII, 2U, 2U, ref_str);
        fi_gps_set_tag_raw(dib, 0x0011U, "GPSImgDirection",    FREEIMG_MDT_RATIONAL, 1U, 8U, rat);
    }

    if (info->has_speed) {
        static const char kref[2] = "K";
        fi_u32 rat[2];
        rat[0] = (fi_u32)(fabs(info->speed_kmh) * 1000.0 + 0.5);
        rat[1] = 1000U;
        fi_gps_set_tag_raw(dib, 0x000CU, "GPSSpeedRef", FREEIMG_MDT_ASCII, 2U, 2U, kref);
        fi_gps_set_tag_raw(dib, 0x000DU, "GPSSpeed",    FREEIMG_MDT_RATIONAL, 1U, 8U, rat);
    }

    if (info->has_track) {
        char ref_str[2];
        fi_u32 rat[2];
        ref_str[0] = (info->track_ref == 'M') ? 'M' : 'T';
        ref_str[1] = '\0';
        rat[0] = (fi_u32)(fabs(info->track) * 100.0 + 0.5);
        rat[1] = 100U;
        fi_gps_set_tag_raw(dib, 0x000EU, "GPSTrackRef", FREEIMG_MDT_ASCII, 2U, 2U, ref_str);
        fi_gps_set_tag_raw(dib, 0x000FU, "GPSTrack",    FREEIMG_MDT_RATIONAL, 1U, 8U, rat);
    }

    if (info->has_dop) {
        fi_u32 rat[2];
        rat[0] = (fi_u32)(fabs(info->dop) * 1000.0 + 0.5);
        rat[1] = 1000U;
        fi_gps_set_tag_raw(dib, 0x000BU, "GPSDOP", FREEIMG_MDT_RATIONAL, 1U, 8U, rat);
    }

    if (info->has_h_error) {
        fi_u32 rat[2];
        rat[0] = (fi_u32)(fabs(info->h_positioning_error) * 1000.0 + 0.5);
        rat[1] = 1000U;
        fi_gps_set_tag_raw(dib, 0x001FU, "GPSHPositioningError", FREEIMG_MDT_RATIONAL, 1U, 8U, rat);
    }

    if (info->satellites[0] != '\0') {
        fi_u32 n = (fi_u32)(strlen(info->satellites) + 1);
        fi_gps_set_tag_raw(dib, 0x0008U, "GPSSatellites", FREEIMG_MDT_ASCII, n, n, info->satellites);
    }
    if (info->map_datum[0] != '\0') {
        fi_u32 n = (fi_u32)(strlen(info->map_datum) + 1);
        fi_gps_set_tag_raw(dib, 0x0012U, "GPSMapDatum", FREEIMG_MDT_ASCII, n, n, info->map_datum);
    } else if (info->has_lat_lon) {
        static const char wgs84[] = "WGS-84";
        fi_gps_set_tag_raw(dib, 0x0012U, "GPSMapDatum", FREEIMG_MDT_ASCII, 7U, 7U, wgs84);
    }

    return 1;
}

int EXPORT freeimg_gps_get_coords(const freeimg_bitmap *dib,
                                  double *lat_deg,
                                  double *lon_deg,
                                  double *alt_m,
                                  int *has_alt)
{
    freeimg_gps_info info;
    if (!freeimg_gps_get(dib, &info) || !info.has_lat_lon) {
        return 0;
    }
    if (lat_deg != NULL) *lat_deg = info.latitude;
    if (lon_deg != NULL) *lon_deg = info.longitude;
    if (alt_m != NULL)   *alt_m   = info.has_altitude ? info.altitude : 0.0;
    if (has_alt != NULL) *has_alt = info.has_altitude;
    return 1;
}

int EXPORT freeimg_gps_set_coords(freeimg_bitmap *dib,
                                  double lat_deg,
                                  double lon_deg,
                                  double alt_m,
                                  int has_alt)
{
    freeimg_gps_info info;
    memset(&info, 0, sizeof(info));
    info.has_lat_lon  = 1;
    info.latitude     = lat_deg;
    info.longitude    = lon_deg;
    info.has_altitude = has_alt ? 1 : 0;
    info.altitude     = alt_m;
    return freeimg_gps_set(dib, &info);
}

static void fi_gps_clear_key_cb(void *ptr, void *user_ctx)
{
    (void)user_ctx;
    g_freeimg_alloc.free_fn(ptr);
}

static void fi_gps_clear_val_cb(void *ptr, void *user_ctx)
{
    (void)user_ctx;
    freeimg_delete_tag((freeimg_tag *)ptr);
}

void EXPORT freeimg_gps_clear(freeimg_bitmap *dib)
{
    fi_htab *tbl;
    if (dib == NULL) {
        return;
    }
    tbl = fi_bitmap_get_md_table(dib, FREEIMG_MD_EXIF_GPS, 0);
    if (tbl != NULL) {
        fi_htab_clear(tbl, fi_gps_clear_key_cb, fi_gps_clear_val_cb);
    }
}

size_t EXPORT freeimg_gps_format(const freeimg_gps_info *info, char *buf, size_t buf_size)
{
    double ld, lm, ls, od, om, os;
    char lref, oref;

    if (buf == NULL || buf_size == 0) {
        return 0;
    }
    buf[0] = '\0';
    if (info == NULL || !info->has_lat_lon) {
        return 0;
    }
    freeimg_gps_deg_to_dms(info->latitude,  1, &ld, &lm, &ls, &lref);
    freeimg_gps_deg_to_dms(info->longitude, 0, &od, &om, &os, &oref);

    if (info->has_altitude) {
        return freeimg_snprintf(buf, buf_size,
                                "%.0f deg %.0f' %.2f\" %c, %.0f deg %.0f' %.2f\" %c (%.1f m)",
                                ld, lm, ls, lref, od, om, os, oref, info->altitude);
    }
    return freeimg_snprintf(buf, buf_size,
                            "%.0f deg %.0f' %.2f\" %c, %.0f deg %.0f' %.2f\" %c",
                            ld, lm, ls, lref, od, om, os, oref);
}
