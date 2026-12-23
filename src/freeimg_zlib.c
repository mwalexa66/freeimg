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
 * @file freeimg_zlib.c
 * @brief ZLib compression, GZip, GUnzip, and CRC32 implementation.
 */

#include "freeimg_zlib.h"
#include "freeimg_log.h"
#include "core/fi_sbuf.h"
#include "third_party/zlib/zlib.h"
#include <string.h>

fi_u32 EXPORT freeimg_zlib_compress(fi_u8 *target, fi_u32 target_size,
                                    const fi_u8 *source, fi_u32 source_size)
{
    uLongf dest_len = (uLongf)target_size;
    int zerr;

    if (target == NULL || source == NULL || target_size == 0U) {
        return 0U;
    }
    zerr = compress(target, &dest_len, source, (uLong)source_size);
    if (zerr == Z_OK) {
        return (fi_u32)dest_len;
    }
    freeimg_log_msg(FREEIMG_FIF_UNKNOWN, FREEIMG_LOG_ERROR, "ZLib compress error: %s", zError(zerr));
    return 0U;
}

fi_u32 EXPORT freeimg_zlib_uncompress(fi_u8 *target, fi_u32 target_size,
                                      const fi_u8 *source, fi_u32 source_size)
{
    uLongf dest_len = (uLongf)target_size;
    int zerr;

    if (target == NULL || source == NULL || target_size == 0U) {
        return 0U;
    }
    zerr = uncompress(target, &dest_len, source, (uLong)source_size);
    if (zerr == Z_OK) {
        return (fi_u32)dest_len;
    }
    freeimg_log_msg(FREEIMG_FIF_UNKNOWN, FREEIMG_LOG_ERROR, "ZLib uncompress error: %s", zError(zerr));
    return 0U;
}

fi_u32 EXPORT freeimg_zlib_gzip(fi_u8 *target, fi_u32 target_size,
                                const fi_u8 *source, fi_u32 source_size)
{
    z_stream strm;
    int zerr;
    fi_u32 crc;
    fi_u32 out_len;

    if (target == NULL || source == NULL || target_size < 18U) {
        return 0U;
    }

    /* 10-byte GZip header */
    target[0] = 0x1FU;
    target[1] = 0x8BU;
    target[2] = (fi_u8)Z_DEFLATED;
    target[3] = 0U;
    target[4] = 0U;
    target[5] = 0U;
    target[6] = 0U;
    target[7] = 0U;
    target[8] = 2U; /* max compression */
    target[9] = 0xFFU; /* unknown OS */

    memset(&strm, 0, sizeof(strm));
    zerr = deflateInit2(&strm, Z_BEST_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
    if (zerr != Z_OK) {
        freeimg_log_msg(FREEIMG_FIF_UNKNOWN, FREEIMG_LOG_ERROR, "ZLib gzip init error: %s", zError(zerr));
        return 0U;
    }

    strm.next_in   = (Bytef *)source;
    strm.avail_in  = (uInt)source_size;
    strm.next_out  = (Bytef *)(target + 10);
    strm.avail_out = (uInt)(target_size - 18U);

    zerr = deflate(&strm, Z_FINISH);
    out_len = (fi_u32)strm.total_out;
    deflateEnd(&strm);

    if (zerr != Z_STREAM_END) {
        freeimg_log_msg(FREEIMG_FIF_UNKNOWN, FREEIMG_LOG_ERROR, "ZLib gzip error: %s", zError(zerr));
        return 0U;
    }

    crc = (fi_u32)crc32(0UL, source, (uInt)source_size);
    fi_write_le32(target + 10U + out_len, crc);
    fi_write_le32(target + 14U + out_len, source_size);
    return 18U + out_len;
}

static int fi_gz_getbyte(z_stream *s)
{
    if (s->avail_in == 0U) {
        return -1;
    }
    s->avail_in--;
    return (int)(*(s->next_in)++);
}

static int fi_gz_skip_header(z_stream *s)
{
    int flags;
    int c;
    int i;

    if (fi_gz_getbyte(s) != 0x1F || fi_gz_getbyte(s) != 0x8B) {
        return Z_DATA_ERROR;
    }
    if (fi_gz_getbyte(s) != Z_DEFLATED) {
        return Z_DATA_ERROR;
    }
    flags = fi_gz_getbyte(s);
    if (flags < 0 || (flags & 0xE0) != 0) {
        return Z_DATA_ERROR;
    }
    for (i = 0; i < 6; i++) {
        if (fi_gz_getbyte(s) < 0) {
            return Z_DATA_ERROR;
        }
    }
    if ((flags & 0x04) != 0) {
        int lo = fi_gz_getbyte(s);
        int hi = fi_gz_getbyte(s);
        int xlen;
        if (lo < 0 || hi < 0) {
            return Z_DATA_ERROR;
        }
        xlen = lo | (hi << 8);
        while (xlen-- > 0) {
            if (fi_gz_getbyte(s) < 0) {
                return Z_DATA_ERROR;
            }
        }
    }
    if ((flags & 0x08) != 0) {
        while ((c = fi_gz_getbyte(s)) > 0) {
        }
        if (c < 0) {
            return Z_DATA_ERROR;
        }
    }
    if ((flags & 0x10) != 0) {
        while ((c = fi_gz_getbyte(s)) > 0) {
        }
        if (c < 0) {
            return Z_DATA_ERROR;
        }
    }
    if ((flags & 0x02) != 0) {
        if (fi_gz_getbyte(s) < 0 || fi_gz_getbyte(s) < 0) {
            return Z_DATA_ERROR;
        }
    }
    return Z_OK;
}

fi_u32 EXPORT freeimg_zlib_gunzip(fi_u8 *target, fi_u32 target_size,
                                  const fi_u8 *source, fi_u32 source_size)
{
    z_stream strm;
    int zerr;
    fi_u32 out_len = 0U;

    if (target == NULL || source == NULL || source_size == 0U || target_size == 0U) {
        return 0U;
    }

    memset(&strm, 0, sizeof(strm));
    zerr = inflateInit2(&strm, -MAX_WBITS);
    if (zerr != Z_OK) {
        freeimg_log_msg(FREEIMG_FIF_UNKNOWN, FREEIMG_LOG_ERROR, "ZLib gunzip init error: %s", zError(zerr));
        return 0U;
    }

    strm.next_in   = (Bytef *)source;
    strm.avail_in  = (uInt)source_size;
    strm.next_out  = (Bytef *)target;
    strm.avail_out = (uInt)target_size;

    zerr = fi_gz_skip_header(&strm);
    if (zerr == Z_OK) {
        zerr = inflate(&strm, Z_FINISH);
        if (zerr == Z_OK || zerr == Z_STREAM_END || zerr == Z_BUF_ERROR) {
            out_len = target_size - (fi_u32)strm.avail_out;
        }
    }
    inflateEnd(&strm);

    if (zerr != Z_OK && zerr != Z_STREAM_END) {
        freeimg_log_msg(FREEIMG_FIF_UNKNOWN, FREEIMG_LOG_ERROR, "ZLib gunzip error: %s", zError(zerr));
        return 0U;
    }
    return out_len;
}

fi_u32 EXPORT freeimg_zlib_crc32(fi_u32 crc, const fi_u8 *source, fi_u32 source_size)
{
    return (fi_u32)crc32((uLong)crc, (const Bytef *)source, (uInt)source_size);
}
