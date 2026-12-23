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
 * @file fi_bitset.c
 * @brief Dynamic bitset implementation with inline small-buffer storage.
 */

#include "fi_bitset.h"
#include <limits.h>
#include <string.h>

#define FI_BITS_PER_WORD (sizeof(unsigned long) * CHAR_BIT)

static size_t fi_words_for_bits(size_t nbits)
{
    if (nbits == 0) {
        return 0;
    }
    return ((nbits - 1) / FI_BITS_PER_WORD) + 1;
}

void fi_bitset_init_stack(fi_bitset *bs, size_t num_bits)
{
    size_t nw;
    if (bs == NULL) {
        return;
    }
    memset(bs->inline_words, 0, sizeof(bs->inline_words));
    bs->words     = bs->inline_words;
    bs->num_bits  = 0;
    bs->num_words = 0;
    bs->cap_words = FI_BITSET_INLINE_WORDS;

    nw = fi_words_for_bits(num_bits);
    if (nw <= FI_BITSET_INLINE_WORDS) {
        bs->num_bits  = num_bits;
        bs->num_words = nw;
    } else {
        (void)fi_bitset_resize(bs, num_bits);
    }
}

void fi_bitset_destroy_stack(fi_bitset *bs)
{
    if (bs == NULL) {
        return;
    }
    if (bs->words != NULL && bs->words != bs->inline_words) {
        g_freeimg_alloc.free_fn(bs->words);
    }
    bs->words     = bs->inline_words;
    bs->num_bits  = 0;
    bs->num_words = 0;
    bs->cap_words = FI_BITSET_INLINE_WORDS;
}

int fi_bitset_resize(fi_bitset *bs, size_t new_num_bits)
{
    size_t new_words;
    unsigned long *buf;
    size_t copy_words;

    if (bs == NULL) {
        return -1;
    }
    new_words = fi_words_for_bits(new_num_bits);
    if (new_words > bs->cap_words) {
        size_t next_cap = bs->cap_words * 2;
        if (next_cap < new_words) {
            next_cap = new_words;
        }
        buf = (unsigned long *)g_freeimg_alloc.calloc_fn(next_cap, sizeof(unsigned long));
        if (buf == NULL) {
            return -1;
        }
        copy_words = bs->num_words;
        if (copy_words > 0) {
            memcpy(buf, bs->words, copy_words * sizeof(unsigned long));
        }
        if (bs->words != bs->inline_words) {
            g_freeimg_alloc.free_fn(bs->words);
        }
        bs->words     = buf;
        bs->cap_words = next_cap;
    } else if (new_words > bs->num_words) {
        memset(bs->words + bs->num_words, 0, (new_words - bs->num_words) * sizeof(unsigned long));
    }

    bs->num_bits  = new_num_bits;
    bs->num_words = new_words;
    return 0;
}

void fi_bitset_clear(fi_bitset *bs)
{
    if (bs == NULL || bs->words == NULL || bs->num_words == 0) {
        return;
    }
    memset(bs->words, 0, bs->num_words * sizeof(unsigned long));
}

int fi_bitset_set_grow(fi_bitset *bs, size_t bit)
{
    size_t w;
    unsigned int b;
    if (bs == NULL) {
        return -1;
    }
    if (bit >= bs->num_bits) {
        if (fi_bitset_resize(bs, bit + 1) != 0) {
            return -1;
        }
    }
    w = bit / FI_BITS_PER_WORD;
    b = (unsigned int)(bit % FI_BITS_PER_WORD);
    bs->words[w] |= (1UL << b);
    return 0;
}

int fi_bitset_clear_bit(fi_bitset *bs, size_t bit)
{
    size_t w;
    unsigned int b;
    if (bs == NULL || bit >= bs->num_bits) {
        return -1;
    }
    w = bit / FI_BITS_PER_WORD;
    b = (unsigned int)(bit % FI_BITS_PER_WORD);
    bs->words[w] &= ~(1UL << b);
    return 0;
}

int fi_bitset_test(const fi_bitset *bs, size_t bit)
{
    size_t w;
    unsigned int b;
    if (bs == NULL || bit >= bs->num_bits) {
        return 0;
    }
    w = bit / FI_BITS_PER_WORD;
    b = (unsigned int)(bit % FI_BITS_PER_WORD);
    return ((bs->words[w] & (1UL << b)) != 0UL) ? 1 : 0;
}

size_t fi_bitset_count(const fi_bitset *bs)
{
    size_t i;
    size_t cnt = 0;
    if (bs == NULL || bs->words == NULL) {
        return 0;
    }
    for (i = 0; i < bs->num_words; i++) {
        unsigned long v = bs->words[i];
        while (v != 0UL) {
            v &= (v - 1UL);
            cnt++;
        }
    }
    return cnt;
}
