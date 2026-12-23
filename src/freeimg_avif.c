/******************************************************************************
 * MIT License
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 ******************************************************************************/

/**
 * @file freeimg_avif.c
 * @brief Pure ANSI C89 ISOBMFF / MIAF AVIF container demuxer, muxer, and
 *        planar YUV/GBR <-> bitmap color conversion routines.
 */

#include "freeimg_avif.h"
#include "freeimg_alloc.h"
#include "freeimg_bitmap.h"
#include "freeimg_log.h"
#include "core/fi_sbuf.h"

#include <string.h>

/* =========================================================================
 * Big-Endian & FourCC Helpers
 * ========================================================================= */

#define AVIF_4CC(a, b, c, d) \
    (((fi_u32)(fi_u8)(a) << 24) | ((fi_u32)(fi_u8)(b) << 16) | \
     ((fi_u32)(fi_u8)(c) << 8)  |  (fi_u32)(fi_u8)(d))

static fi_u64 avif_read_be_n(const fi_u8 *p, unsigned int n) {
    fi_u64 v = 0;
    unsigned int i;
    for (i = 0; i < n; i++) {
        v = (v << 8) | (fi_u64)p[i];
    }
    return v;
}

typedef struct avif_box {
    fi_u32 type;
    size_t hdr_size;
    size_t payload_off;
    size_t payload_len;
    size_t next_off;
} avif_box;

static int avif_next_box(const fi_u8 *buf, size_t start, size_t end, avif_box *box) {
    fi_u32 sz32;
    fi_u64 sz64;
    size_t hsz = 8;

    if (start + 8 > end) return 0;
    sz32 = fi_read_be32(buf + start);
    box->type = fi_read_be32(buf + start + 4);
    if (sz32 == 1U) {
        if (start + 16 > end) return 0;
        sz64 = ((fi_u64)fi_read_be32(buf + start + 8) << 32) |
                (fi_u64)fi_read_be32(buf + start + 12);
        hsz = 16;
        if (sz64 < 16 || sz64 > (fi_u64)(end - start)) return 0;
    } else if (sz32 == 0U) {
        sz64 = (fi_u64)(end - start);
    } else {
        if (sz32 < 8U || (size_t)sz32 > end - start) return 0;
        sz64 = (fi_u64)sz32;
    }

    if (box->type == AVIF_4CC('u','u','i','d')) {
        if (hsz + 16 > (size_t)sz64) return 0;
        hsz += 16;
    }

    box->hdr_size    = hsz;
    box->payload_off = start + hsz;
    box->payload_len = (size_t)sz64 - hsz;
    box->next_off    = start + (size_t)sz64;
    return 1;
}

/* =========================================================================
 * Validation
 * ========================================================================= */

int fi_avif_validate_stream(const freeimg_io *io, freeimg_handle handle) {
    fi_u8 hdr[64];
    long start_pos;
    unsigned int n;
    fi_u32 box_sz, btype, major;
    size_t off;

    if (!io || !handle) return 0;
    start_pos = io->tell_proc(handle);
    n = io->read_proc(hdr, 1U, (unsigned int)sizeof(hdr), handle);
    io->seek_proc(handle, start_pos, SEEK_SET);
    if (n < 16U) return 0;

    box_sz = fi_read_be32(hdr + 0);
    btype  = fi_read_be32(hdr + 4);
    if (btype != AVIF_4CC('f','t','y','p') || box_sz < 16U) return 0;

    major = fi_read_be32(hdr + 8);
    if (major == AVIF_4CC('a','v','i','f') || major == AVIF_4CC('a','v','i','s')) {
        return 1;
    }
    /* Check compatible brands inside ftyp */
    if (box_sz > (fi_u32)n) box_sz = (fi_u32)n;
    for (off = 16; off + 4 <= (size_t)box_sz; off += 4) {
        fi_u32 brand = fi_read_be32(hdr + off);
        if (brand == AVIF_4CC('a','v','i','f') || brand == AVIF_4CC('a','v','i','s')) {
            return 1;
        }
    }
    return 0;
}

/* =========================================================================
 * ISOBMFF Meta Item / Reference / Property Tables (Bounded & Dynamic)
 * ========================================================================= */

#define AVIF_MAX_ITEMS   256
#define AVIF_MAX_PROPS   128
#define AVIF_MAX_REFS    256
#define AVIF_MAX_EXTENTS 16

typedef struct avif_extent {
    size_t offset;
    size_t length;
} avif_extent;

typedef struct avif_item {
    fi_u32      id;
    fi_u32      type;            /* av01, grid, Exif, mime */
    int         is_xmp;
    fi_u8       construction;    /* 0 = file offset, 1 = idat offset */
    size_t      base_offset;
    avif_extent extents[AVIF_MAX_EXTENTS];
    int         num_extents;
    int         prop_indices[32]; /* 1-based ipco indices */
    int         num_props;
} avif_item;

typedef struct avif_prop {
    fi_u32 type;
    size_t off;
    size_t len;
} avif_prop;

typedef struct avif_ref {
    fi_u32 type; /* dimg, auxl, cdsc */
    fi_u32 from_id;
    fi_u32 to_id;
} avif_ref;

typedef struct avif_meta_state {
    fi_u32    primary_id;
    int       has_primary;
    size_t    idat_off;
    size_t    idat_len;
    avif_item items[AVIF_MAX_ITEMS];
    int       num_items;
    avif_prop props[AVIF_MAX_PROPS];
    int       num_props;
    avif_ref  refs[AVIF_MAX_REFS];
    int       num_refs;
} avif_meta_state;

static avif_item *avif_find_or_add_item(avif_meta_state *ms, fi_u32 id) {
    int i;
    for (i = 0; i < ms->num_items; i++) {
        if (ms->items[i].id == id) return &ms->items[i];
    }
    if (ms->num_items >= AVIF_MAX_ITEMS) return NULL;
    {
        avif_item *it = &ms->items[ms->num_items++];
        memset(it, 0, sizeof(*it));
        it->id = id;
        return it;
    }
}

static const avif_item *avif_find_item(const avif_meta_state *ms, fi_u32 id) {
    int i;
    for (i = 0; i < ms->num_items; i++) {
        if (ms->items[i].id == id) return &ms->items[i];
    }
    return NULL;
}

static int avif_read_item_payload(const fi_u8 *buf, size_t len,
                                  const avif_meta_state *ms,
                                  const avif_item *it,
                                  fi_avif_blob *out) {
    size_t total = 0;
    int i;
    fi_u8 *dst;
    size_t pos = 0;

    out->data = NULL;
    out->size = 0;
    if (!it || it->num_extents <= 0) return 0;

    for (i = 0; i < it->num_extents; i++) {
        size_t ext_off = it->base_offset + it->extents[i].offset;
        size_t ext_len = it->extents[i].length;
        if (it->construction == 1) {
            if (ext_off > ms->idat_len || ext_len > ms->idat_len - ext_off) return 0;
            ext_off += ms->idat_off;
        }
        if (ext_off > len || ext_len > len - ext_off) return 0;
        total += ext_len;
    }
    if (total == 0) return 0;

    dst = (fi_u8 *)g_freeimg_alloc.malloc_fn(total);
    if (!dst) return 0;

    for (i = 0; i < it->num_extents; i++) {
        size_t ext_off = it->base_offset + it->extents[i].offset;
        size_t ext_len = it->extents[i].length;
        if (it->construction == 1) ext_off += ms->idat_off;
        memcpy(dst + pos, buf + ext_off, ext_len);
        pos += ext_len;
    }

    out->data = dst;
    out->size = total;
    return 1;
}

static void avif_parse_iinf(const fi_u8 *buf, size_t off, size_t len, avif_meta_state *ms) {
    fi_u8 ver;
    fi_u32 count, k;
    size_t pos;

    if (len < 6) return;
    ver = buf[off];
    if (ver == 0) {
        count = fi_read_be16(buf + off + 4);
        pos = off + 6;
    } else {
        if (len < 8) return;
        count = fi_read_be32(buf + off + 4);
        pos = off + 8;
    }

    for (k = 0; k < count && pos < off + len; k++) {
        avif_box ib;
        if (!avif_next_box(buf, pos, off + len, &ib)) break;
        if (ib.type == AVIF_4CC('i','n','f','e') && ib.payload_len >= 12) {
            fi_u8 iver = buf[ib.payload_off];
            if (iver == 2 || iver == 3) {
                size_t p = ib.payload_off + 4;
                size_t iend = ib.payload_off + ib.payload_len;
                fi_u32 iid = (iver == 2) ? (fi_u32)fi_read_be16(buf + p) : fi_read_be32(buf + p);
                fi_u32 itype;
                avif_item *it;
                p += (iver == 2) ? 2 : 4;
                p += 2; /* item_protection_index */
                if (p + 4 <= iend) {
                    itype = fi_read_be32(buf + p);
                    p += 4;
                    it = avif_find_or_add_item(ms, iid);
                    if (it) {
                        it->type = itype;
                        if (itype == AVIF_4CC('m','i','m','e')) {
                            /* Skip item_name NUL-terminated string, inspect content_type */
                            while (p < iend && buf[p] != 0) p++;
                            if (p < iend) p++;
                            if (p + 19 <= iend &&
                                memcmp(buf + p, "application/rdf+xml", 19) == 0) {
                                it->is_xmp = 1;
                            }
                        }
                    }
                }
            }
        }
        pos = ib.next_off;
    }
}

