/* scan.c : directory enumeration (worker thread + synchronous helper) */
#include "app.h"
#include <stdlib.h>
#include <string.h>

/* Build a \\?\-prefixed search pattern so paths beyond MAX_PATH still enumerate. */
wchar_t *scan_make_pattern(const wchar_t *dir) {
    const wchar_t *p = dir, *prefix;
    size_t n = wcslen(p), plen, m;
    wchar_t *out;

    if (p[0] == L'\\' && p[1] == L'\\' && p[2] != L'?') {
        prefix = L"\\\\?\\UNC\\"; plen = 8; p += 2; n -= 2;
    } else if (p[0] == L'\\' && p[1] == L'\\' && p[2] == L'?') {
        prefix = L""; plen = 0;
    } else {
        prefix = L"\\\\?\\"; plen = 4;
    }
    m = n;
    while (m > 0 && p[m - 1] == L'\\') m--;

    out = xmalloc((plen + m + 3) * sizeof(wchar_t));
    if (plen) memcpy(out, prefix, plen * sizeof(wchar_t));
    memcpy(out + plen, p, m * sizeof(wchar_t));
    out[plen + m] = L'\\';
    out[plen + m + 1] = L'*';
    out[plen + m + 2] = 0;
    return out;
}

static int cmp_nodes(const void *pa, const void *pb) {
    const Node *a = *(Node * const *)pa;
    const Node *b = *(Node * const *)pb;
    if (a->isDir != b->isDir) return a->isDir ? -1 : 1;
    return nat_cmp(a->name, b->name);
}

/* Synchronous enumeration of one directory. Never touches App or UI state. */
static ScanResult *scan_core(const wchar_t *dirPath) {
    double t0 = now_ms();
    ScanResult *r = xcalloc(1, sizeof(ScanResult));
    wchar_t *pat = scan_make_pattern(dirPath);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(pat, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL,
                                FIND_FIRST_EX_LARGE_FETCH);
    free(pat);

    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e != ERROR_FILE_NOT_FOUND && e != ERROR_NO_MORE_FILES) r->err = e;
    } else {
        do {
            Node *n;
            if (fd.cFileName[0] == L'.' &&
                (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0)))
                continue;
            n = node_new(fd.cFileName,
                         (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0,
                         ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow,
                         ((uint64_t)fd.ftLastWriteTime.dwHighDateTime << 32) |
                             fd.ftLastWriteTime.dwLowDateTime,
                         fd.dwFileAttributes);
            if (r->count == r->cap) {
                r->cap = r->cap ? r->cap * 2 : 16;
                r->items = xrealloc(r->items, (size_t)r->cap * sizeof(Node *));
            }
            r->items[r->count++] = n;
        } while (FindNextFileW(h, &fd));
        {
            DWORD e = GetLastError();
            if (e != ERROR_NO_MORE_FILES && r->count == 0) r->err = e;
        }
        FindClose(h);
        if (r->count > 1) qsort(r->items, (size_t)r->count, sizeof(Node *), cmp_nodes);
    }
    r->ms = now_ms() - t0;
    return r;
}

ScanResult *scan_dir_sync(const wchar_t *dirPath) {
    return scan_core(dirPath);
}

void scan_result_free(ScanResult *r) {
    int i;
    if (!r) return;
    for (i = 0; i < r->count; i++) node_free_tree(r->items[i]);
    free(r->items);
    free(r->path);
    free(r);
}

/* ----------------------------------------------------------- worker thread */

static DWORD WINAPI worker_main(LPVOID param) {
    App *a = (App *)param;
    for (;;) {
        ScanReq *req = NULL;
        BOOL quit = FALSE;
        for (;;) {
            EnterCriticalSection(&a->qLock);
            req = a->qHead;
            if (req) {
                a->qHead = req->next;
                if (!a->qHead) a->qTail = NULL;
            } else if (a->qQuit) {
                quit = TRUE;
            }
            LeaveCriticalSection(&a->qLock);
            if (req || quit) break;
            WaitForSingleObject(a->hEvent, INFINITE);
        }
        if (quit) return 0;
        {
            ScanResult *res = scan_core(req->path);
            res->dir = req->dir;
            res->gen = req->gen;
            res->path = req->path;      /* transfer ownership */
            free(req);
            if (!PostMessageW(a->hwnd, WM_APP_SCAN_DONE, (WPARAM)res->gen, (LPARAM)res))
                scan_result_free(res);
        }
    }
}

void scan_start(App *a) {
    InitializeCriticalSection(&a->qLock);
    a->hEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    a->qHead = a->qTail = NULL;
    a->qQuit = FALSE;
    a->hasWorker = FALSE;
    if (a->hEvent) {
        a->hThread = CreateThread(NULL, 0, worker_main, a, 0, NULL);
        if (a->hThread) a->hasWorker = TRUE;
    }
}

void scan_stop(App *a) {
    ScanReq *req;
    if (!a->hEvent) return;
    EnterCriticalSection(&a->qLock);
    a->qQuit = TRUE;
    LeaveCriticalSection(&a->qLock);
    SetEvent(a->hEvent);
    if (a->hThread) {
        WaitForSingleObject(a->hThread, 3000);
        CloseHandle(a->hThread);
        a->hThread = NULL;
    }
    EnterCriticalSection(&a->qLock);
    req = a->qHead;
    a->qHead = a->qTail = NULL;
    LeaveCriticalSection(&a->qLock);
    while (req) {
        ScanReq *nx = req->next;
        free(req->path);
        free(req);
        req = nx;
    }
    CloseHandle(a->hEvent);
    a->hEvent = NULL;
    DeleteCriticalSection(&a->qLock);
    a->hasWorker = FALSE;
}

BOOL scan_enqueue(App *a, Node *dir) {
    ScanReq *req;
    if (!a->hasWorker) {
        /* No worker available (should not happen in GUI mode): degrade to an async self-post. */
        wchar_t *path = node_full_path(dir);
        ScanResult *res = scan_core(path);
        res->dir = dir;
        res->gen = a->gen;
        res->path = path;           /* transfer ownership */
        if (!PostMessageW(a->hwnd, WM_APP_SCAN_DONE, (WPARAM)res->gen, (LPARAM)res))
            scan_result_free(res);
        return TRUE;
    }
    req = xcalloc(1, sizeof(ScanReq));
    req->path = node_full_path(dir);
    req->dir = dir;
    req->gen = a->gen;
    EnterCriticalSection(&a->qLock);
    if (a->qTail) a->qTail->next = req; else a->qHead = req;
    a->qTail = req;
    LeaveCriticalSection(&a->qLock);
    SetEvent(a->hEvent);
    return TRUE;
}
