/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_jpeg_xform.c
 * @brief Lossless JPEG transformations (rotate/flip/transpose/crop) via
 *        LibJPEG's DCT-domain @c transupp engine with custom I/O, Unicode
 *        paths, and zero @c stderr output.
 */

#include "freeimg_toolkit.h"
#include "freeimg_alloc.h"
#include "freeimg_log.h"
#include "freeimg_io.h"
#include <setjmp.h>
#include <stdio.h>
#include <string.h>

#include "third_party/libjpeg/jinclude.h"
#include "third_party/libjpeg/jpeglib.h"
#include "third_party/libjpeg/jerror.h"
#include "third_party/libjpeg/transupp.h"

#define FI_JX_BUF_SIZE 8192

typedef struct fi_jx_err_mgr {
    struct jpeg_error_mgr pub;
    jmp_buf               jb;
} fi_jx_err_mgr;

static void fi_jx_error_exit(j_common_ptr cinfo)
{
    fi_jx_err_mgr *e = (fi_jx_err_mgr *)cinfo->err;
    char msg[JMSG_LENGTH_MAX];
    (*cinfo->err->format_message)(cinfo, msg);
    freeimg_log_puts(FREEIMG_FIF_JPEG, FREEIMG_LOG_ERROR, msg);
    longjmp(e->jb, 1);
}

static void fi_jx_output_message(j_common_ptr cinfo)
{
    char msg[JMSG_LENGTH_MAX];
    (*cinfo->err->format_message)(cinfo, msg);
    freeimg_log_puts(FREEIMG_FIF_JPEG, FREEIMG_LOG_WARNING, msg);
}

typedef struct fi_jx_src_mgr {
    struct jpeg_source_mgr pub;
    const freeimg_io      *io;
    freeimg_handle         handle;
    JOCTET                 buf[FI_JX_BUF_SIZE];
    int                    start_of_file;
} fi_jx_src_mgr;

static void fi_jx_init_source(j_decompress_ptr cinfo)
{
    fi_jx_src_mgr *s = (fi_jx_src_mgr *)cinfo->src;
    s->start_of_file = 1;
}

static boolean fi_jx_fill_input(j_decompress_ptr cinfo)
{
    fi_jx_src_mgr *s = (fi_jx_src_mgr *)cinfo->src;
    unsigned int n = s->io->read_proc(s->buf, 1U, FI_JX_BUF_SIZE, s->handle);
    if (n == 0U) {
        if (s->start_of_file) {
            ERREXIT(cinfo, JERR_INPUT_EMPTY);
        }
        s->buf[0] = (JOCTET)0xFF;
        s->buf[1] = (JOCTET)JPEG_EOI;
        n = 2U;
    }
    s->pub.next_input_byte = s->buf;
    s->pub.bytes_in_buffer = (size_t)n;
    s->start_of_file       = 0;
    return TRUE;
}

static void fi_jx_skip_input(j_decompress_ptr cinfo, long num_bytes)
{
    fi_jx_src_mgr *s = (fi_jx_src_mgr *)cinfo->src;
    if (num_bytes > 0L) {
        while (num_bytes > (long)s->pub.bytes_in_buffer) {
            num_bytes -= (long)s->pub.bytes_in_buffer;
            fi_jx_fill_input(cinfo);
        }
        s->pub.next_input_byte += (size_t)num_bytes;
        s->pub.bytes_in_buffer -= (size_t)num_bytes;
    }
}

static void fi_jx_term_source(j_decompress_ptr cinfo)
{
    (void)cinfo;
}

typedef struct fi_jx_dst_mgr {
    struct jpeg_destination_mgr pub;
    const freeimg_io           *io;
    freeimg_handle              handle;
    JOCTET                      buf[FI_JX_BUF_SIZE];
} fi_jx_dst_mgr;

static void fi_jx_init_dest(j_compress_ptr cinfo)
{
    fi_jx_dst_mgr *d = (fi_jx_dst_mgr *)cinfo->dest;
    d->pub.next_output_byte = d->buf;
    d->pub.free_in_buffer   = FI_JX_BUF_SIZE;
}

static boolean fi_jx_empty_output(j_compress_ptr cinfo)
{
    fi_jx_dst_mgr *d = (fi_jx_dst_mgr *)cinfo->dest;
    if (d->io->write_proc(d->buf, 1U, FI_JX_BUF_SIZE, d->handle) != FI_JX_BUF_SIZE) {
        ERREXIT(cinfo, JERR_FILE_WRITE);
    }
    d->pub.next_output_byte = d->buf;
    d->pub.free_in_buffer   = FI_JX_BUF_SIZE;
    return TRUE;
}