static void avif_parse_iloc(const fi_u8 *buf, size_t off, size_t len, avif_meta_state *ms) {
    fi_u8 ver;
    unsigned int off_sz, len_sz, base_sz, idx_sz;
    fi_u32 item_cnt, k;
    size_t pos, end = off + len;

    if (len < 8) return;
    ver = buf[off];
    off_sz  = (buf[off + 4] >> 4) & 0x0FU;
    len_sz  =  buf[off + 4] & 0x0FU;
    base_sz = (buf[off + 5] >> 4) & 0x0FU;
    idx_sz  = (ver == 1 || ver == 2) ? (buf[off + 5] & 0x0FU) : 0U;

    if (ver < 2) {
        if (len < 8) return;
        item_cnt = fi_read_be16(buf + off + 6);
        pos = off + 8;
    } else {
        if (len < 10) return;
        item_cnt = fi_read_be32(buf + off + 6);
        pos = off + 10;
    }

    for (k = 0; k < item_cnt && pos < end; k++) {
        fi_u32 iid;
        fi_u8 cm = 0;
        fi_u64 base_off = 0;
        fi_u16 ext_cnt, e;
        avif_item *it;

        if (ver < 2) {
            if (pos + 2 > end) break;
            iid = fi_read_be16(buf + pos);
            pos += 2;
        } else {
            if (pos + 4 > end) break;
            iid = fi_read_be32(buf + pos);
            pos += 4;
        }
        if (ver == 1 || ver == 2) {
            if (pos + 2 > end) break;
            cm = (fi_u8)(fi_read_be16(buf + pos) & 0x0FU);
            pos += 2;
        }
        if (pos + 2 + base_sz + 2 > end) break;
        pos += 2; /* data_reference_index */
        base_off = (base_sz > 0) ? avif_read_be_n(buf + pos, base_sz) : 0;
        pos += base_sz;
        ext_cnt = fi_read_be16(buf + pos);
        pos += 2;

        it = avif_find_or_add_item(ms, iid);
        if (it) {
            it->construction = cm;
            it->base_offset  = (size_t)base_off;
            it->num_extents  = 0;
        }

        for (e = 0; e < ext_cnt; e++) {
            fi_u64 eoff, elen;
            if (pos + idx_sz + off_sz + len_sz > end) return;
            pos += idx_sz;
            eoff = (off_sz > 0) ? avif_read_be_n(buf + pos, off_sz) : 0;
            pos += off_sz;
            elen = (len_sz > 0) ? avif_read_be_n(buf + pos, len_sz) : 0;
            pos += len_sz;
            if (it && it->num_extents < AVIF_MAX_EXTENTS) {
                it->extents[it->num_extents].offset = (size_t)eoff;
                it->extents[it->num_extents].length = (size_t)elen;
                it->num_extents++;
            }
        }
    }
}

static void avif_parse_iref(const fi_u8 *buf, size_t off, size_t len, avif_meta_state *ms) {
    fi_u8 ver;
    size_t pos, end = off + len;

    if (len < 4) return;
    ver = buf[off];
    pos = off + 4;

    while (pos < end) {
        avif_box rb;
        size_t p, rend;
        fi_u32 from_id;
        fi_u16 rcnt, r;

        if (!avif_next_box(buf, pos, end, &rb)) break;
        p = rb.payload_off;
        rend = rb.payload_off + rb.payload_len;

        if (ver == 0) {
            if (p + 4 <= rend) {
                from_id = fi_read_be16(buf + p); p += 2;
                rcnt = fi_read_be16(buf + p); p += 2;
                for (r = 0; r < rcnt && p + 2 <= rend; r++) {
                    fi_u32 to_id = fi_read_be16(buf + p); p += 2;
                    if (ms->num_refs < AVIF_MAX_REFS) {
                        ms->refs[ms->num_refs].type    = rb.type;
                        ms->refs[ms->num_refs].from_id = from_id;
                        ms->refs[ms->num_refs].to_id   = to_id;
                        ms->num_refs++;
                    }
                }
            }
        } else {
            if (p + 6 <= rend) {
                from_id = fi_read_be32(buf + p); p += 4;
                rcnt = fi_read_be16(buf + p); p += 2;
                for (r = 0; r < rcnt && p + 4 <= rend; r++) {
                    fi_u32 to_id = fi_read_be32(buf + p); p += 4;
                    if (ms->num_refs < AVIF_MAX_REFS) {
                        ms->refs[ms->num_refs].type    = rb.type;
                        ms->refs[ms->num_refs].from_id = from_id;
                        ms->refs[ms->num_refs].to_id   = to_id;
                        ms->num_refs++;
                    }
                }
            }
        }
        pos = rb.next_off;
    }
}

static void avif_parse_iprp(const fi_u8 *buf, size_t off, size_t len, avif_meta_state *ms) {
    size_t pos = off, end = off + len;

    while (pos < end) {
        avif_box sub;
        if (!avif_next_box(buf, pos, end, &sub)) break;
        if (sub.type == AVIF_4CC('i','p','c','o')) {
            size_t p = sub.payload_off;
            size_t pend = sub.payload_off + sub.payload_len;
            while (p < pend) {
                avif_box pb;
                if (!avif_next_box(buf, p, pend, &pb)) break;
                if (ms->num_props < AVIF_MAX_PROPS) {
                    ms->props[ms->num_props].type = pb.type;
                    ms->props[ms->num_props].off  = pb.payload_off;
                    ms->props[ms->num_props].len  = pb.payload_len;
                    ms->num_props++;
                }
                p = pb.next_off;
            }
        } else if (sub.type == AVIF_4CC('i','p','m','a') && sub.payload_len >= 8) {
            fi_u8 ver = buf[sub.payload_off];
            fi_u32 flags = ((fi_u32)buf[sub.payload_off + 1] << 16) |
                           ((fi_u32)buf[sub.payload_off + 2] << 8)  |
                            (fi_u32)buf[sub.payload_off + 3];
            fi_u32 ecnt = fi_read_be32(buf + sub.payload_off + 4);
            size_t p = sub.payload_off + 8;
            size_t pend = sub.payload_off + sub.payload_len;
            fi_u32 e;
            for (e = 0; e < ecnt && p < pend; e++) {
                fi_u32 iid;
                fi_u8 acnt, a;
                avif_item *it;
                if (ver < 1) {
                    if (p + 2 > pend) break;
                    iid = fi_read_be16(buf + p); p += 2;
                } else {
                    if (p + 4 > pend) break;
                    iid = fi_read_be32(buf + p); p += 4;
                }
                if (p + 1 > pend) break;
                acnt = buf[p++];
                it = avif_find_or_add_item(ms, iid);
                for (a = 0; a < acnt; a++) {
                    int pidx;
                    if (flags & 1U) {
                        if (p + 2 > pend) return;
                        pidx = (int)(fi_read_be16(buf + p) & 0x7FFFU);
                        p += 2;
                    } else {
                        if (p + 1 > pend) return;
                        pidx = (int)(buf[p++] & 0x7FU);
                    }
                    if (it && it->num_props < 32 && pidx > 0) {
                        it->prop_indices[it->num_props++] = pidx;
                    }
                }
            }
        }
        pos = sub.next_off;
    }
}

