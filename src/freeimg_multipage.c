/*
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 * SPDX-License-Identifier: MIT
 */

/**
 * @file freeimg_multipage.c
 * @brief Multi-page bitmap implementation using slab-pooled intrusive page
 *        nodes and bitset dirty tracking.
 */

#include "freeimg_multipage.h"
#include "freeimg_plugin.h"
#include "freeimg_bitmap.h"
#include "freeimg_alloc.h"
#include "core/fi_dlist.h"
#include "core/fi_mpool.h"
#include "core/fi_sbuf.h"
#include <string.h>

typedef struct fi_mp_page {
    fi_dlist_node   link;
    freeimg_bitmap *dib;       /* Cached/owned page bitmap (NULL if lazy-read from source) */
    int             src_page;  /* Original page index in source stream (-1 if newly added) */
    int             locked;
    int             changed;
} fi_mp_page;

struct freeimg_multibitmap {
    freeimg_format  fif;
    freeimg_io      io;
    freeimg_handle  handle;
    int             owns_file;
    FILE           *owned_fp;
    void           *plugin_data;
    char           *filename;
    wchar_t        *filename_w;
    int             read_only;
    int             changed;
    int             load_flags;
    fi_dlist        pages;
    fi_mpool       *page_pool;
};

static fi_mp_page *fi_mp_node_at(const freeimg_multibitmap *mb, int index)
{
    fi_dlist_node *n;
    int i = 0;

    if (mb == NULL || index < 0 || (size_t)index >= mb->pages.size) {
        return NULL;
    }
    for (n = mb->pages.head; n != NULL; n = n->next, i++) {
        if (i == index) {
            return (fi_mp_page *)n;
        }
    }
    return NULL;
}

static fi_mp_page *fi_mp_alloc_page(freeimg_multibitmap *mb)
{
    fi_mp_page *p = (fi_mp_page *)fi_mpool_calloc(mb->page_pool, 1, sizeof(fi_mp_page));
    if (p != NULL) {
        p->src_page = -1;
    }
    return p;
}

static freeimg_multibitmap *fi_mp_alloc_container(freeimg_format fif, int read_only, int flags)
{
    freeimg_multibitmap *mb;
    const freeimg_plugin *plg = fi_plugin_get(fif);
    if (plg == NULL) {
        return NULL;
    }
    mb = (freeimg_multibitmap *)g_freeimg_alloc.calloc_fn(1, sizeof(freeimg_multibitmap));
    if (mb == NULL) {
        return NULL;
    }
    mb->page_pool = fi_mpool_init(sizeof(fi_mp_page), 32);
    if (mb->page_pool == NULL) {
        g_freeimg_alloc.free_fn(mb);
        return NULL;
    }
    fi_dlist_init_in(&mb->pages);
    mb->fif        = fif;
    mb->read_only  = read_only ? 1 : 0;
    mb->load_flags = flags;
    return mb;
}

static int fi_mp_populate_source_pages(freeimg_multibitmap *mb)
{
    const freeimg_plugin *plg = fi_plugin_get(mb->fif);
    int count = 1;
    int i;

    if (plg == NULL || mb->handle == NULL) {
        return 0;
    }
    if (plg->open_proc != NULL) {
        mb->plugin_data = plg->open_proc(&mb->io, mb->handle, 1);
    }
    if (plg->pagecount_proc != NULL) {
        count = plg->pagecount_proc(&mb->io, mb->handle, mb->plugin_data);
        if (count < 0) {
            count = 0;
        }
    }
    for (i = 0; i < count; i++) {
        fi_mp_page *p = fi_mp_alloc_page(mb);
        if (p == NULL) {
            return 0;
        }
        p->src_page = i;
        fi_dlist_push_back_node(&mb->pages, &p->link);
    }
    return 1;
}

