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
 * @file fi_dlist.c
 * @brief Intrusive doubly-linked list O(1) link/unlink implementation.
 */

#include "fi_dlist.h"

void fi_dlist_init_in(fi_dlist *l)
{
    if (l == NULL) {
        return;
    }
    l->head = NULL;
    l->tail = NULL;
    l->size = 0;
}

void fi_dlist_push_front_node(fi_dlist *l, fi_dlist_node *n)
{
    if (l == NULL || n == NULL) {
        return;
    }
    n->prev = NULL;
    n->next = l->head;
    if (l->head != NULL) {
        l->head->prev = n;
    } else {
        l->tail = n;
    }
    l->head = n;
    l->size++;
}

void fi_dlist_push_back_node(fi_dlist *l, fi_dlist_node *n)
{
    if (l == NULL || n == NULL) {
        return;
    }
    n->next = NULL;
    n->prev = l->tail;
    if (l->tail != NULL) {
        l->tail->next = n;
    } else {
        l->head = n;
    }
    l->tail = n;
    l->size++;
}

void fi_dlist_unlink_node(fi_dlist *l, fi_dlist_node *n)
{
    if (l == NULL || n == NULL || l->size == 0) {
        return;
    }
    if (n->prev != NULL) {
        n->prev->next = n->next;
    } else if (l->head == n) {
        l->head = n->next;
    }
    if (n->next != NULL) {
        n->next->prev = n->prev;
    } else if (l->tail == n) {
        l->tail = n->prev;
    }
    n->prev = NULL;
    n->next = NULL;
    l->size--;
}

fi_dlist_node *fi_dlist_pop_front_node(fi_dlist *l)
{
    fi_dlist_node *n;
    if (l == NULL || l->head == NULL) {
        return NULL;
    }
    n = l->head;
    fi_dlist_unlink_node(l, n);
    return n;
}

fi_dlist_node *fi_dlist_pop_back_node(fi_dlist *l)
{
    fi_dlist_node *n;
    if (l == NULL || l->tail == NULL) {
        return NULL;
    }
    n = l->tail;
    fi_dlist_unlink_node(l, n);
    return n;
}