static int avif_extract_plane_item(const fi_u8 *buf, size_t len,
                                   const avif_meta_state *ms,
                                   const avif_item *it,
                                   fi_avif_plane_item *out) {
    memset(out, 0, sizeof(*out));
    if (!it) return 0;

    if (it->type == AVIF_4CC('a','v','0','1')) {
        out->tiles = (fi_avif_blob *)g_freeimg_alloc.calloc_fn(1, sizeof(fi_avif_blob));
        if (!out->tiles) return 0;
        if (!avif_read_item_payload(buf, len, ms, it, &out->tiles[0])) {
            g_freeimg_alloc.free_fn(out->tiles);
            out->tiles = NULL;
            return 0;
        }
        out->present    = 1;
        out->is_grid    = 0;
        out->tile_count = 1;
        return 1;
    }

    if (it->type == AVIF_4CC('g','r','i','d')) {
        fi_avif_blob gblob;
        fi_u8 gflags;
        fi_u32 rows, cols, ow, oh;
        size_t expected, idx = 0;
        int r;

        if (!avif_read_item_payload(buf, len, ms, it, &gblob)) return 0;
        if (gblob.size < 8) {
            g_freeimg_alloc.free_fn(gblob.data);
            return 0;
        }
        gflags = gblob.data[1];
        rows   = (fi_u32)gblob.data[2] + 1U;
        cols   = (fi_u32)gblob.data[3] + 1U;
        if (gflags & 1U) {
            if (gblob.size < 12) {
                g_freeimg_alloc.free_fn(gblob.data);
                return 0;
            }
            ow = fi_read_be32(gblob.data + 4);
            oh = fi_read_be32(gblob.data + 8);
        } else {
            ow = fi_read_be16(gblob.data + 4);
            oh = fi_read_be16(gblob.data + 6);
        }
        g_freeimg_alloc.free_fn(gblob.data);

        expected = (size_t)rows * (size_t)cols;
        if (expected == 0 || expected > AVIF_MAX_REFS) return 0;
        out->tiles = (fi_avif_blob *)g_freeimg_alloc.calloc_fn(expected, sizeof(fi_avif_blob));
        if (!out->tiles) return 0;

        for (r = 0; r < ms->num_refs && idx < expected; r++) {
            if (ms->refs[r].type == AVIF_4CC('d','i','m','g') &&
                ms->refs[r].from_id == it->id) {
                const avif_item *tile_it = avif_find_item(ms, ms->refs[r].to_id);
                if (!tile_it || !avif_read_item_payload(buf, len, ms, tile_it, &out->tiles[idx])) {
                    size_t j;
                    for (j = 0; j < idx; j++) g_freeimg_alloc.free_fn(out->tiles[j].data);
                    g_freeimg_alloc.free_fn(out->tiles);
                    out->tiles = NULL;
                    return 0;
                }
                idx++;
            }
        }
        if (idx != expected) {
            size_t j;
            for (j = 0; j < idx; j++) g_freeimg_alloc.free_fn(out->tiles[j].data);
            g_freeimg_alloc.free_fn(out->tiles);
            out->tiles = NULL;
            return 0;
        }
        out->present    = 1;
        out->is_grid    = 1;
        out->grid_rows  = rows;
        out->grid_cols  = cols;
        out->output_w   = ow;
        out->output_h   = oh;
        out->tile_count = expected;
        return 1;
    }

    return 0;
}

static int avif_item_is_alpha_aux(const fi_u8 *buf, const avif_meta_state *ms, const avif_item *it) {
    static const char alpha_urn[] = "urn:mpeg:mpegB:cicp:systems:auxiliary:alpha";
    size_t urn_len = sizeof(alpha_urn) - 1;
    int i;
    if (!it) return 0;
    for (i = 0; i < it->num_props; i++) {
        int pidx = it->prop_indices[i] - 1;
        if (pidx >= 0 && pidx < ms->num_props && ms->props[pidx].type == AVIF_4CC('a','u','x','C')) {
            const avif_prop *pr = &ms->props[pidx];
            if (pr->len >= 4 + urn_len &&
                memcmp(buf + pr->off + 4, alpha_urn, urn_len) == 0) {
                return 1;
            }
        }
    }
    return 0;
}

int fi_avif_demux(const fi_u8 *buf, size_t len, fi_avif_container *out) {
    avif_meta_state *ms;
    size_t pos = 0;
    int found_meta = 0;
    const avif_item *pri_item;
    int i;

    if (!buf || len < 16 || !out) return 0;
    memset(out, 0, sizeof(*out));
    out->bit_depth       = 8;
    out->color_primaries = 2;
    out->transfer_chars  = 2;
    out->matrix_coeffs   = 2;
    out->full_range      = 1;
    out->imir_axis       = -1;

    ms = (avif_meta_state *)g_freeimg_alloc.calloc_fn(1, sizeof(avif_meta_state));
    if (!ms) return 0;

    while (pos < len) {
        avif_box box;
        if (!avif_next_box(buf, pos, len, &box)) break;
        if (box.type == AVIF_4CC('m','e','t','a') && box.payload_len >= 4) {
            size_t mpos = box.payload_off + 4; /* Skip FullBox version+flags */
            size_t mend = box.payload_off + box.payload_len;
            found_meta = 1;
            while (mpos < mend) {
                avif_box mb;
                if (!avif_next_box(buf, mpos, mend, &mb)) break;
                switch (mb.type) {
                    case AVIF_4CC('p','i','t','m'):
                        if (mb.payload_len >= 6) {
                            fi_u8 pver = buf[mb.payload_off];
                            ms->primary_id = (pver == 0)
                                ? (fi_u32)fi_read_be16(buf + mb.payload_off + 4)
                                : ((mb.payload_len >= 8) ? fi_read_be32(buf + mb.payload_off + 4) : 0);
                            ms->has_primary = 1;
                        }
                        break;
                    case AVIF_4CC('i','i','n','f'):
                        avif_parse_iinf(buf, mb.payload_off, mb.payload_len, ms);
                        break;
                    case AVIF_4CC('i','l','o','c'):
                        avif_parse_iloc(buf, mb.payload_off, mb.payload_len, ms);
                        break;
                    case AVIF_4CC('i','d','a','t'):
                        ms->idat_off = mb.payload_off;
                        ms->idat_len = mb.payload_len;
                        break;
                    case AVIF_4CC('i','r','e','f'):
                        avif_parse_iref(buf, mb.payload_off, mb.payload_len, ms);
                        break;
                    case AVIF_4CC('i','p','r','p'):
                        avif_parse_iprp(buf, mb.payload_off, mb.payload_len, ms);
                        break;
                    default:
                        break;
                }
                mpos = mb.next_off;
            }
        }
        pos = box.next_off;
    }

    if (!found_meta || !ms->has_primary) {
        g_freeimg_alloc.free_fn(ms);
        return 0;
    }

    pri_item = avif_find_item(ms, ms->primary_id);
    if (!pri_item || !avif_extract_plane_item(buf, len, ms, pri_item, &out->color)) {
        g_freeimg_alloc.free_fn(ms);
        return 0;
    }

    /* Inspect primary item properties */
    for (i = 0; i < pri_item->num_props; i++) {
        int pidx = pri_item->prop_indices[i] - 1;
        const avif_prop *pr;
        if (pidx < 0 || pidx >= ms->num_props) continue;
        pr = &ms->props[pidx];
        switch (pr->type) {
            case AVIF_4CC('i','s','p','e'):
                if (pr->len >= 12) {
                    out->width  = fi_read_be32(buf + pr->off + 4);
                    out->height = fi_read_be32(buf + pr->off + 8);
                }
                break;
            case AVIF_4CC('p','i','x','i'):
                if (pr->len >= 6) {
                    fi_u8 nch = buf[pr->off + 4];
                    if (nch >= 1 && pr->len >= (size_t)(5 + nch)) {
                        out->bit_depth = buf[pr->off + 5];
                        if (nch == 1) out->is_monochrome = 1;
                    }
                }
                break;
            case AVIF_4CC('a','v','1','C'):
                if (pr->len >= 4) {
                    fi_u8 b2 = buf[pr->off + 2];
                    int hbd = (b2 >> 6) & 1;
                    int t12 = (b2 >> 5) & 1;
                    int mono = (b2 >> 4) & 1;
                    if (hbd) out->bit_depth = t12 ? 12 : 10;
                    if (mono) out->is_monochrome = 1;
                }
                break;
            case AVIF_4CC('c','o','l','r'):
                if (pr->len >= 4) {
                    fi_u32 ctype = fi_read_be32(buf + pr->off);
                    if (ctype == AVIF_4CC('n','c','l','x') && pr->len >= 11) {
                        out->color_primaries = fi_read_be16(buf + pr->off + 4);
                        out->transfer_chars  = fi_read_be16(buf + pr->off + 6);
                        out->matrix_coeffs   = fi_read_be16(buf + pr->off + 8);
                        out->full_range      = (buf[pr->off + 10] & 0x80U) ? 1 : 0;
                        out->has_nclx        = 1;
                    } else if ((ctype == AVIF_4CC('p','r','o','f') ||
                                ctype == AVIF_4CC('r','I','C','C')) &&
                               pr->len > 4 && !out->icc.data) {
                        size_t icc_len = pr->len - 4;
                        out->icc.data = (fi_u8 *)g_freeimg_alloc.malloc_fn(icc_len);
                        if (out->icc.data) {
                            memcpy(out->icc.data, buf + pr->off + 4, icc_len);
                            out->icc.size = icc_len;
                        }
                    }
                }
                break;
            case AVIF_4CC('i','r','o','t'):
                if (pr->len >= 1) {
                    out->irot_angle = (int)(buf[pr->off] & 3U) * 90;
                }
                break;
            case AVIF_4CC('i','m','i','r'):
                if (pr->len >= 1) {
                    out->imir_axis = (int)(buf[pr->off] & 1U);
                }
                break;
            case AVIF_4CC('c','l','a','p'):
                if (pr->len >= 32) {
                    fi_u32 wn = fi_read_be32(buf + pr->off + 0),  wd = fi_read_be32(buf + pr->off + 4);
                    fi_u32 hn = fi_read_be32(buf + pr->off + 8),  hd = fi_read_be32(buf + pr->off + 12);
                    fi_i32 xn = (fi_i32)fi_read_be32(buf + pr->off + 16), xd = (fi_i32)fi_read_be32(buf + pr->off + 20);
                    fi_i32 yn = (fi_i32)fi_read_be32(buf + pr->off + 24), yd = (fi_i32)fi_read_be32(buf + pr->off + 28);
                    if (wd != 0 && hd != 0 && xd != 0 && yd != 0) {
                        int cw = (int)(wn / wd);
                        int ch = (int)(hn / hd);
                        int xo = (int)(xn / xd);
                        int yo = (int)(yn / yd);
                        int full_w = (int)(out->width ? out->width : out->color.output_w);
                        int full_h = (int)(out->height ? out->height : out->color.output_h);
                        if (cw > 0 && ch > 0 && full_w >= cw && full_h >= ch) {
                            out->clap.present = 1;
                            out->clap.width   = cw;
                            out->clap.height  = ch;
                            out->clap.x_off   = (full_w - cw) / 2 + xo;
                            out->clap.y_off   = (full_h - ch) / 2 + yo;
                        }
                    }
                }
                break;
            default:
                break;
        }
    }

    if (out->color.is_grid) {
        if (out->width == 0)  out->width  = out->color.output_w;
        if (out->height == 0) out->height = out->color.output_h;
    }

    /* Check auxiliary alpha, premultiplied flag, EXIF & XMP references */
    for (i = 0; i < ms->num_refs; i++) {
        const avif_ref *rf = &ms->refs[i];
        if (rf->type == AVIF_4CC('a','u','x','l') && rf->to_id == ms->primary_id && !out->has_alpha) {
            const avif_item *ait = avif_find_item(ms, rf->from_id);
            if (ait && avif_item_is_alpha_aux(buf, ms, ait)) {
                if (avif_extract_plane_item(buf, len, ms, ait, &out->alpha)) {
                    out->has_alpha = 1;
                }
            }
        } else if (rf->type == AVIF_4CC('p','r','e','m') && rf->from_id == ms->primary_id) {
            out->alpha_premultiplied = 1;
        } else if (rf->type == AVIF_4CC('c','d','s','c') && rf->to_id == ms->primary_id) {
            const avif_item *mit = avif_find_item(ms, rf->from_id);
            if (mit && mit->type == AVIF_4CC('E','x','i','f') && !out->exif.data) {
                fi_avif_blob eb;
                if (avif_read_item_payload(buf, len, ms, mit, &eb)) {
                    if (eb.size > 4) {
                        fi_u32 tiff_off = fi_read_be32(eb.data);
                        size_t start_off = 4 + (size_t)tiff_off;
                        if (start_off + 8 <= eb.size) {
                            size_t tlen = eb.size - start_off;
                            out->exif.data = (fi_u8 *)g_freeimg_alloc.malloc_fn(tlen);
                            if (out->exif.data) {
                                memcpy(out->exif.data, eb.data + start_off, tlen);
                                out->exif.size = tlen;
                            }
                        }
                    }
                    g_freeimg_alloc.free_fn(eb.data);
                }
            } else if (mit && mit->type == AVIF_4CC('m','i','m','e') && mit->is_xmp && !out->xmp.data) {
                avif_read_item_payload(buf, len, ms, mit, &out->xmp);
            }
        }
    }

    g_freeimg_alloc.free_fn(ms);
    return 1;
}