freeimg_multibitmap EXPORT *freeimg_open_multibitmap_from_handle(freeimg_format fif,
                                                                 const freeimg_io *io,
                                                                 freeimg_handle handle,
                                                                 int flags)
{
    freeimg_multibitmap *mb;
    if (io == NULL || handle == NULL) {
        return NULL;
    }
    mb = fi_mp_alloc_container(fif, 1, flags);
    if (mb == NULL) {
        return NULL;
    }
    mb->io     = *io;
    mb->handle = handle;
    if (!fi_mp_populate_source_pages(mb)) {
        freeimg_close_multibitmap(mb, 0);
        return NULL;
    }
    return mb;
}

freeimg_multibitmap EXPORT *freeimg_open_multibitmap_from_fp(freeimg_format fif, FILE *fp, int flags)
{
    freeimg_io io;
    if (fp == NULL) {
        return NULL;
    }
    freeimg_set_default_io(&io);
    return freeimg_open_multibitmap_from_handle(fif, &io, (freeimg_handle)fp, flags);
}

freeimg_multibitmap EXPORT *freeimg_load_multibitmap_from_memory(freeimg_format fif,
                                                                 freeimg_memory *stream,
                                                                 int flags)
{
    freeimg_io io;
    if (stream == NULL) {
        return NULL;
    }
    freeimg_set_memory_io(&io);
    return freeimg_open_multibitmap_from_handle(fif, &io, (freeimg_handle)stream, flags);
}

freeimg_multibitmap EXPORT *freeimg_open_multibitmap(freeimg_format fif,
                                                     const char *filename,
                                                     int create_new,
                                                     int read_only,
                                                     int keep_cache_in_memory,
                                                     int flags)
{
    freeimg_multibitmap *mb;
    (void)keep_cache_in_memory;

    if (filename == NULL || filename[0] == '\0') {
        return NULL;
    }
    mb = fi_mp_alloc_container(fif, read_only, flags);
    if (mb == NULL) {
        return NULL;
    }
    mb->filename = fi_strdup(filename);
    freeimg_set_default_io(&mb->io);

    if (!create_new) {
        mb->owned_fp = freeimg_open_file(filename, "rb");
        if (mb->owned_fp == NULL) {
            freeimg_close_multibitmap(mb, 0);
            return NULL;
        }
        mb->owns_file = 1;
        mb->handle    = (freeimg_handle)mb->owned_fp;
        if (!fi_mp_populate_source_pages(mb)) {
            freeimg_close_multibitmap(mb, 0);
            return NULL;
        }
    } else {
        mb->changed = 1;
    }
    return mb;
}

freeimg_multibitmap EXPORT *freeimg_open_multibitmap_w(freeimg_format fif,
                                                       const wchar_t *filename,
                                                       int create_new,
                                                       int read_only,
                                                       int keep_cache_in_memory,
                                                       int flags)
{
    freeimg_multibitmap *mb;
    static const wchar_t wmode[3] = { (wchar_t)'r', (wchar_t)'b', (wchar_t)0 };
    (void)keep_cache_in_memory;

    if (filename == NULL || filename[0] == (wchar_t)0) {
        return NULL;
    }
    mb = fi_mp_alloc_container(fif, read_only, flags);
    if (mb == NULL) {
        return NULL;
    }
    mb->filename_w = fi_wcsdup(filename);
    freeimg_set_default_io(&mb->io);

    if (!create_new) {
        mb->owned_fp = freeimg_open_file_w(filename, wmode);
        if (mb->owned_fp == NULL) {
            freeimg_close_multibitmap(mb, 0);
            return NULL;
        }
        mb->owns_file = 1;
        mb->handle    = (freeimg_handle)mb->owned_fp;
        if (!fi_mp_populate_source_pages(mb)) {
            freeimg_close_multibitmap(mb, 0);
            return NULL;
        }
    } else {
        mb->changed = 1;
    }
    return mb;
}

int EXPORT freeimg_get_page_count(const freeimg_multibitmap *bitmap)
{
    return (bitmap != NULL) ? (int)bitmap->pages.size : 0;
}

