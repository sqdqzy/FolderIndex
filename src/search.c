/* search.c : background recursive name search with streaming results */
#include "app.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    wchar_t *name;
    uint64_t size, mtime;
    DWORD attrib;
    BOOL isDir, isLink;
} SEntry;

typedef struct {
    wchar_t *root;
    wchar_t *query;
    BOOL showHidden;
    uint32_t gen;
    HWND hwnd;
    App *app;             /* for cancellation through a->searchGen; NULL in sync mode */
    BOOL post;
    size_t rootLen;
    BOOL wildcard;
    SearchHit *buf;
    int bufN;
    double lastPost;
    int hitCount;
    int dirs, scanned;
    double t0, ms;
    BOOL truncated, cancelled;
    /* sync results */
    SearchHit *syncHits;
    int syncN, syncCap;
} SRun;

static int cmp_entry(const void *pa, const void *pb) {
    const SEntry *x = (const SEntry *)pa, *y = (const SEntry *)pb;
    return nat_cmp(x->name, y->name);
}

static BOOL run_cancelled(SRun *r) {
    if (!r->post || !r->app) return FALSE;
    return InterlockedCompareExchange((volatile LONG *)&r->app->searchGen, 0, 0) != (LONG)r->gen;
}

static BOOL name_matches(SRun *r, const wchar_t *name) {
    if (r->wildcard) return wcswild(name, r->query);
    return wcsistr(name, r->query, NULL);
}

static wchar_t *join_path(const wchar_t *dir, const wchar_t *name) {
    size_t dl = wcslen(dir), nl = wcslen(name);
    BOOL sep = (dl > 0 && dir[dl - 1] != L'\\');
    wchar_t *out = xmalloc((dl + (sep ? 1 : 0) + nl + 1) * sizeof(wchar_t));
    memcpy(out, dir, dl * sizeof(wchar_t));
    if (sep) out[dl] = L'\\';
    memcpy(out + dl + (sep ? 1 : 0), name, (nl + 1) * sizeof(wchar_t));
    return out;
}

static void flush_batch(SRun *r) {
    SearchBatch *b;
    if (!r->post || r->bufN == 0) return;
    b = xcalloc(1, sizeof(SearchBatch));
    b->hits = xmalloc((size_t)r->bufN * sizeof(SearchHit));
    memcpy(b->hits, r->buf, (size_t)r->bufN * sizeof(SearchHit));
    b->count = r->bufN;
    b->gen = r->gen;
    r->bufN = 0;
    r->lastPost = now_ms();
    if (!PostMessageW(r->hwnd, WM_APP_SEARCH_BATCH, 0, (LPARAM)b)) {
        int i;
        for (i = 0; i < b->count; i++) free(b->hits[i].full);
        free(b->hits);
        free(b);
    }
}

static void emit_hit(SRun *r, SearchHit h) {
    if (r->hitCount >= SEARCH_MAX_HITS) {
        r->truncated = TRUE;
        free(h.full);
        return;
    }
    r->hitCount++;
    if (r->hitCount >= SEARCH_MAX_HITS) r->truncated = TRUE;
    if (!r->post) {
        if (r->syncN == r->syncCap) {
            r->syncCap = r->syncCap ? r->syncCap * 2 : 64;
            r->syncHits = xrealloc(r->syncHits, (size_t)r->syncCap * sizeof(SearchHit));
        }
        r->syncHits[r->syncN++] = h;
        return;
    }
    r->buf[r->bufN++] = h;
    if (r->bufN >= 128 || now_ms() - r->lastPost > 45.0) flush_batch(r);
}

static SearchHit make_hit(SRun *r, const wchar_t *dirFull, const SEntry *e) {
    SearchHit h;
    size_t dl = wcslen(dirFull), nl = wcslen(e->name), pos = dl;
    wchar_t *full;
    const wchar_t *sl;

    memset(&h, 0, sizeof(h));
    full = xmalloc((dl + 1 + nl + 1) * sizeof(wchar_t));
    memcpy(full, dirFull, dl * sizeof(wchar_t));
    if (pos > 0 && full[pos - 1] != L'\\') full[pos++] = L'\\';
    memcpy(full + pos, e->name, (nl + 1) * sizeof(wchar_t));

    h.full = full;
    h.rel = full + r->rootLen;
    if (*h.rel == L'\\') h.rel++;
    sl = wcsrchr(full, L'\\');
    h.name = sl ? sl + 1 : full;
    h.size = e->size;
    h.mtime = e->mtime;
    h.attrib = e->attrib;
    h.isDir = e->isDir;
    h.isLink = e->isLink;
    return h;
}