static void avif_free_plane_item(fi_avif_plane_item *pi) {
    size_t i;
    if (pi->tiles) {
        for (i = 0; i < pi->tile_count; i++) {
            if (pi->tiles[i].data) g_freeimg_alloc.free_fn(pi->tiles[i].data);
        }
        g_freeimg_alloc.free_fn(pi->tiles);
        pi->tiles = NULL;
    }
    pi->tile_count = 0;
    pi->present    = 0;
}

void fi_avif_container_free(fi_avif_container *c) {
    if (!c) return;
    avif_free_plane_item(&c->color);
    avif_free_plane_item(&c->alpha);
    if (c->icc.data)  { g_freeimg_alloc.free_fn(c->icc.data);  c->icc.data  = NULL; }
    if (c->exif.data) { g_freeimg_alloc.free_fn(c->exif.data); c->exif.data = NULL; }
    if (c->xmp.data)  { g_freeimg_alloc.free_fn(c->xmp.data);  c->xmp.data  = NULL; }
}

/* =========================================================================
 * MIAF / AVIF 1.1 ISOBMFF Muxer
 * ========================================================================= */

typedef struct avif_wbuf {
    fi_u8 *data;
    size_t len;
    size_t cap;
    int    err;
} avif_wbuf;

static void wb_reserve(avif_wbuf *w, size_t add) {
    if (w->err) return;
    if (w->len + add > w->cap) {
        size_t nc = (w->cap == 0) ? 1024 : w->cap * 2;
        fi_u8 *nd;
        while (nc < w->len + add) nc *= 2;
        nd = (fi_u8 *)g_freeimg_alloc.realloc_fn(w->data, nc);
        if (!nd) { w->err = 1; return; }
        w->data = nd;
        w->cap  = nc;
    }
}

static void wb_u8(avif_wbuf *w, fi_u8 v) {
    wb_reserve(w, 1);
    if (!w->err) w->data[w->len++] = v;
}

static void wb_u16(avif_wbuf *w, fi_u16 v) {
    wb_reserve(w, 2);
    if (!w->err) {
        fi_write_be16(w->data + w->len, v);
        w->len += 2;
    }
}

static void wb_u32(avif_wbuf *w, fi_u32 v) {
    wb_reserve(w, 4);
    if (!w->err) {
        fi_write_be32(w->data + w->len, v);
        w->len += 4;
    }
}

static void wb_bytes(avif_wbuf *w, const void *src, size_t n) {
    if (n == 0) return;
    wb_reserve(w, n);
    if (!w->err) {
        memcpy(w->data + w->len, src, n);
        w->len += n;
    }
}

static size_t wb_box_begin(avif_wbuf *w, fi_u32 type) {
    size_t pos = w->len;
    wb_u32(w, 0);
    wb_u32(w, type);
    return pos;
}

static size_t wb_fullbox_begin(avif_wbuf *w, fi_u32 type, fi_u8 ver, fi_u32 flags) {
    size_t pos = wb_box_begin(w, type);
    wb_u32(w, ((fi_u32)ver << 24) | (flags & 0x00FFFFFFU));
    return pos;
}

static void wb_box_end(avif_wbuf *w, size_t pos) {
    if (!w->err && pos + 4 <= w->len) {
        fi_write_be32(w->data + pos, (fi_u32)(w->len - pos));
    }
}

