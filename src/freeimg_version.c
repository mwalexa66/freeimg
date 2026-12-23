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
 * @file freeimg_version.c
 * @brief Library version info, initialization, and symmetric zero-leak teardown.
 */

#include "freeimg.h"

const char EXPORT *freeimg_get_name(void) {
    return "freeimg";
}

const char EXPORT *freeimg_get_version(void) {
    return "1.0.0";
}

const char EXPORT *freeimg_get_copyright_message(void) {
    return "freeimg 1.0.0 - Standalone ANSI C89 Image Library. "
           "Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand). "
           "Licensed under the MIT License.";
}

void EXPORT freeimg_init(int load_local_plugins_only) {
    (void)load_local_plugins_only;
    if (!freeimg_alloc_is_custom() && g_freeimg_alloc.malloc_fn == NULL) {
        freeimg_alloc_init();
    }
    fi_plugin_ensure_initialized();
}

void EXPORT freeimg_shutdown(void) {
    freeimg_threadpool_global_shutdown();
    fi_plugin_registry_shutdown();
    freeimg_metadata_pool_shutdown();
    freeimg_bitmap_pool_shutdown();
    freeimg_io_pool_shutdown();
}
