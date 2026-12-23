/******************************************************************************
 * MIT License
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 ******************************************************************************/

/**
 * @file jxr_freeimg_shim.h
 * @brief Routes LibJXR heap allocations through ::g_freeimg_alloc and routes
 *        LibJXR diagnostic @c printf calls through @c freeimg_log (zero stdout).
 */

#ifndef JXR_FREEIMG_SHIM_H
#define JXR_FREEIMG_SHIM_H

#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include "../../../freeimg_alloc.h"
#include "../../../freeimg_log.h"

#ifdef __cplusplus
extern "C" {
#endif

int freeimg_jxr_printf(const char *fmt, ...);

#ifdef __cplusplus
}
#endif

#ifndef FREEIMG_JXR_SHIM_IMPL
#  undef malloc
#  undef calloc
#  undef realloc
#  undef free
#  undef printf
#  define malloc(s)     g_freeimg_alloc.malloc_fn(s)
#  define calloc(n, s)  g_freeimg_alloc.calloc_fn((n), (s))
#  define realloc(p, s) g_freeimg_alloc.realloc_fn((p), (s))
#  define free(p)       g_freeimg_alloc.free_fn(p)
#  define printf        freeimg_jxr_printf
#endif

#endif /* JXR_FREEIMG_SHIM_H */
