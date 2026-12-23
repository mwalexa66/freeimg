/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_tonemap.h
 * @brief High Dynamic Range (HDR) tone mapping operators (Drago 2003,
 *        Reinhard 2005, Fattal 2002) and V-cycle Multigrid Poisson solver.
 */

#ifndef FREEIMG_TONEMAP_H
#define FREEIMG_TONEMAP_H

#include "freeimg_types.h"

#ifdef __cplusplus
extern "C" {
#endif

freeimg_bitmap EXPORT *freeimg_tonemapping(freeimg_bitmap *dib,
                                           freeimg_tmo tmo,
                                           double first_param,
                                           double second_param);

freeimg_bitmap EXPORT *freeimg_tmo_drago03(freeimg_bitmap *src,
                                           double gamma,
                                           double exposure);

freeimg_bitmap EXPORT *freeimg_tmo_reinhard05(freeimg_bitmap *src,
                                              double intensity,
                                              double contrast);

freeimg_bitmap EXPORT *freeimg_tmo_reinhard05_ex(freeimg_bitmap *src,
                                                 double intensity,
                                                 double contrast,
                                                 double adaptation,
                                                 double color_correction);

freeimg_bitmap EXPORT *freeimg_tmo_fattal02(freeimg_bitmap *src,
                                            double color_saturation,
                                            double attenuation);

freeimg_bitmap EXPORT *freeimg_multigrid_poisson_solver(freeimg_bitmap *laplacian,
                                                        int ncycle);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_TONEMAP_H */
