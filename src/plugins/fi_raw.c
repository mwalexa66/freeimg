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
 * @file fi_raw.c
 * @brief Pure ANSI C89 non-Foveon camera RAW format plugin wrapping
 *        @c freeimg_dcraw.c.
 */

#include "../freeimg_plugin.h"
#include "../freeimg_dcraw.h"

static int s_raw_format_id;

static const char *raw_format(void) { return "RAW"; }
static const char *raw_desc(void)   { return "RAW camera image"; }
static const char *raw_ext(void) {
    return "3fr,arw,bay,bmq,cap,cine,cr2,crw,cs1,dc2,dcr,drf,dsc,dng,"
           "erf,fff,ia,iiq,k25,kc2,kdc,mdc,mef,mos,mrw,nef,nrw,orf,"
           "pef,ptx,pxn,qtk,raf,raw,rdc,rw2,rwl,rwz,sr2,srf,srw,sti";
}
static const char *raw_mime(void)   { return "image/x-dcraw"; }

static int raw_validate(const freeimg_io *io, freeimg_handle handle) {
    return fi_raw_validate_stream(io, handle);
}

static int raw_supports_no_pixels(void) { return 1; }

static freeimg_bitmap *raw_load(const freeimg_io *io, freeimg_handle handle,
                                int page, int flags, void *data) {
    (void)page;
    (void)data;
    return fi_raw_decode_stream(io, handle, flags);
}

void fi_init_raw(freeimg_plugin *plugin, int format_id) {
    s_raw_format_id = format_id;
    (void)s_raw_format_id;
    plugin->format_proc               = raw_format;
    plugin->description_proc          = raw_desc;
    plugin->extension_proc            = raw_ext;
    plugin->regexpr_proc              = NULL;
    plugin->open_proc                 = NULL;
    plugin->close_proc                = NULL;
    plugin->pagecount_proc            = NULL;
    plugin->load_proc                 = raw_load;
    plugin->save_proc                 = NULL;
    plugin->validate_proc             = raw_validate;
    plugin->mime_proc                 = raw_mime;
    plugin->supports_export_bpp_proc  = NULL;
    plugin->supports_export_type_proc = NULL;
    plugin->supports_icc_profiles_proc= NULL;
    plugin->supports_no_pixels_proc   = raw_supports_no_pixels;
}
