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
 * @file fi_dlist.h
 * @brief Intrusive doubly-linked list container (adapted from @c libdglib).
 */

#ifndef FI_DLIST_H
#define FI_DLIST_H

#include "../freeimg_types.h"
#include "../freeimg_alloc.h"
#include <stddef.h>

typedef struct fi_dlist_node {
    struct fi_dlist_node *prev;
    struct fi_dlist_node *next;
} fi_dlist_node;

typedef struct fi_dlist {
    fi_dlist_node *head;
    fi_dlist_node *tail;
    size_t         size;
} fi_dlist;

#define FI_DLST_USERSPACE(n) ((n) != NULL ? (void *)((fi_dlist_node *)(n) + 1) : NULL)
#define FI_DLST_HEADER(n)    ((n) != NULL ? ((fi_dlist_node *)(n) - 1) : NULL)

#ifdef __cplusplus
extern "C" {
#endif

void  fi_dlist_init_in(fi_dlist *l);
void  fi_dlist_push_front_node(fi_dlist *l, fi_dlist_node *n);
void  fi_dlist_push_back_node(fi_dlist *l, fi_dlist_node *n);
void  fi_dlist_unlink_node(fi_dlist *l, fi_dlist_node *n);
fi_dlist_node *fi_dlist_pop_front_node(fi_dlist *l);
fi_dlist_node *fi_dlist_pop_back_node(fi_dlist *l);

#ifdef __cplusplus
}
#endif

#endif /* FI_DLIST_H */
