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
 * @file fi_bitset.h
 * @brief Dynamic bitset with small-buffer optimization (adapted from @c libdglib).
 */

#ifndef FI_BITSET_H
#define FI_BITSET_H

#include "../freeimg_types.h"
#include "../freeimg_alloc.h"
#include <stddef.h>

#define FI_BITSET_INLINE_WORDS 4

typedef struct fi_bitset {
    unsigned long *words;
    size_t         num_bits;
    size_t         num_words;
    size_t         cap_words;
    unsigned long  inline_words[FI_BITSET_INLINE_WORDS];
} fi_bitset;

#ifdef __cplusplus
extern "C" {
#endif

void   fi_bitset_init_stack(fi_bitset *bs, size_t num_bits);
void   fi_bitset_destroy_stack(fi_bitset *bs);
int    fi_bitset_resize(fi_bitset *bs, size_t new_num_bits);
void   fi_bitset_clear(fi_bitset *bs);
int    fi_bitset_set_grow(fi_bitset *bs, size_t bit);
int    fi_bitset_clear_bit(fi_bitset *bs, size_t bit);
int    fi_bitset_test(const fi_bitset *bs, size_t bit);
size_t fi_bitset_count(const fi_bitset *bs);

#ifdef __cplusplus
}
#endif

#endif /* FI_BITSET_H */