static void fi_jx_term_dest(j_compress_ptr cinfo)
{
    fi_jx_dst_mgr *d = (fi_jx_dst_mgr *)cinfo->dest;
    size_t count = FI_JX_BUF_SIZE - d->pub.free_in_buffer;
    if (count > 0) {
        if (d->io->write_proc(d->buf, 1U, (unsigned int)count, d->handle) != (unsigned int)count) {
            ERREXIT(cinfo, JERR_FILE_WRITE);
        }
    }
}

int EXPORT freeimg_jpeg_transform_from_handle(const freeimg_io *src_io, freeimg_handle src_handle,
                                              const freeimg_io *dst_io, freeimg_handle dst_handle,
                                              freeimg_jpeg_op operation,
                                              int *left, int *top, int *right, int *bottom,
                                              int perfect)
{
    struct jpeg_decompress_struct srcinfo;
    struct jpeg_compress_struct   dstinfo;
    fi_jx_err_mgr  jsrcerr, jdsterr;
    fi_jx_src_mgr  src_mgr;
    fi_jx_dst_mgr  dst_mgr;
    jpeg_transform_info xform;
    jvirt_barray_ptr *src_coef;
    jvirt_barray_ptr *dst_coef;

    if (src_io == NULL || src_handle == NULL || dst_io == NULL || dst_handle == NULL) {
        return 0;
    }

    memset(&xform, 0, sizeof(xform));
    xform.transform       = (JXFORM_CODE)operation;
    xform.perfect         = perfect ? TRUE : FALSE;
    xform.trim            = FALSE;
    xform.force_grayscale = FALSE;
    xform.crop            = FALSE;

    srcinfo.err = jpeg_std_error(&jsrcerr.pub);
    jsrcerr.pub.error_exit     = fi_jx_error_exit;
    jsrcerr.pub.output_message = fi_jx_output_message;

    dstinfo.err = jpeg_std_error(&jdsterr.pub);
    jdsterr.pub.error_exit     = fi_jx_error_exit;
    jdsterr.pub.output_message = fi_jx_output_message;

    if (setjmp(jsrcerr.jb) != 0 || setjmp(jdsterr.jb) != 0) {
        jpeg_destroy_compress(&dstinfo);
        jpeg_destroy_decompress(&srcinfo);
        return 0;
    }

    jpeg_create_decompress(&srcinfo);
    jpeg_create_compress(&dstinfo);

    src_mgr.pub.init_source       = fi_jx_init_source;
    src_mgr.pub.fill_input_buffer = fi_jx_fill_input;
    src_mgr.pub.skip_input_data   = fi_jx_skip_input;
    src_mgr.pub.resync_to_restart = jpeg_resync_to_restart;
    src_mgr.pub.term_source       = fi_jx_term_source;
    src_mgr.pub.bytes_in_buffer   = 0;
    src_mgr.pub.next_input_byte   = NULL;
    src_mgr.io                    = src_io;
    src_mgr.handle                = src_handle;
    srcinfo.src                   = &src_mgr.pub;

    jcopy_markers_setup(&srcinfo, JCOPYOPT_ALL);
    (void)jpeg_read_header(&srcinfo, TRUE);

    if (left != NULL && top != NULL && right != NULL && bottom != NULL) {
        int l = *left, t = *top, r = *right, b = *bottom;
        if (l >= 0 && t >= 0 && r > l && b > t) {
            xform.crop         = TRUE;
            xform.crop_xoffset = (JDIMENSION)l;
            xform.crop_xoffset_set = JCROP_POS;
            xform.crop_yoffset = (JDIMENSION)t;
            xform.crop_yoffset_set = JCROP_POS;
            xform.crop_width   = (JDIMENSION)(r - l);
            xform.crop_width_set = JCROP_POS;
            xform.crop_height  = (JDIMENSION)(b - t);
            xform.crop_height_set = JCROP_POS;
        }
    }

    if (!jtransform_request_workspace(&srcinfo, &xform)) {
        jpeg_destroy_compress(&dstinfo);
        jpeg_destroy_decompress(&srcinfo);
        return 0;
    }

    src_coef = jpeg_read_coefficients(&srcinfo);
    jpeg_copy_critical_parameters(&srcinfo, &dstinfo);
    dst_coef = jtransform_adjust_parameters(&srcinfo, &dstinfo, src_coef, &xform);

    dst_mgr.pub.init_destination    = fi_jx_init_dest;
    dst_mgr.pub.empty_output_buffer = fi_jx_empty_output;
    dst_mgr.pub.term_destination    = fi_jx_term_dest;
    dst_mgr.io                      = dst_io;
    dst_mgr.handle                  = dst_handle;
    dstinfo.dest                    = &dst_mgr.pub;

    jpeg_write_coefficients(&dstinfo, dst_coef);
    jcopy_markers_execute(&srcinfo, &dstinfo, JCOPYOPT_ALL);
    jtransform_execute_transformation(&srcinfo, &dstinfo, src_coef, &xform);

    jpeg_finish_compress(&dstinfo);
    jpeg_destroy_compress(&dstinfo);
    (void)jpeg_finish_decompress(&srcinfo);
    jpeg_destroy_decompress(&srcinfo);
    return 1;
}