int fi_avif_mux(const freeimg_io *io, freeimg_handle handle, const fi_avif_mux_params *p) {
    avif_wbuf wb;
    size_t ftyp_pos, meta_pos, hdlr_pos, pitm_pos, iinf_pos, iref_pos, iprp_pos, ipco_pos, ipma_pos, iloc_pos;
    size_t mdat_pos, mdat_data_off;
    int has_alpha, has_exif, has_xmp, has_icc;
    fi_u16 item_cnt = 1;
    fi_u16 id_alpha = 0, id_exif = 0, id_xmp = 0;
    int prop_ispe = 0, prop_pixi = 0, prop_av1c = 0, prop_nclx = 0, prop_icc = 0;
    int prop_a_pixi = 0, prop_a_av1c = 0, prop_a_auxc = 0;
    int next_prop = 1;
    size_t iloc_off_color = 0, iloc_off_alpha = 0, iloc_off_exif = 0, iloc_off_xmp = 0;
    fi_u32 exif_item_len = 0;
    int ok = 0;

    if (!io || !handle || !p || !p->color_obu || p->color_obu_size == 0) return 0;

    has_alpha = (p->alpha_obu != NULL && p->alpha_obu_size > 0) ? 1 : 0;
    has_exif  = (p->exif_tiff_data != NULL && p->exif_tiff_size >= 8) ? 1 : 0;
    has_xmp   = (p->xmp_data != NULL && p->xmp_size > 0) ? 1 : 0;
    has_icc   = (p->icc_data != NULL && p->icc_size > 0) ? 1 : 0;

    if (has_alpha) id_alpha = ++item_cnt;
    if (has_exif)  { id_exif = ++item_cnt; exif_item_len = (fi_u32)(10 + p->exif_tiff_size); }
    if (has_xmp)   id_xmp   = ++item_cnt;

    memset(&wb, 0, sizeof(wb));

    /* 1. ftyp */
    ftyp_pos = wb_box_begin(&wb, AVIF_4CC('f','t','y','p'));
    wb_u32(&wb, AVIF_4CC('a','v','i','f'));
    wb_u32(&wb, 0);
    wb_u32(&wb, AVIF_4CC('a','v','i','f'));
    wb_u32(&wb, AVIF_4CC('m','i','f','1'));
    wb_u32(&wb, AVIF_4CC('m','i','a','f'));
    wb_u32(&wb, (p->seq_profile == 1) ? AVIF_4CC('M','A','1','A') : AVIF_4CC('M','A','1','B'));
    wb_box_end(&wb, ftyp_pos);

    /* 2. meta */
    meta_pos = wb_fullbox_begin(&wb, AVIF_4CC('m','e','t','a'), 0, 0);

    /* 2a. hdlr */
    hdlr_pos = wb_fullbox_begin(&wb, AVIF_4CC('h','d','l','r'), 0, 0);
    wb_u32(&wb, 0);
    wb_u32(&wb, AVIF_4CC('p','i','c','t'));
    wb_u32(&wb, 0); wb_u32(&wb, 0); wb_u32(&wb, 0);
    wb_u8(&wb, 0); /* empty name */
    wb_box_end(&wb, hdlr_pos);

    /* 2b. pitm */
    pitm_pos = wb_fullbox_begin(&wb, AVIF_4CC('p','i','t','m'), 0, 0);
    wb_u16(&wb, 1);
    wb_box_end(&wb, pitm_pos);

    /* 2c. iinf */
    iinf_pos = wb_fullbox_begin(&wb, AVIF_4CC('i','i','n','f'), 0, 0);
    wb_u16(&wb, item_cnt);
    {
        size_t b = wb_fullbox_begin(&wb, AVIF_4CC('i','n','f','e'), 2, 0);
        wb_u16(&wb, 1); wb_u16(&wb, 0);
        wb_u32(&wb, AVIF_4CC('a','v','0','1'));
        wb_bytes(&wb, "Color", 6);
        wb_box_end(&wb, b);
    }
    if (has_alpha) {
        size_t b = wb_fullbox_begin(&wb, AVIF_4CC('i','n','f','e'), 2, 1); /* hidden auxiliary item */
        wb_u16(&wb, id_alpha); wb_u16(&wb, 0);
        wb_u32(&wb, AVIF_4CC('a','v','0','1'));
        wb_bytes(&wb, "Alpha", 6);
        wb_box_end(&wb, b);
    }
    if (has_exif) {
        size_t b = wb_fullbox_begin(&wb, AVIF_4CC('i','n','f','e'), 2, 1);
        wb_u16(&wb, id_exif); wb_u16(&wb, 0);
        wb_u32(&wb, AVIF_4CC('E','x','i','f'));
        wb_bytes(&wb, "Exif", 5);
        wb_box_end(&wb, b);
    }
    if (has_xmp) {
        size_t b = wb_fullbox_begin(&wb, AVIF_4CC('i','n','f','e'), 2, 1);
        wb_u16(&wb, id_xmp); wb_u16(&wb, 0);
        wb_u32(&wb, AVIF_4CC('m','i','m','e'));
        wb_u8(&wb, 0);
        wb_bytes(&wb, "application/rdf+xml", 20);
        wb_box_end(&wb, b);
    }
    wb_box_end(&wb, iinf_pos);

    /* 2d. iref */
    if (has_alpha || has_exif || has_xmp) {
        iref_pos = wb_fullbox_begin(&wb, AVIF_4CC('i','r','e','f'), 0, 0);
        if (has_alpha) {
            size_t b = wb_box_begin(&wb, AVIF_4CC('a','u','x','l'));
            wb_u16(&wb, id_alpha); wb_u16(&wb, 1); wb_u16(&wb, 1);
            wb_box_end(&wb, b);
        }
        if (has_exif) {
            size_t b = wb_box_begin(&wb, AVIF_4CC('c','d','s','c'));
            wb_u16(&wb, id_exif); wb_u16(&wb, 1); wb_u16(&wb, 1);
            wb_box_end(&wb, b);
        }
        if (has_xmp) {
            size_t b = wb_box_begin(&wb, AVIF_4CC('c','d','s','c'));
            wb_u16(&wb, id_xmp); wb_u16(&wb, 1); wb_u16(&wb, 1);
            wb_box_end(&wb, b);
        }
        wb_box_end(&wb, iref_pos);
    }

    /* 2e. iprp (ipco + ipma) */
    iprp_pos = wb_box_begin(&wb, AVIF_4CC('i','p','r','p'));
    ipco_pos = wb_box_begin(&wb, AVIF_4CC('i','p','c','o'));

    /* Property: ispe */
    {
        size_t b = wb_fullbox_begin(&wb, AVIF_4CC('i','s','p','e'), 0, 0);
        wb_u32(&wb, p->width);
        wb_u32(&wb, p->height);
        wb_box_end(&wb, b);
        prop_ispe = next_prop++;
    }
    /* Property: pixi (primary) */
    {
        size_t b = wb_fullbox_begin(&wb, AVIF_4CC('p','i','x','i'), 0, 0);
        if (p->monochrome) {
            wb_u8(&wb, 1);
            wb_u8(&wb, p->bit_depth);
        } else {
            wb_u8(&wb, 3);
            wb_u8(&wb, p->bit_depth);
            wb_u8(&wb, p->bit_depth);
            wb_u8(&wb, p->bit_depth);
        }
        wb_box_end(&wb, b);
        prop_pixi = next_prop++;
    }
    /* Property: av1C (primary) */
    {
        size_t b = wb_box_begin(&wb, AVIF_4CC('a','v','1','C'));
        fi_u8 b0 = 0x81U; /* marker=1, version=1 */
        fi_u8 b1 = (fi_u8)(((p->seq_profile & 7U) << 5) | (p->seq_level_idx & 0x1FU));
        fi_u8 b2 = (fi_u8)(((p->bit_depth > 8 ? 1U : 0U) << 6) |
                           ((p->bit_depth == 12 ? 1U : 0U) << 5) |
                           ((p->monochrome ? 1U : 0U) << 4) |
                           ((p->subsample_x ? 1U : 0U) << 3) |
                           ((p->subsample_y ? 1U : 0U) << 2));
        wb_u8(&wb, b0);
        wb_u8(&wb, b1);
        wb_u8(&wb, b2);
        wb_u8(&wb, 0);
        wb_box_end(&wb, b);
        prop_av1c = next_prop++;
    }
    /* Property: colr nclx */
    {
        size_t b = wb_box_begin(&wb, AVIF_4CC('c','o','l','r'));
        wb_u32(&wb, AVIF_4CC('n','c','l','x'));
        wb_u16(&wb, p->color_primaries);
        wb_u16(&wb, p->transfer_chars);
        wb_u16(&wb, p->matrix_coeffs);
        wb_u8(&wb, p->full_range ? 0x80U : 0x00U);
        wb_box_end(&wb, b);
        prop_nclx = next_prop++;
    }
    /* Property: optional colr prof (ICC) */
    if (has_icc) {
        size_t b = wb_box_begin(&wb, AVIF_4CC('c','o','l','r'));
        wb_u32(&wb, AVIF_4CC('p','r','o','f'));
        wb_bytes(&wb, p->icc_data, p->icc_size);
        wb_box_end(&wb, b);
        prop_icc = next_prop++;
    }
    /* Properties for optional Alpha auxiliary item */
    if (has_alpha) {
        {
            size_t b = wb_fullbox_begin(&wb, AVIF_4CC('p','i','x','i'), 0, 0);
            wb_u8(&wb, 1);
            wb_u8(&wb, p->bit_depth);
            wb_box_end(&wb, b);
            prop_a_pixi = next_prop++;
        }
        {
            size_t b = wb_box_begin(&wb, AVIF_4CC('a','v','1','C'));
            fi_u8 b2 = (fi_u8)(((p->bit_depth > 8 ? 1U : 0U) << 6) |
                               ((p->bit_depth == 12 ? 1U : 0U) << 5) |
                               (1U << 4) | (1U << 3) | (1U << 2));
            wb_u8(&wb, 0x81U);
            wb_u8(&wb, (fi_u8)(p->seq_level_idx & 0x1FU));
            wb_u8(&wb, b2);
            wb_u8(&wb, 0);
            wb_box_end(&wb, b);
            prop_a_av1c = next_prop++;
        }
        {
            static const char aurn[] = "urn:mpeg:mpegB:cicp:systems:auxiliary:alpha";
            size_t b = wb_fullbox_begin(&wb, AVIF_4CC('a','u','x','C'), 0, 0);
            wb_bytes(&wb, aurn, sizeof(aurn));
            wb_box_end(&wb, b);
            prop_a_auxc = next_prop++;
        }
    }
    wb_box_end(&wb, ipco_pos);

    /* ipma */
    ipma_pos = wb_fullbox_begin(&wb, AVIF_4CC('i','p','m','a'), 0, 0);
    wb_u32(&wb, has_alpha ? 2U : 1U);
    /* Item 1 (Color) */
    wb_u16(&wb, 1);
    wb_u8(&wb, (fi_u8)(4 + (has_icc ? 1 : 0)));
    wb_u8(&wb, (fi_u8)prop_ispe);                 /* non-essential */
    wb_u8(&wb, (fi_u8)prop_pixi);                 /* non-essential */
    wb_u8(&wb, (fi_u8)(0x80U | (fi_u8)prop_av1c));/* essential */
    wb_u8(&wb, (fi_u8)prop_nclx);                 /* non-essential */
    if (has_icc) wb_u8(&wb, (fi_u8)prop_icc);
    /* Item 2 (Alpha) */
    if (has_alpha) {
        wb_u16(&wb, id_alpha);
        wb_u8(&wb, 4);
        wb_u8(&wb, (fi_u8)prop_ispe);
        wb_u8(&wb, (fi_u8)prop_a_pixi);
        wb_u8(&wb, (fi_u8)(0x80U | (fi_u8)prop_a_av1c));
        wb_u8(&wb, (fi_u8)(0x80U | (fi_u8)prop_a_auxc));
    }
    wb_box_end(&wb, ipma_pos);
    wb_box_end(&wb, iprp_pos);

    /* 2f. iloc (version 0: 4-byte offsets, 4-byte lengths, patched after mdat header) */
    iloc_pos = wb_fullbox_begin(&wb, AVIF_4CC('i','l','o','c'), 0, 0);
    wb_u8(&wb, 0x44U); /* offset_size=4, length_size=4 */
    wb_u8(&wb, 0x00U); /* base_offset_size=0, reserved=0 */
    wb_u16(&wb, item_cnt);
    /* Color entry */
    wb_u16(&wb, 1); wb_u16(&wb, 0); wb_u16(&wb, 1);
    iloc_off_color = wb.len; wb_u32(&wb, 0); wb_u32(&wb, (fi_u32)p->color_obu_size);
    if (has_alpha) {
        wb_u16(&wb, id_alpha); wb_u16(&wb, 0); wb_u16(&wb, 1);
        iloc_off_alpha = wb.len; wb_u32(&wb, 0); wb_u32(&wb, (fi_u32)p->alpha_obu_size);
    }
    if (has_exif) {
        wb_u16(&wb, id_exif); wb_u16(&wb, 0); wb_u16(&wb, 1);
        iloc_off_exif = wb.len; wb_u32(&wb, 0); wb_u32(&wb, exif_item_len);
    }
    if (has_xmp) {
        wb_u16(&wb, id_xmp); wb_u16(&wb, 0); wb_u16(&wb, 1);
        iloc_off_xmp = wb.len; wb_u32(&wb, 0); wb_u32(&wb, (fi_u32)p->xmp_size);
    }
    wb_box_end(&wb, iloc_pos);
    wb_box_end(&wb, meta_pos);

    /* 3. mdat */
    mdat_pos = wb_box_begin(&wb, AVIF_4CC('m','d','a','t'));
    mdat_data_off = wb.len;

    if (!wb.err) fi_write_be32(wb.data + iloc_off_color, (fi_u32)mdat_data_off);
    wb_bytes(&wb, p->color_obu, p->color_obu_size);

    if (has_alpha) {
        if (!wb.err) fi_write_be32(wb.data + iloc_off_alpha, (fi_u32)wb.len);
        wb_bytes(&wb, p->alpha_obu, p->alpha_obu_size);
    }
    if (has_exif) {
        if (!wb.err) fi_write_be32(wb.data + iloc_off_exif, (fi_u32)wb.len);
        wb_u32(&wb, 6U); /* exif_tiff_header_offset = 6 (skips "Exif\0\0") */
        wb_bytes(&wb, "Exif\0\0", 6);
        wb_bytes(&wb, p->exif_tiff_data, p->exif_tiff_size);
    }
    if (has_xmp) {
        if (!wb.err) fi_write_be32(wb.data + iloc_off_xmp, (fi_u32)wb.len);
        wb_bytes(&wb, p->xmp_data, p->xmp_size);
    }
    wb_box_end(&wb, mdat_pos);

    if (!wb.err && wb.data && wb.len > 0) {
        ok = (io->write_proc(wb.data, 1U, (unsigned int)wb.len, handle) == (unsigned int)wb.len) ? 1 : 0;
    }
    if (wb.data) g_freeimg_alloc.free_fn(wb.data);
    return ok;
}