void EXPORT freeimg_append_page(freeimg_multibitmap *bitmap, freeimg_bitmap *data)
{
    fi_mp_page *p;
    if (bitmap == NULL || bitmap->read_only || data == NULL) {
        return;
    }
    p = fi_mp_alloc_page(bitmap);
    if (p == NULL) {
        return;
    }
    p->dib = freeimg_clone(data);
    if (p->dib == NULL) {
        fi_mpool_free(bitmap->page_pool, p);
        return;
    }
    p->changed = 1;
    fi_dlist_push_back_node(&bitmap->pages, &p->link);
    bitmap->changed = 1;
}

void EXPORT freeimg_insert_page(freeimg_multibitmap *bitmap, int page, freeimg_bitmap *data)
{
    fi_mp_page *p;
    fi_mp_page *anchor;
    if (bitmap == NULL || bitmap->read_only || data == NULL) {
        return;
    }
    if (page <= 0 || bitmap->pages.size == 0) {
        p = fi_mp_alloc_page(bitmap);
        if (p == NULL) {
            return;
        }
        p->dib = freeimg_clone(data);
        if (p->dib == NULL) {
            fi_mpool_free(bitmap->page_pool, p);
            return;
        }
        p->changed = 1;
        fi_dlist_push_front_node(&bitmap->pages, &p->link);
        bitmap->changed = 1;
        return;
    }
    if ((size_t)page >= bitmap->pages.size) {
        freeimg_append_page(bitmap, data);
        return;
    }
    anchor = fi_mp_node_at(bitmap, page);
    p = fi_mp_alloc_page(bitmap);
    if (anchor == NULL || p == NULL) {
        fi_mpool_free(bitmap->page_pool, p);
        return;
    }
    p->dib = freeimg_clone(data);
    if (p->dib == NULL) {
        fi_mpool_free(bitmap->page_pool, p);
        return;
    }
    p->changed = 1;
    p->link.next = &anchor->link;
    p->link.prev = anchor->link.prev;
    if (anchor->link.prev != NULL) {
        anchor->link.prev->next = &p->link;
    } else {
        bitmap->pages.head = &p->link;
    }
    anchor->link.prev = &p->link;
    bitmap->pages.size++;
    bitmap->changed = 1;
}

void EXPORT freeimg_delete_page(freeimg_multibitmap *bitmap, int page)
{
    fi_mp_page *p;
    if (bitmap == NULL || bitmap->read_only) {
        return;
    }
    p = fi_mp_node_at(bitmap, page);
    if (p == NULL || p->locked) {
        return;
    }
    fi_dlist_unlink_node(&bitmap->pages, &p->link);
    if (p->dib != NULL) {
        freeimg_unload(p->dib);
    }
    fi_mpool_free(bitmap->page_pool, p);
    bitmap->changed = 1;
}

freeimg_bitmap EXPORT *freeimg_lock_page(freeimg_multibitmap *bitmap, int page)
{
    fi_mp_page *p;
    const freeimg_plugin *plg;

    if (bitmap == NULL) {
        return NULL;
    }
    p = fi_mp_node_at(bitmap, page);
    if (p == NULL || p->locked) {
        return NULL;
    }
    if (p->dib == NULL && p->src_page >= 0 && bitmap->handle != NULL) {
        plg = fi_plugin_get(bitmap->fif);
        if (plg == NULL || plg->load_proc == NULL) {
            return NULL;
        }
        p->dib = plg->load_proc(&bitmap->io, bitmap->handle, p->src_page,
                                bitmap->load_flags, bitmap->plugin_data);
        if (p->dib == NULL) {
            return NULL;
        }
    }
    p->locked = 1;
    return p->dib;
}