int EXPORT freeimg_jpeg_transform_from_fp(FILE *src_fp, FILE *dst_fp,
                                          freeimg_jpeg_op operation,
                                          int *left, int *top, int *right, int *bottom,
                                          int perfect)
{
    freeimg_io io;
    if (src_fp == NULL || dst_fp == NULL) return 0;
    freeimg_set_default_io(&io);
    return freeimg_jpeg_transform_from_handle(&io, (freeimg_handle)src_fp,
                                              &io, (freeimg_handle)dst_fp,
                                              operation, left, top, right, bottom, perfect);
}

int EXPORT freeimg_jpeg_transform_combined(const char *src_file, const char *dst_file,
                                           freeimg_jpeg_op operation,
                                           int *left, int *top, int *right, int *bottom,
                                           int perfect)
{
    FILE *sf, *df;
    int ok;
    if (src_file == NULL || dst_file == NULL) return 0;
    sf = freeimg_open_file(src_file, "rb");
    if (sf == NULL) return 0;
    df = freeimg_create_file(dst_file);
    if (df == NULL) {
        freeimg_close_file(sf);
        return 0;
    }
    ok = freeimg_jpeg_transform_from_fp(sf, df, operation, left, top, right, bottom, perfect);
    freeimg_close_file(df);
    freeimg_close_file(sf);
    return ok;
}

int EXPORT freeimg_jpeg_transform_combined_w(const wchar_t *src_file, const wchar_t *dst_file,
                                             freeimg_jpeg_op operation,
                                             int *left, int *top, int *right, int *bottom,
                                             int perfect)
{
    static const wchar_t rb[3] = { (wchar_t)'r', (wchar_t)'b', (wchar_t)0 };
    FILE *sf, *df;
    int ok;
    if (src_file == NULL || dst_file == NULL) return 0;
    sf = freeimg_open_file_w(src_file, rb);
    if (sf == NULL) return 0;
    df = freeimg_create_file_w(dst_file);
    if (df == NULL) {
        freeimg_close_file(sf);
        return 0;
    }
    ok = freeimg_jpeg_transform_from_fp(sf, df, operation, left, top, right, bottom, perfect);
    freeimg_close_file(df);
    freeimg_close_file(sf);
    return ok;
}

int EXPORT freeimg_jpeg_transform(const char *src_file, const char *dst_file,
                                  freeimg_jpeg_op operation, int perfect)
{
    return freeimg_jpeg_transform_combined(src_file, dst_file, operation, NULL, NULL, NULL, NULL, perfect);
}

int EXPORT freeimg_jpeg_transform_w(const wchar_t *src_file, const wchar_t *dst_file,
                                    freeimg_jpeg_op operation, int perfect)
{
    return freeimg_jpeg_transform_combined_w(src_file, dst_file, operation, NULL, NULL, NULL, NULL, perfect);
}

int EXPORT freeimg_jpeg_crop(const char *src_file, const char *dst_file,
                             int left, int top, int right, int bottom)
{
    return freeimg_jpeg_transform_combined(src_file, dst_file, FREEIMG_JPEG_OP_NONE,
                                           &left, &top, &right, &bottom, 0);
}

int EXPORT freeimg_jpeg_crop_w(const wchar_t *src_file, const wchar_t *dst_file,
                               int left, int top, int right, int bottom)
{
    return freeimg_jpeg_transform_combined_w(src_file, dst_file, FREEIMG_JPEG_OP_NONE,
                                             &left, &top, &right, &bottom, 0);
}

int EXPORT freeimg_jpeg_transform_combined_from_memory(freeimg_memory *src_stream,
                                                       freeimg_memory *dst_stream,
                                                       freeimg_jpeg_op operation,
                                                       int *left, int *top, int *right, int *bottom,
                                                       int perfect)
{
    freeimg_io io;
    if (src_stream == NULL || dst_stream == NULL) return 0;
    freeimg_set_memory_io(&io);
    return freeimg_jpeg_transform_from_handle(&io, (freeimg_handle)src_stream,
                                              &io, (freeimg_handle)dst_stream,
                                              operation, left, top, right, bottom, perfect);
}