/* =========================================================================
 * High-Speed Planar YUV / Identity-GBR <-> Bitmap Conversion
 * ========================================================================= */

static int avif_clamp_i(int v, int lo, int hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static fi_u16 avif_scale_to_u16(int v, int bpc) {
    if (bpc == 10) {
        v = avif_clamp_i(v, 0, 1023);
        return (fi_u16)((v << 6) | (v >> 4));
    }
    if (bpc == 12) {
        v = avif_clamp_i(v, 0, 4095);
        return (fi_u16)((v << 4) | (v >> 8));
    }
    v = avif_clamp_i(v, 0, 255);
    return (fi_u16)((v << 8) | v);
}

freeimg_bitmap *fi_avif_planes_to_bitmap(const fi_u8 *y_plane, const fi_u8 *u_plane, const fi_u8 *v_plane,
                                         size_t y_stride, size_t uv_stride,
                                         const fi_u8 *a_plane, size_t a_stride, int a_bpc,
                                         int width, int height, int bpc, int layout,
                                         int matrix, int full_range, int premul) {
    freeimg_bitmap *dib;
    int has_alpha = (a_plane != NULL) ? 1 : 0;
    int is_mono   = (layout == 0 || !u_plane || !v_plane) ? 1 : 0;
    int ss_x = (layout == 1 || layout == 2) ? 1 : 0;
    int ss_y = (layout == 1) ? 1 : 0;
    int max_val = (1 << bpc) - 1;
    int amax = (1 << a_bpc) - 1;
    double kr = 0.2126, kb = 0.0722; /* BT.709 default */
    double kg, rv, gu, gv, bu;
    int y, x;

    if (!y_plane || width <= 0 || height <= 0) return NULL;

    if (matrix == 5 || matrix == 6) {
        kr = 0.299; kb = 0.114;       /* BT.601 */
    } else if (matrix == 9 || matrix == 10) {
        kr = 0.2627; kb = 0.0593;     /* BT.2020 */
    } else if (matrix == 4) {
        kr = 0.30; kb = 0.11;         /* FCC */
    }
    kg = 1.0 - kr - kb;
    rv = 2.0 * (1.0 - kr);
    bu = 2.0 * (1.0 - kb);
    gu = -2.0 * kb * (1.0 - kb) / kg;
    gv = -2.0 * kr * (1.0 - kr) / kg;

    if (bpc > 8) {
        if (is_mono && !has_alpha) {
            dib = freeimg_allocate_t(FREEIMG_TYPE_UINT16, width, height, 16, 0, 0, 0);
        } else if (has_alpha) {
            dib = freeimg_allocate_t(FREEIMG_TYPE_RGBA16, width, height, 64, 0, 0, 0);
        } else {
            dib = freeimg_allocate_t(FREEIMG_TYPE_RGB16, width, height, 48, 0, 0, 0);
        }
    } else {
        if (is_mono && !has_alpha) {
            dib = freeimg_allocate(width, height, 8, 0, 0, 0);
            if (dib) {
                freeimg_rgbquad *pal = freeimg_get_palette(dib);
                int i;
                for (i = 0; i < 256; i++) {
                    pal[i].red = pal[i].green = pal[i].blue = (fi_u8)i;
                    pal[i].reserved = 0;
                }
            }
        } else {
            dib = freeimg_allocate(width, height, has_alpha ? 32 : 24, 0, 0, 0);
        }
    }
    if (!dib) return NULL;

    for (y = 0; y < height; y++) {
        int dib_row = height - 1 - y;
        fi_u8 *dst = freeimg_get_scanline(dib, (unsigned int)dib_row);
        const fi_u8 *yp8  = y_plane + (size_t)y * y_stride;
        const fi_u16 *yp16 = (const fi_u16 *)yp8;
        int cy = y >> ss_y;
        const fi_u8 *up8  = (!is_mono) ? (u_plane + (size_t)cy * uv_stride) : NULL;
        const fi_u8 *vp8  = (!is_mono) ? (v_plane + (size_t)cy * uv_stride) : NULL;
        const fi_u16 *up16 = (const fi_u16 *)up8;
        const fi_u16 *vp16 = (const fi_u16 *)vp8;
        const fi_u8 *ap8  = has_alpha ? (a_plane + (size_t)y * a_stride) : NULL;
        const fi_u16 *ap16 = (const fi_u16 *)ap8;

        for (x = 0; x < width; x++) {
            int yv = (bpc > 8) ? (int)yp16[x] : (int)yp8[x];
            int av = has_alpha ? ((a_bpc > 8) ? (int)ap16[x] : (int)ap8[x]) : amax;
            int ir, ig, ib;

            if (is_mono) {
                double yn = full_range ? ((double)yv / (double)max_val)
                                       : (((double)yv - (double)(16 << (bpc - 8))) / (double)(219 << (bpc - 8)));
                int g = (int)(yn * (double)max_val + 0.5);
                ir = ig = ib = avif_clamp_i(g, 0, max_val);
            } else {
                int cx = x >> ss_x;
                int uv = (bpc > 8) ? (int)up16[cx] : (int)up8[cx];
                int vv = (bpc > 8) ? (int)vp16[cx] : (int)vp8[cx];
                if (matrix == 0) {
                    /* AV1 MC_IDENTITY: Plane 0 = G, Plane 1 = B, Plane 2 = R */
                    ig = avif_clamp_i(yv, 0, max_val);
                    ib = avif_clamp_i(uv, 0, max_val);
                    ir = avif_clamp_i(vv, 0, max_val);
                } else {
                    double fy, fu, fv, fr, fg, fb;
                    if (full_range) {
                        fy = (double)yv / (double)max_val;
                        fu = ((double)uv - (double)(1 << (bpc - 1))) / (double)max_val;
                        fv = ((double)vv - (double)(1 << (bpc - 1))) / (double)max_val;
                    } else {
                        fy = ((double)yv - (double)(16 << (bpc - 8))) / (double)(219 << (bpc - 8));
                        fu = ((double)uv - (double)(128 << (bpc - 8))) / (double)(224 << (bpc - 8));
                        fv = ((double)vv - (double)(128 << (bpc - 8))) / (double)(224 << (bpc - 8));
                    }
                    fr = fy + rv * fv;
                    fg = fy + gu * fu + gv * fv;
                    fb = fy + bu * fu;
                    ir = avif_clamp_i((int)(fr * (double)max_val + 0.5), 0, max_val);
                    ig = avif_clamp_i((int)(fg * (double)max_val + 0.5), 0, max_val);
                    ib = avif_clamp_i((int)(fb * (double)max_val + 0.5), 0, max_val);
                }
            }

            if (premul && has_alpha && av > 0 && av < amax) {
                double inv_a = (double)amax / (double)av;
                ir = avif_clamp_i((int)((double)ir * inv_a + 0.5), 0, max_val);
                ig = avif_clamp_i((int)((double)ig * inv_a + 0.5), 0, max_val);
                ib = avif_clamp_i((int)((double)ib * inv_a + 0.5), 0, max_val);
            }

            if (bpc > 8) {
                if (is_mono && !has_alpha) {
                    ((fi_u16 *)dst)[x] = avif_scale_to_u16(ig, bpc);
                } else if (has_alpha) {
                    freeimg_rgba16 *p16 = (freeimg_rgba16 *)dst;
                    p16[x].red   = avif_scale_to_u16(ir, bpc);
                    p16[x].green = avif_scale_to_u16(ig, bpc);
                    p16[x].blue  = avif_scale_to_u16(ib, bpc);
                    p16[x].alpha = avif_scale_to_u16(av, a_bpc);
                } else {
                    freeimg_rgb16 *p16 = (freeimg_rgb16 *)dst;
                    p16[x].red   = avif_scale_to_u16(ir, bpc);
                    p16[x].green = avif_scale_to_u16(ig, bpc);
                    p16[x].blue  = avif_scale_to_u16(ib, bpc);
                }
            } else {
                if (is_mono && !has_alpha) {
                    dst[x] = (fi_u8)ig;
                } else if (has_alpha) {
                    dst[x * 4 + FREEIMG_RGBA_RED]   = (fi_u8)ir;
                    dst[x * 4 + FREEIMG_RGBA_GREEN] = (fi_u8)ig;
                    dst[x * 4 + FREEIMG_RGBA_BLUE]  = (fi_u8)ib;
                    dst[x * 4 + FREEIMG_RGBA_ALPHA] = (fi_u8)((a_bpc > 8) ? (av >> (a_bpc - 8)) : av);
                } else {
                    dst[x * 3 + FREEIMG_RGBA_RED]   = (fi_u8)ir;
                    dst[x * 3 + FREEIMG_RGBA_GREEN] = (fi_u8)ig;
                    dst[x * 3 + FREEIMG_RGBA_BLUE]  = (fi_u8)ib;
                }
            }
        }
    }

    return dib;
}

int fi_avif_bitmap_to_planes(freeimg_bitmap *dib, int lossless, int subsample_420,
                             int *out_bpc, int *out_layout, int *out_matrix,
                             fi_u16 **out_y, fi_u16 **out_u, fi_u16 **out_v, fi_u16 **out_a,
                             int *out_uv_w, int *out_uv_h) {
    freeimg_type ft;
    int w, h, bpp, is_mono = 0, has_alpha = 0, bpc = 8, layout, matrix;
    int uv_w, uv_h, x, y, max_val;
    fi_u16 *yp = NULL, *up = NULL, *vp = NULL, *ap = NULL;
    freeimg_rgbquad *pal = NULL;

    *out_y = *out_u = *out_v = *out_a = NULL;
    if (!dib) return 0;

    ft  = freeimg_get_image_type(dib);
    w   = (int)freeimg_get_width(dib);
    h   = (int)freeimg_get_height(dib);
    bpp = (int)freeimg_get_bpp(dib);
    if (w <= 0 || h <= 0) return 0;

    if (ft == FREEIMG_TYPE_UINT16) {
        bpc = 10; is_mono = 1;
    } else if (ft == FREEIMG_TYPE_RGB16) {
        bpc = 10;
    } else if (ft == FREEIMG_TYPE_RGBA16) {
        bpc = 10; has_alpha = 1;
    } else if (ft == FREEIMG_TYPE_BITMAP) {
        bpc = 8;
        if (bpp == 8) {
            if (freeimg_get_color_type(dib) == FREEIMG_COLOR_MINISBLACK) {
                is_mono = 1;
            } else {
                pal = freeimg_get_palette(dib);
                if (!pal) is_mono = 1;
            }
        } else if (bpp == 32) {
            has_alpha = 1;
        } else if (bpp != 24) {
            return 0;
        }
    } else {
        return 0;
    }

    if (is_mono) {
        layout = 0; /* 4:0:0 */
        matrix = 1; /* BT.709 */
        uv_w = uv_h = 0;
    } else if (lossless) {
        layout = 3; /* 4:4:4 */
        matrix = 0; /* MC_IDENTITY: Plane0=G, Plane1=B, Plane2=R */
        uv_w = w; uv_h = h;
    } else if (subsample_420) {
        layout = 1; /* 4:2:0 */
        matrix = 1; /* BT.709 full-range */
        uv_w = (w + 1) >> 1;
        uv_h = (h + 1) >> 1;
    } else {
        layout = 3; /* 4:4:4 */
        matrix = 1; /* BT.709 full-range */
        uv_w = w; uv_h = h;
    }

    yp = (fi_u16 *)g_freeimg_alloc.calloc_fn((size_t)w * (size_t)h, sizeof(fi_u16));
    if (!yp) return 0;
    if (!is_mono) {
        up = (fi_u16 *)g_freeimg_alloc.calloc_fn((size_t)uv_w * (size_t)uv_h, sizeof(fi_u16));
        vp = (fi_u16 *)g_freeimg_alloc.calloc_fn((size_t)uv_w * (size_t)uv_h, sizeof(fi_u16));
        if (!up || !vp) goto fail;
    }
    if (has_alpha) {
        ap = (fi_u16 *)g_freeimg_alloc.calloc_fn((size_t)w * (size_t)h, sizeof(fi_u16));
        if (!ap) goto fail;
    }

    max_val = (1 << bpc) - 1;

    if (layout == 1) {
        /* 4:2:0 BT.709 full-range with 2x2 box averaging for U and V */
        double *usum = (double *)g_freeimg_alloc.calloc_fn((size_t)uv_w * (size_t)uv_h, sizeof(double));
        double *vsum = (double *)g_freeimg_alloc.calloc_fn((size_t)uv_w * (size_t)uv_h, sizeof(double));
        int *cnt = (int *)g_freeimg_alloc.calloc_fn((size_t)uv_w * (size_t)uv_h, sizeof(int));
        if (!usum || !vsum || !cnt) {
            g_freeimg_alloc.free_fn(usum);
            g_freeimg_alloc.free_fn(vsum);
            g_freeimg_alloc.free_fn(cnt);
            goto fail;
        }
        for (y = 0; y < h; y++) {
            const fi_u8 *src = freeimg_get_scanline(dib, (unsigned int)(h - 1 - y));
            for (x = 0; x < w; x++) {
                double r, g, b, fy, fu, fv;
                int a = max_val;
                if (ft == FREEIMG_TYPE_RGB16) {
                    const freeimg_rgb16 *p16 = (const freeimg_rgb16 *)src;
                    r = (double)(p16[x].red >> 6) / 1023.0;
                    g = (double)(p16[x].green >> 6) / 1023.0;
                    b = (double)(p16[x].blue >> 6) / 1023.0;
                } else if (ft == FREEIMG_TYPE_RGBA16) {
                    const freeimg_rgba16 *p16 = (const freeimg_rgba16 *)src;
                    r = (double)(p16[x].red >> 6) / 1023.0;
                    g = (double)(p16[x].green >> 6) / 1023.0;
                    b = (double)(p16[x].blue >> 6) / 1023.0;
                    a = (int)(p16[x].alpha >> 6);
                } else if (bpp == 32) {
                    r = (double)src[x * 4 + FREEIMG_RGBA_RED] / 255.0;
                    g = (double)src[x * 4 + FREEIMG_RGBA_GREEN] / 255.0;
                    b = (double)src[x * 4 + FREEIMG_RGBA_BLUE] / 255.0;
                    a = (int)src[x * 4 + FREEIMG_RGBA_ALPHA];
                } else if (bpp == 24) {
                    r = (double)src[x * 3 + FREEIMG_RGBA_RED] / 255.0;
                    g = (double)src[x * 3 + FREEIMG_RGBA_GREEN] / 255.0;
                    b = (double)src[x * 3 + FREEIMG_RGBA_BLUE] / 255.0;
                } else {
                    const freeimg_rgbquad *q = &pal[src[x]];
                    r = (double)q->red / 255.0;
                    g = (double)q->green / 255.0;
                    b = (double)q->blue / 255.0;
                }
                fy = 0.2126 * r + 0.7152 * g + 0.0722 * b;
                fu = (b - fy) / (2.0 * (1.0 - 0.0722));
                fv = (r - fy) / (2.0 * (1.0 - 0.2126));
                yp[(size_t)y * (size_t)w + (size_t)x] = (fi_u16)avif_clamp_i((int)(fy * (double)max_val + 0.5), 0, max_val);
                if (ap) ap[(size_t)y * (size_t)w + (size_t)x] = (fi_u16)a;
                {
                    size_t ci = (size_t)(y >> 1) * (size_t)uv_w + (size_t)(x >> 1);
                    usum[ci] += fu;
                    vsum[ci] += fv;
                    cnt[ci]++;
                }
            }
        }
        for (y = 0; y < uv_h; y++) {
            for (x = 0; x < uv_w; x++) {
                size_t ci = (size_t)y * (size_t)uv_w + (size_t)x;
                double fu = (cnt[ci] > 0) ? (usum[ci] / (double)cnt[ci]) : 0.0;
                double fv = (cnt[ci] > 0) ? (vsum[ci] / (double)cnt[ci]) : 0.0;
                up[ci] = (fi_u16)avif_clamp_i((int)(fu * (double)max_val + (double)(1 << (bpc - 1)) + 0.5), 0, max_val);
                vp[ci] = (fi_u16)avif_clamp_i((int)(fv * (double)max_val + (double)(1 << (bpc - 1)) + 0.5), 0, max_val);
            }
        }
        g_freeimg_alloc.free_fn(usum);
        g_freeimg_alloc.free_fn(vsum);
        g_freeimg_alloc.free_fn(cnt);
    } else {
        /* 4:0:0 monochrome OR 4:4:4 (Identity GBR or BT.709 YCbCr) */
        for (y = 0; y < h; y++) {
            const fi_u8 *src = freeimg_get_scanline(dib, (unsigned int)(h - 1 - y));
            for (x = 0; x < w; x++) {
                size_t idx = (size_t)y * (size_t)w + (size_t)x;
                if (is_mono) {
                    if (ft == FREEIMG_TYPE_UINT16) {
                        yp[idx] = (fi_u16)(((const fi_u16 *)src)[x] >> 6);
                    } else {
                        yp[idx] = (fi_u16)src[x];
                    }
                } else {
                    int ir, ig, ib, ia = max_val;
                    if (ft == FREEIMG_TYPE_RGB16) {
                        const freeimg_rgb16 *p16 = (const freeimg_rgb16 *)src;
                        ir = p16[x].red >> 6; ig = p16[x].green >> 6; ib = p16[x].blue >> 6;
                    } else if (ft == FREEIMG_TYPE_RGBA16) {
                        const freeimg_rgba16 *p16 = (const freeimg_rgba16 *)src;
                        ir = p16[x].red >> 6; ig = p16[x].green >> 6; ib = p16[x].blue >> 6; ia = p16[x].alpha >> 6;
                    } else if (bpp == 32) {
                        ir = src[x * 4 + FREEIMG_RGBA_RED];
                        ig = src[x * 4 + FREEIMG_RGBA_GREEN];
                        ib = src[x * 4 + FREEIMG_RGBA_BLUE];
                        ia = src[x * 4 + FREEIMG_RGBA_ALPHA];
                    } else if (bpp == 24) {
                        ir = src[x * 3 + FREEIMG_RGBA_RED];
                        ig = src[x * 3 + FREEIMG_RGBA_GREEN];
                        ib = src[x * 3 + FREEIMG_RGBA_BLUE];
                    } else {
                        const freeimg_rgbquad *q = &pal[src[x]];
                        ir = q->red; ig = q->green; ib = q->blue;
                    }
                    if (matrix == 0) {
                        /* AV1 MC_IDENTITY: Plane 0 = G, Plane 1 = B, Plane 2 = R */
                        yp[idx] = (fi_u16)ig;
                        up[idx] = (fi_u16)ib;
                        vp[idx] = (fi_u16)ir;
                    } else {
                        double r = (double)ir / (double)max_val;
                        double g = (double)ig / (double)max_val;
                        double b = (double)ib / (double)max_val;
                        double fy = 0.2126 * r + 0.7152 * g + 0.0722 * b;
                        double fu = (b - fy) / (2.0 * (1.0 - 0.0722));
                        double fv = (r - fy) / (2.0 * (1.0 - 0.2126));
                        yp[idx] = (fi_u16)avif_clamp_i((int)(fy * (double)max_val + 0.5), 0, max_val);
                        up[idx] = (fi_u16)avif_clamp_i((int)(fu * (double)max_val + (double)(1 << (bpc - 1)) + 0.5), 0, max_val);
                        vp[idx] = (fi_u16)avif_clamp_i((int)(fv * (double)max_val + (double)(1 << (bpc - 1)) + 0.5), 0, max_val);
                    }
                    if (ap) ap[idx] = (fi_u16)ia;
                }
            }
        }
    }

    *out_bpc    = bpc;
    *out_layout = layout;
    *out_matrix = matrix;
    *out_y      = yp;
    *out_u      = up;
    *out_v      = vp;
    *out_a      = ap;
    *out_uv_w   = uv_w;
    *out_uv_h   = uv_h;
    return 1;

fail:
    g_freeimg_alloc.free_fn(yp);
    g_freeimg_alloc.free_fn(up);
    g_freeimg_alloc.free_fn(vp);
    g_freeimg_alloc.free_fn(ap);
    return 0;
}