void EXPORT freeimg_unlock_page(freeimg_multibitmap *bitmap, freeimg_bitmap *data, int changed)
{
    fi_dlist_node *n;
    if (bitmap == NULL || data == NULL) {
        return;
    }
    for (n = bitmap->pages.head; n != NULL; n = n->next) {
        fi_mp_page *p = (fi_mp_page *)n;
        if (p->dib == data && p->locked) {
            p->locked = 0;
            if (changed && !bitmap->read_only) {
                p->changed      = 1;
                bitmap->changed = 1;
            }
            return;
        }
    }
}

int EXPORT freeimg_move_page(freeimg_multibitmap *bitmap, int target, int source)
{
    fi_mp_page *src;
    fi_mp_page *dst;
    if (bitmap == NULL || bitmap->read_only || target == source) {
        return 0;
    }
    if (target < 0 || source < 0 ||
        (size_t)target >= bitmap->pages.size ||
        (size_t)source >= bitmap->pages.size) {
        return 0;
    }
    src = fi_mp_node_at(bitmap, source);
    if (src == NULL) {
        return 0;
    }
    fi_dlist_unlink_node(&bitmap->pages, &src->link);
    if (target == 0) {
        fi_dlist_push_front_node(&bitmap->pages, &src->link);
    } else if ((size_t)target >= bitmap->pages.size) {
        fi_dlist_push_back_node(&bitmap->pages, &src->link);
    } else {
        dst = fi_mp_node_at(bitmap, target);
        src->link.next = &dst->link;
        src->link.prev = dst->link.prev;
        if (dst->link.prev != NULL) {
            dst->link.prev->next = &src->link;
        } else {
            bitmap->pages.head = &src->link;
        }
        dst->link.prev = &src->link;
        bitmap->pages.size++;
    }
    bitmap->changed = 1;
    return 1;
}

int EXPORT freeimg_get_locked_page_numbers(const freeimg_multibitmap *bitmap, int *pages, int *count)
{
    fi_dlist_node *n;
    int idx = 0;
    int locked = 0;

    if (bitmap == NULL || count == NULL) {
        return 0;
    }
    for (n = bitmap->pages.head; n != NULL; n = n->next, idx++) {
        const fi_mp_page *p = (const fi_mp_page *)n;
        if (p->locked) {
            if (pages != NULL) {
                pages[locked] = idx;
            }
            locked++;
        }
    }
    *count = locked;
    return 1;
}

static int fi_mp_materialize_all(freeimg_multibitmap *mb)
{
    fi_dlist_node *n;
    const freeimg_plugin *plg = fi_plugin_get(mb->fif);
    if (plg == NULL || plg->load_proc == NULL) {
        return 1;
    }
    for (n = mb->pages.head; n != NULL; n = n->next) {
        fi_mp_page *p = (fi_mp_page *)n;
        if (p->dib == NULL && p->src_page >= 0 && mb->handle != NULL) {
            p->dib = plg->load_proc(&mb->io, mb->handle, p->src_page,
                                    mb->load_flags, mb->plugin_data);
            if (p->dib == NULL) {
                return 0;
            }
        }
    }
    return 1;
}

int EXPORT freeimg_save_multibitmap_to_handle(freeimg_format fif,
                                              freeimg_multibitmap *bitmap,
                                              const freeimg_io *io,
                                              freeimg_handle handle,
                                              int flags)
{
    const freeimg_plugin *plg;
    void *wdata = NULL;
    fi_dlist_node *n;
    int page_idx = 0;
    int ok = 1;

    if (bitmap == NULL || io == NULL || handle == NULL) {
        return 0;
    }
    plg = fi_plugin_get(fif);
    if (plg == NULL || plg->save_proc == NULL) {
        return 0;
    }
    if (!fi_mp_materialize_all(bitmap)) {
        return 0;
    }

    if (plg->open_proc != NULL) {
        wdata = plg->open_proc(io, handle, 0);
    }
    for (n = bitmap->pages.head; n != NULL; n = n->next, page_idx++) {
        fi_mp_page *p = (fi_mp_page *)n;
        if (p->dib != NULL) {
            if (!plg->save_proc(io, p->dib, handle, page_idx, flags, wdata)) {
                ok = 0;
                break;
            }
        }
    }
    if (plg->close_proc != NULL) {
        plg->close_proc(io, handle, wdata);
    }
    return ok;
}

