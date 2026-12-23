/******************************************************************************
 * MIT License
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 ******************************************************************************/

#define FREEIMG_JXR_SHIM_IMPL 1
#include "jxr_freeimg_shim.h"

int freeimg_jxr_printf(const char *fmt, ...)
{
    va_list ap;
    if (fmt == NULL) {
        return 0;
    }
    va_start(ap, fmt);
    freeimg_log_vmsg(FREEIMG_FIF_JXR, FREEIMG_LOG_DEBUG, fmt, ap);
    va_end(ap);
    return 0;
}
