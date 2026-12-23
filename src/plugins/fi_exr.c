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
 * @file fi_exr.c
 * @brief Native OpenEXR format plugin wrapping @c freeimg_exr.c.
 */

#include "../freeimg_plugin.h"
#include "../freeimg_exr.h"

static int s_exr_format_id;

static const char *exr_format(void) { return "EXR"; }
static const char *exr_desc(void)   { return "ILM OpenEXR"; }
static const char *exr_ext(void)    { return "exr"; }
static const char *exr_mime(void)   { return "image/x-exr"; }

static int exr_validate(const freeimg_io *io, freeimg_handle handle) {
    return fi_exr_validate_stream(io, handle);
}

static int exr_supports_bpp(int bpp) {
    (void)bpp;
    return 0;
}

static int exr_supports_type(freeimg_type type) {
    return (type == FREEIMG_TYPE_FLOAT ||
            type == FREEIMG_TYPE_RGBF ||
            type == FREEIMG_TYPE_RGBAF ||
            type == FREEIMG_TYPE_UINT32) ? 1 : 0;
}

static int exr_supports_no_pixels(void) { return 1; }

static freeimg_bitmap *exr_load(const freeimg_io *io, freeimg_handle handle,
                                int page, int flags, void *data) {
    (void)page;
    (void)data;
    return fi_exr_decode_stream(io, handle, flags);
}

static int exr_save(const freeimg_io *io, freeimg_bitmap *dib,
                    freeimg_handle handle, int page, int flags, void *data) {
    (void)page;
    (void)data;
    return fi_exr_encode_stream(io, dib, handle, flags);
}

void fi_init_exr(freeimg_plugin *plugin, int format_id) {
    s_exr_format_id = format_id;
    (void)s_exr_format_id;
    plugin->format_proc               = exr_format;
    plugin->description_proc          = exr_desc;
    plugin->extension_proc            = exr_ext;
    plugin->regexpr_proc              = NULL;
    plugin->open_proc                 = NULL;
    plugin->close_proc                = NULL;
    plugin->pagecount_proc            = NULL;
    plugin->load_proc                 = exr_load;
    plugin->save_proc                 = exr_save;
    plugin->validate_proc             = exr_validate;
    plugin->mime_proc                 = exr_mime;
    plugin->supports_export_bpp_proc  = exr_supports_bpp;
    plugin->supports_export_type_proc = exr_supports_type;
    plugin->supports_icc_profiles_proc= NULL;
    plugin->supports_no_pixels_proc   = exr_supports_no_pixels;
}