int EXPORT freeimg_save_multibitmap_to_fp(freeimg_format fif,
                                          freeimg_multibitmap *bitmap,
                                          FILE *fp,
                                          int flags)
{
    freeimg_io io;
    if (fp == NULL) {
        return 0;
    }
    freeimg_set_default_io(&io);
    return freeimg_save_multibitmap_to_handle(fif, bitmap, &io, (freeimg_handle)fp, flags);
}

int EXPORT freeimg_save_multibitmap_to_memory(freeimg_format fif,
                                              freeimg_multibitmap *bitmap,
                                              freeimg_memory *stream,
                                              int flags)
{
    freeimg_io io;
    if (stream == NULL) {
        return 0;
    }
    freeimg_set_memory_io(&io);
    return freeimg_save_multibitmap_to_handle(fif, bitmap, &io, (freeimg_handle)stream, flags);
}

int EXPORT freeimg_close_multibitmap(freeimg_multibitmap *bitmap, int flags)
{
    const freeimg_plugin *plg;
    int ok = 1;
    fi_dlist_node *n;

    if (bitmap == NULL) {
        return 0;
    }

    plg = fi_plugin_get(bitmap->fif);

    if (bitmap->changed && !bitmap->read_only &&
        (bitmap->filename != NULL || bitmap->filename_w != NULL)) {
        FILE *out_fp = NULL;
        /* Materialize any untouched source pages before closing the read handle */
        if (fi_mp_materialize_all(bitmap)) {
            if (plg != NULL && plg->close_proc != NULL && bitmap->plugin_data != NULL) {
                plg->close_proc(&bitmap->io, bitmap->handle, bitmap->plugin_data);
                bitmap->plugin_data = NULL;
            }
            if (bitmap->owns_file && bitmap->owned_fp != NULL) {
                freeimg_close_file(bitmap->owned_fp);
                bitmap->owned_fp  = NULL;
                bitmap->owns_file = 0;
                bitmap->handle    = NULL;
            }

            if (bitmap->filename_w != NULL) {
                static const wchar_t wmode_rw[4] = { (wchar_t)'w', (wchar_t)'+', (wchar_t)'b', (wchar_t)0 };
                out_fp = freeimg_open_file_w(bitmap->filename_w, wmode_rw);
            } else {
                out_fp = freeimg_open_file(bitmap->filename, "w+b");
            }
            if (out_fp != NULL) {
                ok = freeimg_save_multibitmap_to_fp(bitmap->fif, bitmap, out_fp, flags);
                freeimg_close_file(out_fp);
            } else {
                ok = 0;
            }
        } else {
            ok = 0;
        }
    }

    if (plg != NULL && plg->close_proc != NULL && bitmap->plugin_data != NULL) {
        plg->close_proc(&bitmap->io, bitmap->handle, bitmap->plugin_data);
        bitmap->plugin_data = NULL;
    }
    if (bitmap->owns_file && bitmap->owned_fp != NULL) {
        freeimg_close_file(bitmap->owned_fp);
        bitmap->owned_fp = NULL;
    }

    for (n = bitmap->pages.head; n != NULL; n = n->next) {
        fi_mp_page *p = (fi_mp_page *)n;
        if (p->dib != NULL) {
            freeimg_unload(p->dib);
            p->dib = NULL;
        }
    }
    fi_mpool_kill(bitmap->page_pool);
    g_freeimg_alloc.free_fn(bitmap->filename);
    g_freeimg_alloc.free_fn(bitmap->filename_w);
    g_freeimg_alloc.free_fn(bitmap);
    return ok;
}
