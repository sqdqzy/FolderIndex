/* tree.c : node model, lazy expansion, row flattening, collapse limit, export */
#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>

#define REVEAL_INF (1 << 30)

static BOOL is_hidden_attrib(DWORD a) {
    return (a & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0;
}

Node *node_new(const wchar_t *name, BOOL isDir, uint64_t size, uint64_t mtime, DWORD attrib) {
    Node *n = xcalloc(1, sizeof(Node));
    n->name = xwcsdup(name);
    n->isDir = isDir;
    n->size = size;
    n->mtime = mtime;
    n->attrib = attrib;
    n->isLink = (attrib & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    n->loadState = LS_UNLOADED;
    return n;
}

void node_free_tree(Node *n) {
    int i;
    if (!n) return;
    for (i = 0; i < n->count; i++) node_free_tree(n->child[i]);
    free(n->child);
    free(n->name);
    free(n);
}

wchar_t *node_full_path(const Node *n) {
    const Node *p;
    int depth = 0, i;
    size_t len = 0;
    wchar_t *out, *w;

    for (p = n; p->parent; p = p->parent) depth++;
    {
        const Node **chain = xmalloc((size_t)(depth + 1) * sizeof(Node *));
        i = depth;
        for (p = n;; p = p->parent) {
            chain[i--] = p;
            if (!p->parent) break;
        }
        for (i = 0; i <= depth; i++) len += wcslen(chain[i]->name) + 1;
        out = xmalloc((len + 2) * sizeof(wchar_t));
        w = out;
        *w = 0;
        for (i = 0; i <= depth; i++) {
            const wchar_t *nm = chain[i]->name;
            size_t l = wcslen(nm);
            if (i > 0 && w > out && w[-1] != L'\\') *w++ = L'\\';
            memcpy(w, nm, l * sizeof(wchar_t));
            w += l;
        }
        *w = 0;
        free(chain);
    }
    return out;
}

int node_count_eligible(App *a, const Node *d) {
    int i, n = 0;
    if (a->opt.showHidden) return d->count;
    for (i = 0; i < d->count; i++) {
        if (!is_hidden_attrib(d->child[i]->attrib)) n++;
    }
    return n;
}

int target_visible(App *a, const Node *d, int total) {
    if (total <= 0) return 0;
    if (a->opt.showAll || d->forceAll) return total;
    if (total > a->opt.threshold) {
        int k = a->opt.showFirst;
        if (k < 1) k = 1;
        return k < total ? k : total;
    }
    return total;
}

/* ---------------------------------------------------------------- sorting */

static const Options *g_sortOpt;

static int cmp_nodes_opt(const void *pa, const void *pb) {
    const Node *x = *(Node * const *)pa, *y = *(Node * const *)pb;
    const Options *o = g_sortOpt;
    int r = 0;
    if (o->foldersFirst && x->isDir != y->isDir) return x->isDir ? -1 : 1;
    switch (o->sortKey) {
        case SORT_SIZE:
            r = (x->size < y->size) ? -1 : (x->size > y->size) ? 1 : 0;
            break;
        case SORT_TIME:
            r = (x->mtime < y->mtime) ? -1 : (x->mtime > y->mtime) ? 1 : 0;
            break;
        case SORT_TYPE:
            if (x->isDir != y->isDir) r = x->isDir ? -1 : 1;
            else if (!x->isDir) r = nat_cmp(ext_of(x->name), ext_of(y->name));
            break;
        default:
            r = nat_cmp(x->name, y->name);
            break;
    }
    if (!o->sortAsc) r = -r;
    if (r == 0 && o->sortKey != SORT_NAME) r = nat_cmp(x->name, y->name);
    if (r == 0) r = nat_cmp(x->name, y->name);
    return r;
}

void app_sort_dir(App *a, Node *dir) {
    if (!dir || dir->count < 2) return;
    g_sortOpt = &a->opt;
    qsort(dir->child, (size_t)dir->count, sizeof(Node *), cmp_nodes_opt);
}

void app_apply_sort_all(App *a) {
    Node **stack = NULL;
    int sp = 0, cap = 0;
    if (!a->root) return;
    stack = xmalloc(64 * sizeof(Node *));
    cap = 64;
    stack[sp++] = a->root;
    while (sp > 0) {
        Node *d = stack[--sp];
        int i;
        if (d->loadState == LS_LOADED || d->loadState == LS_ERROR) app_sort_dir(a, d);
        for (i = 0; i < d->count; i++) {
            Node *c = d->child[i];
            if (c->isDir) {
                if (sp == cap) { cap *= 2; stack = xrealloc(stack, (size_t)cap * sizeof(Node *)); }
                stack[sp++] = c;
            }
        }
    }
    free(stack);
}

void app_sort_click(App *a, int key) {
    if (a->opt.sortKey == key) a->opt.sortAsc = !a->opt.sortAsc;
    else {
        a->opt.sortKey = key;
        a->opt.sortAsc = sort_default_asc(key) != 0;
    }
    app_apply_sort_all(a);
    if (a->searchActive) search_sort_hits(a);
    app_rebuild_rows(a);
    ui_invalidate(a);
}

void app_toggle_folders_first(App *a) {
    a->opt.foldersFirst = !a->opt.foldersFirst;
    app_apply_sort_all(a);
    if (a->searchActive) search_sort_hits(a);
    app_rebuild_rows(a);
    ui_invalidate(a);
}

/* ------------------------------------------------------------- lifecycle */

void app_clear_tree(App *a) {
    ui_rename_cancel(a);
    node_free_tree(a->root);
    a->root = NULL;
    free(a->rootPath);
    a->rootPath = NULL;
    a->rowCount = 0;
    a->sel = NULL;
    a->hoverRow = -1;
    a->scrollRow = 0;
    a->rootMs = 0;
    a->rootMsValid = FALSE;
    a->pendValid = FALSE;
    a->pendRename = FALSE;
    a->pendDir = NULL;
}

void app_start_load(App *a, const wchar_t *path) {
    if (a->searchActive) search_clear(a);
    app_clear_tree(a);
    a->gen++;
    a->rootPath = xwcsdup(path);
    a->root = node_new(path, TRUE, 0, 0, FILE_ATTRIBUTE_DIRECTORY);
    a->root->expanded = TRUE;
    a->root->loadState = LS_LOADING;
    a->root->depth = 0;
    a->sel = a->root;
    a->scrollRow = 0;
    a->hoverRow = -1;
    a->notice[0] = 0;
    a->noticeErr = FALSE;
    ui_set_path_text(a, path);
    {
        wchar_t title[600];
        wfmt(title, 600, L"%ls - %ls", APP_TITLE, path);
        SetWindowTextW(a->hwnd, title);
    }
    app_rebuild_rows(a);
    scan_enqueue(a, a->root);
    ui_invalidate(a);
}

void app_load_path(App *a, const wchar_t *input) {
    wchar_t norm[4096];
    if (!input || !path_normalize(input, norm, 4096)) {
        app_notice(a, TRUE, L"无法打开：路径不存在或不是文件夹");
        ui_set_path_text(a, a->rootPath ? a->rootPath : L"");
        return;
    }
    if (a->rootPath && wcscmp(norm, a->rootPath) == 0 && a->root && a->root->loadState != LS_ERROR) {
        app_refresh(a);
        return;
    }
    app_start_load(a, norm);
}

void app_refresh(App *a) {
    if (!a->rootPath) return;
    {
        wchar_t tmp[4096];
        wcscpy(tmp, a->rootPath);
        app_start_load(a, tmp);
    }
}

/* ------------------------------------------------------------- attaching */

static BOOL attach_result(App *a, Node *dir, ScanResult *res, BOOL sync) {
    int i, total, want;
    BOOL needTimer;

    for (i = 0; i < dir->count; i++) node_free_tree(dir->child[i]);
    free(dir->child);
    dir->child = res->items;
    dir->count = res->count;
    dir->cap = res->count;
    for (i = 0; i < dir->count; i++) {
        dir->child[i]->parent = dir;
        dir->child[i]->depth = dir->depth + 1;
    }
    app_sort_dir(a, dir);
    res->items = NULL;
    res->count = 0;

    dir->loadErr = res->err;
    dir->loadState = res->err ? LS_ERROR : LS_LOADED;

    if (dir == a->root) {
        a->rootMs = res->ms;
        a->rootMsValid = TRUE;
        if (res->err)
            app_notice(a, TRUE, L"无法读取文件夹：%ls", res->err == ERROR_ACCESS_DENIED ? L"拒绝访问" : L"读取失败");
    }

    total = node_count_eligible(a, dir);
    want = target_visible(a, dir, total);
    if (sync) dir->revealed = want;
    else dir->revealed = want <= REVEAL_BATCH ? want : REVEAL_BATCH;
    needTimer = want > dir->revealed;
    return needTimer;
}

BOOL node_ptr_in_tree(Node *root, const Node *target) {
    Node **stack, *d;
    int sp = 0, cap = 64, i;
    if (!root || !target) return FALSE;
    if (root == target) return TRUE;
    stack = xmalloc((size_t)cap * sizeof(Node *));
    stack[sp++] = root;
    while (sp > 0) {
        d = stack[--sp];
        for (i = 0; i < d->count; i++) {
            Node *c = d->child[i];
            if (c == target) { free(stack); return TRUE; }
            if (c->isDir) {
                if (sp == cap) { cap *= 2; stack = xrealloc(stack, (size_t)cap * sizeof(Node *)); }
                stack[sp++] = c;
            }
        }
    }
    free(stack);
    return FALSE;
}

void app_on_scan_done(App *a, uint32_t gen, ScanResult *res) {
    BOOL needTimer;
    if (!res) return;
    if (gen != a->gen || !res->dir || !node_ptr_in_tree(a->root, res->dir)) {
        scan_result_free(res);
        return;
    }
    if (res->path) {
        wchar_t *cur = node_full_path(res->dir);
        BOOL same = (wcscmp(cur, res->path) == 0);
        free(cur);
        if (!same) {
            scan_result_free(res);
            return;
        }
    }
    needTimer = attach_result(a, res->dir, res, FALSE);
    scan_result_free(res);
    app_rebuild_rows(a);
    if (needTimer) ui_ensure_timer(a);
    ui_invalidate(a);
    app_apply_pending(a);
}

void app_attach_sync(App *a, Node *dir, ScanResult *res) {
    attach_result(a, dir, res, TRUE);
    scan_result_free(res);
}

/* ------------------------------------------------------------- flattening */

static void push_row(App *a, Node *node, int depth, int kind, int hidden) {
    Row *r;
    if (a->rowCount == a->rowCap) {
        a->rowCap = a->rowCap ? a->rowCap * 2 : 256;
        a->rows = xrealloc(a->rows, (size_t)a->rowCap * sizeof(Row));
    }
    r = &a->rows[a->rowCount++];
    r->node = node;
    r->depth = depth;
    r->kind = kind;
    r->hidden = hidden;
}

static void flat_children(App *a, Node *d, int depth) {
    int total, want, reveal, shown, i;

    if (d->loadState == LS_LOADING) { push_row(a, d, depth, ROW_LOADING, 0); return; }
    if (d->loadState == LS_ERROR)   { push_row(a, d, depth, ROW_ERROR, 0); return; }

    total = node_count_eligible(a, d);
    if (total == 0) { push_row(a, d, depth, ROW_EMPTY, 0); return; }

    want = target_visible(a, d, total);
    reveal = d->revealed;
    if (reveal > want) reveal = want;
    if (reveal < 0) reveal = 0;

    shown = 0;
    for (i = 0; i < d->count && shown < reveal; i++) {
        Node *c = d->child[i];
        if (!a->opt.showHidden && is_hidden_attrib(c->attrib)) continue;
        push_row(a, c, depth, ROW_NODE, 0);
        shown++;
        if (c->isDir && c->expanded) flat_children(a, c, depth + 1);
    }
    if (shown < total) push_row(a, d, depth, ROW_MORE, total - shown);
}

int app_row_of_node(App *a, const Node *n) {
    int i;
    if (!n) return -1;
    for (i = 0; i < a->rowCount; i++) {
        if (a->rows[i].kind == ROW_NODE && a->rows[i].node == n) return i;
    }
    return -1;
}

int app_selected_row(App *a) {
    if (a->searchActive) {
        int i;
        if (a->selHit < 0) return -1;
        for (i = 0; i < a->rowCount; i++) {
            if (a->rows[i].kind == ROW_HIT && a->rows[i].aux == a->selHit) return i;
        }
        return -1;
    }
    return app_row_of_node(a, a->sel);
}

void app_rebuild_rows(App *a) {
    a->rowCount = 0;
    if (a->searchActive) {
        int i;
        if (a->hitCount == 0) {
            push_row(a, a->root, 0, a->searchRunning ? ROW_LOADING : ROW_EMPTY, 0);
        } else {
            for (i = 0; i < a->hitCount; i++) {
                push_row(a, NULL, 0, ROW_HIT, 0);
                a->rows[a->rowCount - 1].aux = i;
            }
        }
        if (a->hitCount == 0) a->selHit = -1;
        else {
            if (a->selHit >= a->hitCount) a->selHit = a->hitCount - 1;
            if (a->selHit < 0) a->selHit = 0;
        }
        if (a->hoverRow >= a->rowCount) a->hoverRow = -1;
        {
            int visRows = (a->treeBottom - a->rowsTop) / ui_scale(a, ROW_H);
            int maxScroll;
            if (visRows < 1) visRows = 1;
            maxScroll = a->rowCount - visRows;
            if (maxScroll < 0) maxScroll = 0;
            if (a->scrollRow > maxScroll) a->scrollRow = maxScroll;
            if (a->scrollRow < 0) a->scrollRow = 0;
        }
        ui_update_scrollbar(a);
        return;
    }
    if (!a->root) {
        a->scrollRow = 0;
        ui_update_scrollbar(a);
        return;
    }
    push_row(a, a->root, 0, ROW_NODE, 0);
    if (a->root->expanded) flat_children(a, a->root, 1);

    if (!a->sel) a->sel = a->root;
    if (app_row_of_node(a, a->sel) < 0) {
        Node *p = a->sel->parent;
        while (p && app_row_of_node(a, p) < 0) p = p->parent;
        a->sel = p ? p : a->root;
    }
    if (a->hoverRow >= a->rowCount) a->hoverRow = -1;

    {
        int visRows = (a->treeBottom - a->rowsTop) / ui_scale(a, ROW_H);
        int maxScroll;
        if (visRows < 1) visRows = 1;
        maxScroll = a->rowCount - visRows;
        if (maxScroll < 0) maxScroll = 0;
        if (a->scrollRow > maxScroll) a->scrollRow = maxScroll;
        if (a->scrollRow < 0) a->scrollRow = 0;
    }
    app_compute_stats(a, &a->stDirs, &a->stFiles, &a->stLoading);
    ui_update_scrollbar(a);
}

void app_ensure_visible(App *a, int row) {
    int visRows = (a->treeBottom - a->rowsTop) / ui_scale(a, ROW_H);
    int maxScroll;
    if (visRows < 1) visRows = 1;
    if (row < 0) return;
    if (row < a->scrollRow) a->scrollRow = row;
    if (row >= a->scrollRow + visRows) a->scrollRow = row - visRows + 1;
    maxScroll = a->rowCount - visRows;
    if (maxScroll < 0) maxScroll = 0;
    if (a->scrollRow > maxScroll) a->scrollRow = maxScroll;
    if (a->scrollRow < 0) a->scrollRow = 0;
    ui_update_scrollbar(a);
}

void app_move_sel(App *a, int delta) {
    int cur, i, kind = a->searchActive ? ROW_HIT : ROW_NODE;
    if (a->rowCount == 0) return;
    cur = app_selected_row(a);
    if (cur < 0) cur = delta >= 0 ? -1 : a->rowCount;
    i = cur + delta;
    if (i < 0) i = 0;
    if (i >= a->rowCount) i = a->rowCount - 1;
    while (i >= 0 && i < a->rowCount && a->rows[i].kind != kind) {
        if (delta >= 0) i++; else i--;
    }
    if (i < 0 || i >= a->rowCount) return;
    if (a->searchActive) a->selHit = a->rows[i].aux;
    else a->sel = a->rows[i].node;
    app_ensure_visible(a, i);
    ui_invalidate(a);
}

/* --------------------------------------------------------------- reveal */

static void reveal_walk(App *a, Node *d, BOOL *more, BOOL *changed) {
    int total, want, i, shown, reveal;
    if (d->loadState != LS_LOADED || !d->expanded) return;
    total = node_count_eligible(a, d);
    want = target_visible(a, d, total);
    if (d->revealed < want) {
        d->revealed += REVEAL_STEP;
        if (d->revealed >= want) d->revealed = want;
        else *more = TRUE;
        *changed = TRUE;
    }
    reveal = d->revealed > want ? want : d->revealed;
    shown = 0;
    for (i = 0; i < d->count && shown < reveal; i++) {
        Node *c = d->child[i];
        if (!a->opt.showHidden && is_hidden_attrib(c->attrib)) continue;
        shown++;
        if (c->isDir && c->expanded) reveal_walk(a, c, more, changed);
    }
}

BOOL app_reveal_step(App *a) {
    BOOL more = FALSE, changed = FALSE;
    if (!a->root || a->searchActive) return FALSE;
    reveal_walk(a, a->root, &more, &changed);
    if (changed) {
        app_rebuild_rows(a);
        ui_invalidate(a);
    }
    return more;
}

static void reveal_all_walk(Node *d) {
    int i;
    if (!d->isDir) return;
    d->revealed = REVEAL_INF;
    for (i = 0; i < d->count; i++) {
        if (d->child[i]->isDir && d->child[i]->expanded) reveal_all_walk(d->child[i]);
    }
}

void app_reveal_all(App *a) {
    if (a->root) reveal_all_walk(a->root);
}

void app_options_changed(App *a) {
    app_reveal_all(a);
    app_rebuild_rows(a);
    ui_invalidate(a);
}

/* ------------------------------------------------------------- expansion */

void app_expand(App *a, Node *d, BOOL expand) {
    int row;
    if (!d || !d->isDir) return;
    if (expand) {
        if (!d->expanded) {
            d->expanded = TRUE;
            if (d->loadState == LS_UNLOADED) {
                d->loadState = LS_LOADING;
                d->revealed = 0;
                scan_enqueue(a, d);
            }
        }
    } else {
        d->expanded = FALSE;
    }
    app_rebuild_rows(a);
    row = app_selected_row(a);
    if (row >= 0) app_ensure_visible(a, row);
    ui_invalidate(a);
}

void app_toggle(App *a, Node *d) {
    if (!d || !d->isDir) return;
    app_expand(a, d, !d->expanded);
}

void app_show_all_for(App *a, Node *d) {
    if (!d || !d->isDir) return;
    d->forceAll = TRUE;
    d->revealed = REVEAL_INF;
    app_rebuild_rows(a);
    ui_invalidate(a);
}

/* ------------------------------------------------- reload / tree mutations */

void app_reload_dir(App *a, Node *dir) {
    if (!dir || !dir->isDir) return;
    if (dir->loadState == LS_UNLOADED) { app_expand(a, dir, TRUE); return; }
    if (dir->loadState == LS_LOADING) return;
    scan_enqueue(a, dir);   /* result replaces the children and rebuilds rows */
}

Node *app_find_dir_by_path(App *a, const wchar_t *full) {
    size_t rl;
    const wchar_t *p;
    Node *d;
    if (!a->rootPath || !a->root || !full) return NULL;
    rl = wcslen(a->rootPath);
    if (rl == 0 || _wcsnicmp(full, a->rootPath, rl) != 0) return NULL;
    p = full + rl;
    if (rl > 0 && a->rootPath[rl - 1] == L'\\') {
        /* drive root like C:\ : full continues right after the backslash */
    } else {
        if (*p == L'\\') p++;
        else if (*p != 0) return NULL;
    }
    d = a->root;
    while (*p) {
        const wchar_t *seg = p;
        size_t sl;
        Node *next = NULL;
        int i;
        while (*p && *p != L'\\') p++;
        sl = (size_t)(p - seg);
        if (*p == L'\\') p++;
        if (d->loadState != LS_LOADED) return NULL;
        for (i = 0; i < d->count; i++) {
            Node *c = d->child[i];
            if (c->isDir && wcslen(c->name) == sl && _wcsnicmp(c->name, seg, sl) == 0) { next = c; break; }
        }
        if (!next) return NULL;
        d = next;
    }
    return d;
}

void app_remove_node(App *a, Node *n) {
    Node *p;
    int i, idx = -1;
    if (!n || !(p = n->parent)) return;
    for (i = 0; i < p->count; i++) if (p->child[i] == n) { idx = i; break; }
    if (idx < 0) return;
    if (idx + 1 < p->count) memmove(&p->child[idx], &p->child[idx + 1], (size_t)(p->count - idx - 1) * sizeof(Node *));
    p->count--;
    if (a->sel == n || a->renameNode == n) a->sel = p;
    node_free_tree(n);
    app_rebuild_rows(a);
    {
        int r = app_selected_row(a);
        if (r >= 0) app_ensure_visible(a, r);
    }
    ui_invalidate(a);
}

void app_rename_node(App *a, Node *n, const wchar_t *newName) {
    if (!n || !newName || !*newName) return;
    free(n->name);
    n->name = xwcsdup(newName);
    if (n->parent) app_sort_dir(a, n->parent);
    app_rebuild_rows(a);
    {
        int r = app_selected_row(a);
        if (r >= 0) app_ensure_visible(a, r);
    }
    ui_invalidate(a);
}

void app_apply_pending(App *a) {
    Node *d, *found = NULL;
    int i;
    BOOL wantRename;
    if (!a->pendValid || !a->pendDir) return;
    d = a->pendDir;
    if (d->loadState == LS_LOADED) {
        for (i = 0; i < d->count; i++) {
            if (!wcscmp(d->child[i]->name, a->pendName)) { found = d->child[i]; break; }
        }
        a->pendValid = FALSE;
        a->pendDir = NULL;
        wantRename = a->pendRename;
        a->pendRename = FALSE;
        if (found && !a->searchActive) {
            a->sel = found;
            if (d->expanded) {
                int r = app_selected_row(a);
                if (r >= 0) app_ensure_visible(a, r);
            }
            ui_invalidate(a);
            if (wantRename) ui_rename_begin(a);
        }
    } else if (d->loadState == LS_ERROR || d->loadState == LS_UNLOADED) {
        a->pendValid = FALSE;
        a->pendRename = FALSE;
        a->pendDir = NULL;
    }
}

void app_compute_stats(App *a, int *dirs, int *files, int *loading) {
    *dirs = 0; *files = 0; *loading = 0;
    if (!a->root) return;
    {
        /* iterative DFS to stay safe on very deep trees */
        Node **stack = NULL;
        int sp = 0, cap = 0;
        Node *d = a->root;
        for (;;) {
            if (d->loadState == LS_LOADING) {
                (*loading)++;
            } else if (d->loadState == LS_LOADED) {
                int i;
                for (i = 0; i < d->count; i++) {
                    Node *c = d->child[i];
                    if (!a->opt.showHidden && is_hidden_attrib(c->attrib)) continue;
                    if (c->isDir) {
                        (*dirs)++;
                        if (sp == cap) { cap = cap ? cap * 2 : 64; stack = xrealloc(stack, (size_t)cap * sizeof(Node *)); }
                        stack[sp++] = c;
                    } else {
                        (*files)++;
                    }
                }
            }
            if (sp == 0) break;
            d = stack[--sp];
        }
        free(stack);
    }
}

/* ---------------------------------------------------------------- export */

typedef struct { wchar_t *buf; size_t len, cap; } WBuf;

static void wb_addn(WBuf *b, const wchar_t *s, size_t n) {
    if (b->len + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap : 4096;
        while (nc < b->len + n + 1) nc *= 2;
        b->buf = xrealloc(b->buf, nc * sizeof(wchar_t));
        b->cap = nc;
    }
    memcpy(b->buf + b->len, s, n * sizeof(wchar_t));
    b->len += n;
    b->buf[b->len] = 0;
}

static void wb_add(WBuf *b, const wchar_t *s) { wb_addn(b, s, wcslen(s)); }

static void wb_addf(WBuf *b, const wchar_t *fmt, ...) {
    wchar_t tmp[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(tmp, 1023, fmt, ap);
    tmp[1023] = 0;
    va_end(ap);
    wb_add(b, tmp);
}

static void export_info(App *a, WBuf *b, const Node *n) {
    wchar_t parts[4][80], buf[80];
    int k = 0, i;
    if (a->opt.showSize && !n->isDir) { fmt_size(n->size, buf, 80); wcscpy(parts[k++], buf); }
    if (a->opt.showTime) { fmt_time(n->mtime, buf, 80); if (buf[0]) wcscpy(parts[k++], buf); }
    if (a->opt.showType) { type_text(n, buf, 80); wcscpy(parts[k++], buf); }
    if (!k) return;
    wb_add(b, L"  (");
    for (i = 0; i < k; i++) {
        if (i) wb_add(b, L", ");
        wb_add(b, parts[i]);
    }
    wb_add(b, L")");
}

static void export_children(App *a, WBuf *b, Node *d, const wchar_t *prefix) {
    int total, want, reveal, i, nlist = 0, cap;
    Node **list = NULL;
    size_t plen = wcslen(prefix);

    if (d->loadState == LS_LOADING) { wb_add(b, prefix); wb_add(b, L"└─ 正在读取…\r\n"); return; }
    if (d->loadState == LS_ERROR)   { wb_add(b, prefix); wb_add(b, L"└─ 无法访问\r\n"); return; }
    total = node_count_eligible(a, d);
    if (total == 0) { wb_add(b, prefix); wb_add(b, L"└─ （空文件夹）\r\n"); return; }

    want = target_visible(a, d, total);
    reveal = d->revealed > want ? want : d->revealed;
    if (reveal < 0) reveal = 0;
    cap = reveal > 0 ? reveal : 1;
    list = xmalloc((size_t)cap * sizeof(Node *));
    for (i = 0; i < d->count && nlist < reveal; i++) {
        Node *c = d->child[i];
        if (!a->opt.showHidden && is_hidden_attrib(c->attrib)) continue;
        list[nlist++] = c;
    }
    for (i = 0; i < nlist; i++) {
        Node *c = list[i];
        BOOL last = (i == nlist - 1) && (nlist >= total);
        wchar_t *line = xmalloc((plen + 8) * sizeof(wchar_t));
        wcscpy(line, prefix);
        wcscat(line, last ? L"└─ " : L"├─ ");
        wb_add(b, line);
        wb_add(b, c->name);
        if (c->isDir) wb_add(b, L"/");
        export_info(a, b, c);
        wb_add(b, L"\r\n");
        free(line);
        if (c->isDir && c->expanded) {
            wchar_t *cp = xmalloc((plen + 8) * sizeof(wchar_t));
            wcscpy(cp, prefix);
            wcscat(cp, last ? L"   " : L"│  ");
            export_children(a, b, c, cp);
            free(cp);
        }
    }
    if (nlist < total) {
        wb_add(b, prefix);
        wb_add(b, L"└─ ");
        wb_addf(b, L"… 还有 %d 项未显示\r\n", total - nlist);
    }
    free(list);
}

BOOL app_export_text(App *a, const wchar_t *file) {
    WBuf b = {0};
    int u8len;
    char *u8;
    FILE *f;
    BOOL ok = FALSE;
    size_t rl;

    if (!a->root) return FALSE;
    wb_add(&b, a->root->name);
    rl = wcslen(a->root->name);
    if (rl && a->root->name[rl - 1] != L'\\') wb_add(&b, L"\\");
    wb_add(&b, L"\r\n");
    if (a->root->expanded) export_children(a, &b, a->root, L"");

    u8len = WideCharToMultiByte(CP_UTF8, 0, b.buf ? b.buf : L"", (int)b.len, NULL, 0, NULL, NULL);
    u8 = xmalloc((size_t)u8len + 3);
    u8[0] = (char)0xEF; u8[1] = (char)0xBB; u8[2] = (char)0xBF;
    WideCharToMultiByte(CP_UTF8, 0, b.buf ? b.buf : L"", (int)b.len, u8 + 3, u8len, NULL, NULL);
    f = _wfopen(file, L"wb");
    if (f) {
        ok = fwrite(u8, 1, (size_t)u8len + 3, f) == (size_t)u8len + 3;
        fclose(f);
    }
    free(u8);
    free(b.buf);
    return ok;
}