static void walk_dir(SRun *r, const wchar_t *dirFull) {
    wchar_t *pat;
    HANDLE h;
    WIN32_FIND_DATAW fd;
    SEntry *ents = NULL;
    int n = 0, cap = 0, i;
    BOOL stop = FALSE;

    if (r->cancelled || r->truncated) return;
    if (run_cancelled(r)) { r->cancelled = TRUE; return; }

    r->dirs++;
    pat = scan_make_pattern(dirFull);
    h = FindFirstFileExW(pat, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    free(pat);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        if (fd.cFileName[0] == L'.' &&
            (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0)))
            continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 32;
            ents = xrealloc(ents, (size_t)cap * sizeof(SEntry));
        }
        ents[n].name = xwcsdup(fd.cFileName);
        ents[n].attrib = fd.dwFileAttributes;
        ents[n].isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        ents[n].isLink = (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
        ents[n].size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        ents[n].mtime = ((uint64_t)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
        n++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (n > 1) qsort(ents, (size_t)n, sizeof(SEntry), cmp_entry);

    for (i = 0; i < n && !stop; i++) {
        SEntry *e = &ents[i];
        BOOL hidden = (e->attrib & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0;
        r->scanned++;
        if (!r->showHidden && hidden) continue;
        if (name_matches(r, e->name)) {
            emit_hit(r, make_hit(r, dirFull, e));
            if (r->truncated) { stop = TRUE; break; }
        }
        if (e->isDir && !e->isLink) {
            wchar_t *child = join_path(dirFull, e->name);
            walk_dir(r, child);
            free(child);
            if (r->truncated || r->cancelled) stop = TRUE;
        }
        if ((i & 63) == 0 && run_cancelled(r)) { r->cancelled = TRUE; stop = TRUE; }
    }
    for (i = 0; i < n; i++) free(ents[i].name);
    free(ents);
}

static void run_search(SRun *r) {
    r->t0 = now_ms();
    r->wildcard = wcschr(r->query, L'*') != NULL || wcschr(r->query, L'?') != NULL;
    r->rootLen = wcslen(r->root);
    walk_dir(r, r->root);
    r->ms = now_ms() - r->t0;
}

static void post_done(SRun *r) {
    SearchBatch *b;
    flush_batch(r);
    b = xcalloc(1, sizeof(SearchBatch));
    b->done = TRUE;
    b->gen = r->gen;
    b->dirs = r->dirs;
    b->scanned = r->scanned;
    b->ms = r->ms;
    b->truncated = r->truncated;
    b->cancelled = r->cancelled;
    if (!PostMessageW(r->hwnd, WM_APP_SEARCH_BATCH, 0, (LPARAM)b)) free(b);
}

/* ---------------------------------------------------------- worker thread */

static DWORD WINAPI search_worker_main(LPVOID param) {
    App *a = (App *)param;
    for (;;) {
        wchar_t *root = NULL, *query = NULL;
        BOOL showHidden = FALSE, quit = FALSE;
        uint32_t gen = 0;
        for (;;) {
            EnterCriticalSection(&a->sLock);
            if (a->sHasPending) {
                root = a->sPendRoot;
                query = a->sPendQuery;
                showHidden = a->sPendShowHidden;
                gen = a->sPendGen;
                a->sPendRoot = a->sPendQuery = NULL;
                a->sHasPending = FALSE;
            } else if (a->sQuit) {
                quit = TRUE;
            }
            LeaveCriticalSection(&a->sLock);
            if (root || quit) break;
            WaitForSingleObject(a->sEvent, INFINITE);
        }
        if (quit) return 0;
        {
            SRun r;
            memset(&r, 0, sizeof(r));
            r.root = root;
            r.query = query;
            r.showHidden = showHidden;
            r.gen = gen;
            r.hwnd = a->hwnd;
            r.app = a;
            r.post = TRUE;
            r.buf = xmalloc(128 * sizeof(SearchHit));
            r.lastPost = now_ms();
            run_search(&r);
            post_done(&r);
            free(r.buf);
            free(root);
            free(query);
        }
    }
}

void search_start_worker(App *a) {
    InitializeCriticalSection(&a->sLock);
    a->sEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    a->sQuit = FALSE;
    a->sHasPending = FALSE;
    a->sPendRoot = a->sPendQuery = NULL;
    if (a->sEvent) {
        a->sThread = CreateThread(NULL, 0, search_worker_main, a, 0, NULL);
        if (!a->sThread) {
            CloseHandle(a->sEvent);
            a->sEvent = NULL;
        }
    }
}

void search_stop(App *a) {
    if (!a->sEvent) return;
    EnterCriticalSection(&a->sLock);
    a->sQuit = TRUE;
    free(a->sPendRoot);
    free(a->sPendQuery);
    a->sPendRoot = a->sPendQuery = NULL;
    a->sHasPending = FALSE;
    LeaveCriticalSection(&a->sLock);
    SetEvent(a->sEvent);
    if (a->sThread) {
        WaitForSingleObject(a->sThread, 3000);
        CloseHandle(a->sThread);
        a->sThread = NULL;
    }
    CloseHandle(a->sEvent);
    a->sEvent = NULL;
    DeleteCriticalSection(&a->sLock);
}

/* ------------------------------------------------------------- hit helpers */

void search_hits_free(SearchHit *hits, int count) {
    int i;
    if (!hits) return;
    for (i = 0; i < count; i++) free(hits[i].full);
    free(hits);
}

static const Options *g_hitOpt;

static int cmp_hits(const void *pa, const void *pb) {
    const SearchHit *x = (const SearchHit *)pa, *y = (const SearchHit *)pb;
    const Options *o = g_hitOpt;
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
    if (r == 0) r = nat_cmp(x->rel, y->rel);
    if (r == 0) r = nat_cmp(x->name, y->name);
    return r;
}

void search_sort_array(const Options *opt, SearchHit *hits, int count) {
    if (!hits || count < 2) return;
    g_hitOpt = opt;
    qsort(hits, (size_t)count, sizeof(SearchHit), cmp_hits);
}

void search_sort_hits(App *a) {
    wchar_t *keep = NULL;
    int newSel = -1, i;
    if (!a->searchActive || a->hitCount <= 1) return;
    if (a->selHit >= 0 && a->selHit < a->hitCount) keep = xwcsdup(a->hits[a->selHit].full);
    search_sort_array(&a->opt, a->hits, a->hitCount);
    if (keep) {
        for (i = 0; i < a->hitCount; i++) {
            if (!wcscmp(a->hits[i].full, keep)) { newSel = i; break; }
        }
        if (newSel >= 0) a->selHit = newSel;
        free(keep);
    }
}

static void hit_fix_pointers(App *a, SearchHit *h) {
    size_t rl = a->rootPath ? wcslen(a->rootPath) : 0;
    const wchar_t *sl;
    if (rl && wcslen(h->full) >= rl && _wcsnicmp(h->full, a->rootPath, rl) == 0) {
        h->rel = h->full + rl;
        if (*h->rel == L'\\') h->rel++;
    } else {
        h->rel = h->full;
    }
    sl = wcsrchr(h->full, L'\\');
    h->name = sl ? sl + 1 : h->full;
}

void search_on_rename(App *a, const wchar_t *oldFull, const wchar_t *newFull) {
    size_t ol = wcslen(oldFull), nl = wcslen(newFull);
    int i;
    if (!a->searchActive || a->hitCount == 0) return;
    for (i = 0; i < a->hitCount; i++) {
        SearchHit *h = &a->hits[i];
        const wchar_t *suffix;
        size_t sl;
        wchar_t *nf;
        if (_wcsnicmp(h->full, oldFull, ol) != 0) continue;
        if (h->full[ol] != 0 && h->full[ol] != L'\\') continue;
        suffix = h->full + ol;
        sl = wcslen(suffix);
        nf = xmalloc((nl + sl + 1) * sizeof(wchar_t));
        memcpy(nf, newFull, nl * sizeof(wchar_t));
        memcpy(nf + nl, suffix, (sl + 1) * sizeof(wchar_t));
        free(h->full);
        h->full = nf;
        hit_fix_pointers(a, h);
    }
    if (a->selHit >= 0 && a->selHit < a->hitCount) {
        /* selection stays on the same hit index */
    }
}

void search_on_delete(App *a, const wchar_t *full) {
    size_t dl = wcslen(full);
    int i = 0, removed = 0;
    wchar_t *keep = NULL;
    if (!a->searchActive || a->hitCount == 0) return;
    if (a->selHit >= 0 && a->selHit < a->hitCount) keep = xwcsdup(a->hits[a->selHit].full);
    while (i < a->hitCount) {
        SearchHit *h = &a->hits[i];
        BOOL match = (_wcsnicmp(h->full, full, dl) == 0 && (h->full[dl] == 0 || h->full[dl] == L'\\'));
        if (match) {
            free(h->full);
            if (i != a->hitCount - 1)
                memmove(&a->hits[i], &a->hits[i + 1], (size_t)(a->hitCount - i - 1) * sizeof(SearchHit));
            a->hitCount--;
            removed++;
        } else {
            i++;
        }
    }
    if (removed) {
        if (a->hitCount == 0) a->selHit = -1;
        else if (keep) {
            int k, found = -1;
            for (k = 0; k < a->hitCount; k++) {
                if (!wcscmp(a->hits[k].full, keep)) { found = k; break; }
            }
            if (found >= 0) a->selHit = found;
            else if (a->selHit >= a->hitCount) a->selHit = a->hitCount - 1;
        }
        app_rebuild_rows(a);
        ui_invalidate(a);
    }
    free(keep);
}

/* ------------------------------------------------------------ UI entry pts */

void search_on_batch(App *a, SearchBatch *b) {
    if (!b) return;
    if (b->gen != a->searchGen || !a->searchActive) {
        search_hits_free(b->hits, b->count);
        free(b->hits);
        free(b);
        return;
    }
    if (b->count > 0) {
        if (a->hitCount + b->count > a->hitCap) {
            a->hitCap = (a->hitCount + b->count) * 2 + 16;
            a->hits = xrealloc(a->hits, (size_t)a->hitCap * sizeof(SearchHit));
        }
        memcpy(a->hits + a->hitCount, b->hits, (size_t)b->count * sizeof(SearchHit));
        a->hitCount += b->count;
    }
    free(b->hits);
    if (b->done) {
        a->searchRunning = FALSE;
        a->searchDirs = b->dirs;
        a->searchScanned = b->scanned;
        a->searchMs = b->ms;
        a->searchTruncated = b->truncated;
        if (a->selHit < 0 && a->hitCount > 0) a->selHit = 0;
        search_sort_hits(a);
        if (a->searchTruncated)
            app_notice(a, FALSE, L"结果达到 %d 条上限，已停止搜索（请使用更精确的关键词）", SEARCH_MAX_HITS);
        app_rebuild_rows(a);
        ui_invalidate(a);
        free(b);
        return;
    }
    app_rebuild_rows(a);
    ui_invalidate(a);
    free(b);
}

void search_clear(App *a) {
    BOOL was = a->searchActive;
    a->searchGen++;
    free(a->searchQuery);
    a->searchQuery = NULL;
    search_hits_free(a->hits, a->hitCount);
    a->hits = NULL;
    a->hitCount = a->hitCap = 0;
    a->selHit = -1;
    a->searchActive = FALSE;
    a->searchRunning = FALSE;
    a->searchDirs = a->searchScanned = 0;
    a->searchMs = 0;
    a->searchTruncated = FALSE;
    ui_set_search_text(a, L"");
    if (was) {
        app_rebuild_rows(a);
        ui_invalidate(a);
    }
}

void search_start(App *a, const wchar_t *queryIn) {
    wchar_t *q;
    if (!a || !a->root || !a->rootPath) {
        app_notice(a, TRUE, L"请先选择一个文件夹");
        return;
    }
    q = xwcsdup(queryIn ? queryIn : L"");
    trim_ws(q);
    if (!q[0]) {
        free(q);
        search_clear(a);
        return;
    }
    a->searchGen++;
    a->searchRunning = TRUE;
    free(a->searchQuery);
    a->searchQuery = q;
    a->searchActive = TRUE;
    search_hits_free(a->hits, a->hitCount);
    a->hits = NULL;
    a->hitCount = a->hitCap = 0;
    a->selHit = -1;
    a->searchDirs = 0;
    a->searchScanned = 0;
    a->searchMs = 0;
    a->searchTruncated = FALSE;
    a->scrollRow = 0;
    ui_set_search_text(a, q);

    if (a->sEvent && a->sThread) {
        wchar_t *rootCopy = xwcsdup(a->rootPath);
        EnterCriticalSection(&a->sLock);
        free(a->sPendRoot);
        free(a->sPendQuery);
        a->sPendRoot = rootCopy;
        a->sPendQuery = xwcsdup(q);
        a->sPendShowHidden = a->opt.showHidden;
        a->sPendGen = a->searchGen;
        a->sHasPending = TRUE;
        LeaveCriticalSection(&a->sLock);
        SetEvent(a->sEvent);
        app_rebuild_rows(a);
        ui_invalidate(a);
        return;
    }
    /* no worker (headless): run synchronously */
    {
        SearchHit *hits = NULL;
        int cnt = 0, dirs = 0;
        double ms = 0;
        BOOL trunc = FALSE;
        search_run_sync(a->rootPath, q, a->opt.showHidden, &hits, &cnt, &dirs, &ms, &trunc);
        a->hits = hits;
        a->hitCount = a->hitCap = cnt;
        a->searchDirs = dirs;
        a->searchMs = ms;
        a->searchTruncated = trunc;
        a->searchRunning = FALSE;
        if (cnt > 0) a->selHit = 0;
        search_sort_hits(a);
        app_rebuild_rows(a);
        ui_invalidate(a);
    }
}

BOOL search_run_into_app_sync(App *a, const wchar_t *queryIn) {
    wchar_t *q;
    SearchHit *hits = NULL;
    int cnt = 0, dirs = 0;
    double ms = 0;
    BOOL trunc = FALSE;
    if (!a || !a->root || !a->rootPath) return FALSE;
    q = xwcsdup(queryIn ? queryIn : L"");
    trim_ws(q);
    if (!q[0]) { free(q); return FALSE; }
    search_run_sync(a->rootPath, q, a->opt.showHidden, &hits, &cnt, &dirs, &ms, &trunc);
    a->searchGen++;
    free(a->searchQuery);
    a->searchQuery = q;
    search_hits_free(a->hits, a->hitCount);
    a->hits = hits;
    a->hitCount = a->hitCap = cnt;
    a->searchActive = TRUE;
    a->searchRunning = FALSE;
    a->selHit = cnt > 0 ? 0 : -1;
    a->searchDirs = dirs;
    a->searchScanned = 0;
    a->searchMs = ms;
    a->searchTruncated = trunc;
    a->scrollRow = 0;
    search_sort_hits(a);
    ui_set_search_text(a, q);
    app_rebuild_rows(a);
    ui_invalidate(a);
    return TRUE;
}

BOOL search_run_sync(const wchar_t *root, const wchar_t *queryIn, BOOL showHidden,
                     SearchHit **outHits, int *outCount, int *outDirs, double *outMs, BOOL *outTrunc) {
    SRun r;
    wchar_t *q;
    if (!root || !queryIn) return FALSE;
    q = xwcsdup(queryIn);
    trim_ws(q);
    if (!q[0]) { free(q); return FALSE; }
    memset(&r, 0, sizeof(r));
    r.root = (wchar_t *)root;
    r.query = q;
    r.showHidden = showHidden;
    r.post = FALSE;
    run_search(&r);
    free(q);
    if (outHits) *outHits = r.syncHits; else search_hits_free(r.syncHits, r.syncN);
    if (outCount) *outCount = r.syncN;
    if (outDirs) *outDirs = r.dirs;
    if (outMs) *outMs = r.ms;
    if (outTrunc) *outTrunc = r.truncated;
    return TRUE;
}
